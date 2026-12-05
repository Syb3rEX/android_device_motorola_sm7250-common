# Mainline kernel (lineage-24.0-ml): known issues and workarounds

Bugs found while bringing up SM7250 (nairo) on the mainline kernel, with the
workaround or fix in use. Kernel commits are on `kernel/motorola/sm8250-ml`
(`LOCAL:` = not meant for upstream as is).

## Open (workaround in place)

### Colour effects change while touching the screen
- **Symptom:** with any colour matrix active, the tint shifts on touch and
  returns 1-2 s after the last touch.
- **Cause:** drm_hwcomposer (`vendor.hwc.drm.ctm` default `DRM_OR_GPU`) applies
  the matrix through the DRM CTM on mixed frames (some layers on DPU planes),
  while SurfaceFlinger also applies it to the GPU-composed client target, as
  drm_hwcomposer does not advertise `SKIP_CLIENT_COLOR_TRANSFORM`. Idle frames
  are flattened to all-client, where only the GPU applies it (in linear light).
  Upstream only handles the all-client case ("Remove CTM property check for
  SKIP_CLIENT_COLOR_TRANSFORM").
- **Affected:** Boosted colours (saturation 1.1), Night Light (also via
  LiveDisplay, which has no HAL here), Extra dim, colour correction, bedtime
  grayscale.
- **Workaround:** Natural colours are the default (`vendor.prop`:
  `persist.sys.sf.native_mode=0`, `persist.sys.sf.color_saturation=1.0`). A
  device that already saved Boosted needs Settings > Display > Colors > Natural.
- **Proper fix:** in drm_hwcomposer, compose on the GPU whenever the matrix is
  not identity (`CtmByGpu()`), like the all-client path. `DRM_OR_IGNORE` is not
  an option: matrices with an offset (colour inversion) would be ignored.

### Hot-swapping audio modules panics the kernel
- `rmmod snd_soc_sm8250` and loading it again oopses in
  `snd_soc_dapm_add_routes` (list poison) while the card binds. Test audio
  kernel changes with a reboot.

### Decimator channel mask not passed to the AFE
- **Cause:** mainline (`sound/soc/qcom/sdw.c`, q6afe-dai) never hands the TX
  macro's decimator mask to the codec DMA port, so the AFE reads DMA channels
  0..n-1. A mic routed through DEC2 records nothing (`pcm_read` EIO after
  ~90 ms, "capture read timeout").
- **Workaround:** `ml/audio/tools/convert-mixer-paths.py` numbers each path's
  decimators from DEC0, as the upstream sm8250 UCM configs do.
- **Not converted yet:** sidetone (`IIR0 INP0 MUX` still selects DEC2).

### Microphone gain without ACDB
- Stock adds most of the mic gain in the DSP (ACDB tuning), which mainline
  Q6 does not apply: recordings were about 30 dB too quiet.
- **Workaround:** the converter raises `TX_DEC0 Volume` to 108 (+24 dB) for
  `handset-mic` and `speaker-mic` (speech peaks about -6 dBFS). The headset
  mic is still at the stock value (untested).
- **Side effect:** the click when a recording starts (mic bias and decimator
  power-up, hidden on stock by ACDB and a delayed unmute) is now loud enough
  to clip for a few milliseconds.

### Benign log noise
- `qcom-q6afe ... cmd = 0x100f6 returned error = 0x1` (LPASS HW de-vote, not
  supported by this ADSP).
- `ashmem: readlink(/proc/self/fd/N) failed` from Chromium renderers:
  libcutils tries the memfd check first; their sandbox denies it and the
  ashmem check then succeeds, as on stock.

### Other nairo units (untested)
- Wi-Fi board data: ath10k board names always carry the QMI board id, and
  board-2.bin only has entries for 0xff (what this unit reports). Stock
  cnss-daemon picks bdwlan.<board id> when a unit reports another id;
  ath10k would then fall back to a missing board.bin.
- Battery: stock nairo has two cells, Amperex (battid SB18C74374) and SCUD
  (SB18C74375); same 4.45 V / 4 A limits. The DT OCV tables are Amperex
  only. The profiles claim a 10k (Amperex) and a 100k (SCUD) thermistor, but
  this Amperex unit measures ~100k at room temperature (bat_therm ADC
  channels), matching the bootloader's 100k JEITA thresholds.
- utags writes (stock scripts update tags, e.g. the touch reboot counter)
  are not tested on mainline; the boot path only reads.

### Charging slower than stock (1.5 A)
- qcom_smbx keeps the bootloader's settings: 4.45 V float, 1.5 A fast
  charge, PMIC hardware JEITA on (JEITA_EN_CFG 0x1b, thresholds set).
  Stock charges at 4 A with Motorola's temperature zones on top
  (qpnp-smbcharger-mmi: 970 mA below 10 C, 2.5 A to 15 C, 4.2 V above
  45 C). Raising the current needs a battery temperature reading and those
  zones first; there is no battery temperature on ml yet.

## Fixed

### Chromium and WebView pages stay black
- **Cause:** mainline has no ashmem. libcutils validates memfds through
  /proc/self/fd, which Chromium's renderer sandbox denies, so no shared
  memory reached the renderer.
- **Fix:** ashmem from ACK (`LOCAL: staging: android: Add ashmem`) and no
  forced `sys.use_memfd`, so apps get ashmem or memfd as on stock.
- mm now refuses mmap hooks that clear VM_MAYWRITE on mm-managed mappings
  (linux-next, "mm: make VMA flag semantics explicit"), which broke every
  read-only area (system_server crash loop): `LOCAL: staging: android:
  ashmem: Drop VM_MAYWRITE through the file mode`. ACK's C and Rust ashmem
  both still clear it in mmap.

### Wi-Fi (WCN3990, ath10k_snoc)
- No vendor HAL: the framework drives wlan0 through wificond and AOSP's
  wpa_supplicant (plain nl80211); the Qualcomm HAL and supplicant library
  speak qcacld's vendor commands.
- Board data per region like stock cnss-daemon (nairo ml/wifi/README).
- wpa_supplicant needs /data/vendor/wifi/wpa{,/sockets} (init.ml.rc).
- ath10k only knows a random MAC: ml/wifi/set_wlan_mac.sh sets the factory
  one like Motorola's qcacld (MOTO_UTAGS_MAC), from wifimacaddr= or else
  38:80:DF plus MD5 of the serial number.
- firmware_class.path is /vendor/firmware for all direct firmware loads;
  the region choice goes through a symlink, not this path.

### adb drops whenever the screen turns off
- **Cause:** Android suspends when no wakeup source is held; downstream
  dwc3-msm held one while a host was connected, mainline dwc3 does not.
- **Fix:** kernel `LOCAL: usb: dwc3: gadget: Keep the system awake while a
  host is connected` (from connection done until disconnect or bus suspend).
- **Without it:** `adb shell svc power stayon usb` (keeps the screen on too).

### Playback stops for good after an underrun
- **Symptom:** "Error queuing playback buffer -16" for every write.
- **Cause:** q6asm-dai never reset `queue_ptr`; after a stop and prepare,
  `ack()` queues a wrapped number of periods and glink runs out of intents.
- **Fix:** kernel `ASoC: qcom: q6asm-dai: reset queue ptr on trigger stop`,
  the same as upstream q6apm-dai cab45ab95ce7. Upstream candidate.

### Audio HAL (ml/audio/hal)
- The default HAL's 5 ms latency gave 120-frame periods; q6asm-dai steps
  periods and buffers by 480 frames, so the start/stop thresholds no longer
  fit (instant XRUN). `ModuleMl` reports 40 ms and rounds buffers to
  480 x period count.
- Changing the back end under a running ASM session stalls the DSP: on a
  device change the stream closes the PCM, applies the new paths and reopens.
- Capture front end is MultiMedia2 (PCM1); the card links only
  TX_CODEC_DMA_TX_3 / TX macro AIF1, so the converter moves the headset mic
  from AIF2/TX_4 there.
- WCD938x needs its SoundWire port switches (`HPHL`, `HPHR`, `CLSH`, `LO`,
  `ADCn Switch`), which downstream set implicitly; the converter adds them.

### Display and touch (nairo)
- drm_hwcomposer scans `card%` and stops at the missing card0:
  `vendor.hwc.drm.device=/dev/dri/card2`.
- Every 60/90 Hz switch is a full modeset (panel power cycle): fixed 90 Hz,
  with an exact clock per mode in the nt36672c driver.
- The flashless TDDI touch chip needs firmware after each panel prepare:
  panel-follower link (`panel = <&panel>`) on the touchscreen.

### RIL child aborting at every boot
- "Could not setThreadPoolConfiguration: -22" tombstones came from a second
  qcrild: libmotext_inf (saveRilEnv) forks and execs qmi_motext_hook, which
  was not installed, and the child returned into qcrild's startup on failure.
  Rust binder rejects binder use from a forked child (C binder only checks
  mmap), so it aborted. Fixed by installing qmi_motext_hook.

### Modem crash loop once it attaches
- The modem died every ~13 s ("fatal error ... ps_rm") as soon as it set
  up its LTE bearer, taking Wi-Fi (WLAN runs on the modem) down with it:
  IPA wasn't initialised. The ipa module now loads with the remoteprocs
  (its GSI firmware is on the modem partition). Registration works then.

### Google Play services missing
- MindTheGapps ships GmsCore as an APEX (com.google.android.gmssystem) with
  an EROFS payload; the kernel had no EROFS, so apexd couldn't mount it.
  CONFIG_EROFS_FS is in nairo-android.config now.

### Factory tags and unit info (utags, mmi_info)
- `LOCAL: misc: utags: Port to mainline` (built in, partitions by GPT label)
  gives /proc/config and /proc/hw; init.ml.rc loads them and runs
  init.oem.hw.sh for ro.vendor.hw.* (dualsim -> multisim config).
- `LOCAL: misc: mmi_info: Port to mainline` (module, nairo modules.load):
  SMEM unit info for the modem (device, radio, carrier), /proc/bootinfo,
  /proc/unitinfo, /sys/ram, /sys/storage.

### Remoteprocs and modem
- CDSP authentication needs the compute NoC path voted:
  `LOCAL: arm64: dts: qcom: sm7250: Vote the CDSP path while it boots`.
- /persist is read-only: the modem's read-write files are served from a copy
  in /data/vendor/rfs (init.ml.rc).
- tqftpserv maps /readonly/vendor/fsg/ to /vendor/fsg/ (local change, see
  README.linux-msm).
- remoteproc start is refcounted: after an rmtfs restart a remoteproc needs
  two stops.

### Bluetooth (WCN399x, hci_qca)
- Verified: patch and NVM from the bluetooth partition, factory address
  (bt_bdaddr), AIDL default HAL over the HCI user channel, pairing and A2DP
  to a speaker (AAC, encoded on the CPU; no DSP offload).
- The profiles only run with the bluetooth.profile.* properties, which stock
  sets in vendor.prop (see below); common.mk sets them for ml.
- This unit (SoC 0x40010320, ROM 3.2) answers like a WCN3991, so the DT says
  qcom,wcn3991-bt.
- hci_uart must load after the bluetooth partition is mounted: a setup
  without firmware leaves the controller on its ROM firmware and configured,
  so bt_bdaddr has nothing to configure.

### Stock property files are not built
- ml doesn't use TARGET_{ODM,PRODUCT,SYSTEM,SYSTEM_EXT,VENDOR}_PROP: most of
  them configure the downstream stack. Properties ml needs go into common.mk
  (natural colours, Bluetooth so far). The radio and IMS ones still need a
  look for calls and mobile data.

### Mobile data and calls
- Data: stock netmgrd on mainline IPA through a compat layer for its
  ioctls (`LOCAL: net: ipa: Answer the downstream rmnet_ipa ioctls`).
  Scatter-gather is off on IPA v4.7: with it the modem asserts under upload
  (stock DSPs use smart prefetch), so upload is slow (~0.5 MB/s).
- A modem crash deadlocked IPA: runtime suspend waited forever for a
  transmit to the dead modem while the recovery waited for the suspend.
  `net: ipa: Don't wait forever for a channel to quiesce` bounds the wait
  (untested against a real crash yet).
- VoLTE and VoWiFi register with the stock IMS stack. Call audio runs on the
  DSP (q6voice, VoiceMMode1); the HAL starts it in IN_CALL mode on the
  devices of the primary output, with the call volume on the RX gains and
  the speaker amplifier.
- No echo cancelling: the DSP's echo cancelling topology needs the ACDB
  calibration (downstream audio_cal), so the uplink runs unprocessed.

### Hangs
- Bring-up: soft/hard lockups and hung tasks panic (warm reboot, log in
  pstore); llkd needs ro.khungtask.enable or it turns the hung task panic
  off. The APSS watchdog (petted by watchdogd) panics on its bark.

### Sensors
- hexagonrpcd starts the ADSP sensors process in place of sscrpcd. Local
  change: it takes writes in real directories. The sensors core writes its
  registry while it applies the JSON configs at every boot; refused (upstream
  hexagonrpcd is read only), it retried for ~35 s and the HAL, which gives
  the registry ~20 s, found no sensors. The registry is a /data copy of
  stock's persist (init.ml.sensors.sh).
- Stock sensors.ssc sub-HAL: accelerometer, gyroscope, magnetometer, light,
  proximity, fused sensors and the Moto gestures on the SSC; MotoActions
  uses them.

### Battery
- Battery temperature from the 100k NTC (Qualcomm's NTCG104EF104 table) via
  generic-adc-thermal; the fuel gauge reports it and uses it for the OCV.
- Charging at up to 3 A (stock: 4 A with Motorola's temperature steps, which
  mainline lacks); the PMIC's hardware JEITA limits apply.
- USB PD as a 5 V sink (TCPM on the PM7250B Type-C block; the charger
  follows the contract up to 3 A). Stock negotiates 9 V; the charger here
  stays at 5 V for now. The backlight is the PMIC's WLED, set by
  drm_hwcomposer (init.ml.rc hands it its sysfs files).

## Not done yet
- Echo cancelling (ACDB calibration); wired headset detection untested.
- Bluetooth calls: stock carries SCO between the DSP and the WCN3991 over
  SLIMbus, which mainline sm7250 lacks.
- The SAR sensor (sx933x): stock's sensors.moto.so reads a downstream
  sysfs class (/sys/class/sensors).
- Motorola's charging temperature steps; 9 V PD (TurboPower); USB OTG.
- Camera (six sensors without mainline drivers, no sm7250 CAMSS; and the
  wl2864c power chip).
