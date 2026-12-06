#
# SPDX-FileCopyrightText: The LineageOS Project
# SPDX-License-Identifier: Apache-2.0
#

# lineage-24.0-ml: SM7250 on a mainline kernel. Generic HALs only for now,
# no proprietary vendor files.

# Setup dalvik vm configs
$(call inherit-product, frameworks/native/build/phone-xhdpi-6144-dalvik-heap.mk)

# GMS
ifeq ($(WITH_GMS),true)
$(call inherit-product, vendor/gapps/arm64/arm64-vendor.mk)
endif

BOARD_SHIPPING_API_LEVEL := 30
# libprocessgroup loads cgroups_<first_api_level>.json for 28-30, which still
# mounts the downstream schedtune controller; 31 has no legacy profile
PRODUCT_SHIPPING_API_LEVEL := 31

# A/B
AB_OTA_PARTITIONS += \
    boot \
    dtbo \
    odm \
    product \
    recovery \
    system \
    system_ext \
    vbmeta \
    vbmeta_system \
    vendor \
    vendor_dlkm

PRODUCT_PACKAGES += \
    update_engine \
    update_engine_sideload \
    update_verifier

PRODUCT_PACKAGES_DEBUG += \
    update_engine_client

AB_OTA_POSTINSTALL_CONFIG += \
    RUN_POSTINSTALL_system=true \
    POSTINSTALL_PATH_system=system/bin/otapreopt_script \
    FILESYSTEM_TYPE_system=ext4 \
    POSTINSTALL_OPTIONAL_system=true

PRODUCT_PACKAGES += \
    otapreopt_script

# Audio: AIDL default HAL with tinyalsa streams and mixer_paths.xml routing
# on the mainline sound card (ml/audio/hal); AOSP effects
$(call inherit-product, hardware/interfaces/audio/aidl/default/audio_effects.mk)

PRODUCT_PACKAGES += \
    com.motorola.hardware.audio.ml \
    libaecsw \
    libagc1sw \
    libagc2sw \
    libbassboostsw \
    libbundleaidl \
    libdownmixaidl \
    libdynamicsprocessingaidl \
    libenvreverbsw \
    libequalizersw \
    liberaser \
    libextensioneffect \
    libhapticgeneratoraidl \
    libloudnessenhanceraidl \
    libnssw \
    libpreprocessingaidl \
    libpresetreverbsw \
    libreverbaidl \
    libspatializersw \
    libvirtualizersw \
    libvisualizeraidl \
    libvolumesw

# The HAL creates its modules from the audio policy configuration
AUDIO_POLICY_CONFIG_DIR := frameworks/av/services/audiopolicy/config
PRODUCT_COPY_FILES += \
    $(LOCAL_PATH)/ml/audio/audio_policy_configuration.xml:$(TARGET_COPY_OUT_VENDOR)/etc/audio_policy_configuration.xml \
    $(AUDIO_POLICY_CONFIG_DIR)/audio_policy_volumes.xml:$(TARGET_COPY_OUT_VENDOR)/etc/audio_policy_volumes.xml \
    $(AUDIO_POLICY_CONFIG_DIR)/default_volume_tables.xml:$(TARGET_COPY_OUT_VENDOR)/etc/default_volume_tables.xml \
    $(LOCAL_PATH)/ml/audio/primary_audio_policy_configuration.xml:$(TARGET_COPY_OUT_VENDOR)/etc/primary_audio_policy_configuration.xml \
    $(AUDIO_POLICY_CONFIG_DIR)/r_submix_audio_policy_configuration.xml:$(TARGET_COPY_OUT_VENDOR)/etc/r_submix_audio_policy_configuration.xml \
    $(AUDIO_POLICY_CONFIG_DIR)/bluetooth_audio_policy_configuration_7_0.xml:$(TARGET_COPY_OUT_VENDOR)/etc/bluetooth_audio_policy_configuration_7_0.xml \
    $(AUDIO_POLICY_CONFIG_DIR)/surround_sound_configuration_5_0.xml:$(TARGET_COPY_OUT_VENDOR)/etc/surround_sound_configuration_5_0.xml

# Bootctrl (Qualcomm GPT slot attributes); gpt-utils' default UFS BSG
# path is the mainline interface, the other one needs downstream headers
PRODUCT_PACKAGES += \
    android.hardware.boot-service.qti \
    android.hardware.boot-service.qti.recovery

# Fastbootd
$(call soong_config_set_bool,fastbootd,zero_packet,true)

# Gatekeeper and KeyMint: software until the TrustZone apps are reachable
# (the nonsecure Gatekeeper only comes as an APEX)
PRODUCT_PACKAGES += \
    com.android.hardware.gatekeeper.nonsecure \
    android.hardware.security.keymint-service.nonsecure

# Graphics: GLES through ANGLE on turnip (Adreno 620, ml/mesa), lavapipe
# and SwiftShader kept as software fallbacks; composition by drm_hwcomposer
# on simpledrm, buffers from a minigbm copy that knows simpledrm
# (ml/minigbm). Mesa reads buffer layouts through minigbm's gralloc0 module.
$(call inherit-product, $(SRC_TARGET_DIR)/product/angle_default.mk)

# minigbm allocates msm GEM buffers shared by turnip and the display
$(call soong_config_set,minigbm,platform,msm)

PRODUCT_PACKAGES += \
    android.hardware.composer.hwc3-service.drm \
    android.hardware.graphics.allocator-service.nairoml \
    gralloc.nairoml \
    init.ml.dri.sh \
    mapper.nairoml \
    vulkan.freedreno \
    vulkan.lvp \
    vulkan.pastel

# Natural colours by default: with the saturation matrix, drm_hwcomposer's DRM
# CTM and the GPU apply it differently (tint changes on touch)
PRODUCT_VENDOR_PROPERTIES += \
    persist.sys.sf.native_mode=0

PRODUCT_VENDOR_PROPERTIES += \
    ro.hardware.egl=angle \
    ro.hardware.gralloc=nairoml \
    ro.hardware.vulkan=freedreno \
    ro.opengles.version=196610 \
    vendor.hwc.drm.device=/dev/dri/card2

# vendor.hwc.drm.device: simpledrm (card0) goes away when msm takes the
# display over, so drm_hwcomposer's card% scan, which stops at the first
# missing node, would find nothing; msm is card1 (GPU) and card2 (display)

PRODUCT_COPY_FILES += \
    frameworks/native/data/etc/android.hardware.vulkan.compute-0.xml:$(TARGET_COPY_OUT_VENDOR)/etc/permissions/android.hardware.vulkan.compute.xml \
    frameworks/native/data/etc/android.hardware.vulkan.level-1.xml:$(TARGET_COPY_OUT_VENDOR)/etc/permissions/android.hardware.vulkan.level.xml \
    frameworks/native/data/etc/android.hardware.vulkan.version-1_3.xml:$(TARGET_COPY_OUT_VENDOR)/etc/permissions/android.hardware.vulkan.version.xml

PRODUCT_REQUIRES_INSECURE_EXECMEM_FOR_SWIFTSHADER := true

# GPU: Adreno 620 through msm (GPU only, display on simpledrm). SQE and GMU
# from linux-firmware, the zap shader stays on the modem partition
PRODUCT_COPY_FILES += \
    $(LOCAL_PATH)/ml/firmware/qcom/a650_gmu.bin:$(TARGET_COPY_OUT_VENDOR)/firmware/qcom/a650_gmu.bin \
    $(LOCAL_PATH)/ml/firmware/qcom/a650_sqe.fw:$(TARGET_COPY_OUT_VENDOR)/firmware/qcom/a650_sqe.fw

PRODUCT_PACKAGES += \
    vendor_firmware_mnt_mountpoint \
    vendor_fsg_mountpoint

# DRM: stock Widevine without Qualcomm's liboemcrypto, which needs QSEECom
# and the TrustZone app (not on mainline): libwvhidl then falls back to its
# software OEMCrypto (L3). ClearKey as on stock.
PRODUCT_PACKAGES += \
    android.hardware.drm-service.clearkey \
    android.hardware.drm@1.3-service.widevine \
    manifest_android.hardware.drm@1.3-service.widevine.xml

PRODUCT_COPY_FILES += \
    vendor/motorola/sm7250-common/proprietary/vendor/etc/init/android.hardware.drm@1.3-service.widevine.rc:$(TARGET_COPY_OUT_VENDOR)/etc/init/android.hardware.drm@1.3-service.widevine.rc

# Bluetooth: WCN399x on mainline hci_qca, driven by the AIDL default HAL over
# the HCI user channel. Patch and NVM come from the bluetooth partition
# (/vendor/firmware/qca), the address from the bootloader (bt_bdaddr).
PRODUCT_PACKAGES += \
    android.hardware.bluetooth-service.default \
    bt_bdaddr \
    firmware_qca_symlink \
    vendor_bt_firmware_mountpoint

# Profiles as on stock (vendor.prop, not built for ml). A2DP is encoded on the
# CPU through the audio HAL's bluetooth module: no DSP offload on mainline.
PRODUCT_VENDOR_PROPERTIES += \
    bluetooth.device.class_of_device=90,2,12 \
    bluetooth.hardware.power.idle_cur_ma=6 \
    bluetooth.hardware.power.operating_voltage_mv=3300 \
    bluetooth.hardware.power.rx_cur_ma=9 \
    bluetooth.hardware.power.tx_cur_ma=7 \
    bluetooth.profile.a2dp.source.enabled=true \
    bluetooth.profile.asha.central.enabled=true \
    bluetooth.profile.avrcp.target.enabled=true \
    bluetooth.profile.bas.client.enabled=true \
    bluetooth.profile.gatt.enabled=true \
    bluetooth.profile.hfp.ag.enabled=true \
    bluetooth.profile.hid.device.enabled=true \
    bluetooth.profile.hid.host.enabled=true \
    bluetooth.profile.map.server.enabled=true \
    bluetooth.profile.opp.enabled=true \
    bluetooth.profile.pan.nap.enabled=true \
    bluetooth.profile.pan.panu.enabled=true \
    bluetooth.profile.pbap.server.enabled=true \
    bluetooth.profile.sap.server.enabled=true \
    persist.bluetooth.a2dp_offload.disabled=true

# Vibrator: the LRA as a force feedback rumble device (mainline aw8695)
PRODUCT_PACKAGES += \
    android.hardware.vibrator-service.ml

# Wi-Fi: WCN3990 on mainline ath10k_snoc. No vendor HAL (the framework drives
# wlan0 through wificond and wpa_supplicant): the Qualcomm HAL and supplicant
# library speak qcacld's vendor commands. WLAN firmware and board data come
# from the modem partition and the device.
PRODUCT_COPY_FILES += \
    $(LOCAL_PATH)/ml/firmware/ath10k/WCN3990/hw1.0/firmware-5.bin:$(TARGET_COPY_OUT_VENDOR)/firmware/ath10k/WCN3990/hw1.0/firmware-5.bin \
    external/wireless-regdb/regulatory.db:$(TARGET_COPY_OUT_VENDOR)/firmware/regulatory.db \
    external/wireless-regdb/regulatory.db.p7s:$(TARGET_COPY_OUT_VENDOR)/firmware/regulatory.db.p7s \
    frameworks/native/data/etc/android.hardware.wifi.xml:$(TARGET_COPY_OUT_VENDOR)/etc/permissions/android.hardware.wifi.xml \
    frameworks/native/data/etc/android.hardware.wifi.direct.xml:$(TARGET_COPY_OUT_VENDOR)/etc/permissions/android.hardware.wifi.direct.xml

PRODUCT_PACKAGES += \
    hostapd \
    set_wlan_mac.sh \
    wpa_supplicant \
    wpa_supplicant.conf.ml

# Health
PRODUCT_PACKAGES += \
    android.hardware.health-service.example \
    android.hardware.health-service.example_recovery

# Power: example HAL until a real one; system_server needs an IPower
PRODUCT_PACKAGES += \
    android.hardware.power-service.example

# Init
PRODUCT_PACKAGES += \
    fstab.qcom \
    fstab.qcom.ramdisk \
    init.ml.rc \
    init.oem.hw.sh \
    ueventd.qcom.rc

# Kernel
PRODUCT_ENABLE_UFFD_GC := true

# VINTF has kernel requirements up to 6.18 only; 7.x matches none of them.
# The kernel config is checked against nairo-android.config instead.
PRODUCT_OTA_ENFORCE_VINTF_KERNEL_REQUIREMENTS := false

# Overlay
DEVICE_PACKAGE_OVERLAYS += \
    $(LOCAL_PATH)/overlay \
    $(LOCAL_PATH)/overlay-lineage

PRODUCT_ENFORCE_RRO_TARGETS := *

# Partitions
PRODUCT_USE_DYNAMIC_PARTITIONS := true

# Modem: EFS and file services from linux-msm (ml/qrtr, ml/rmtfs, ml/tqftpserv)
PRODUCT_PACKAGES += \
    init.ml.rfs.sh \
    linux-msm-qrtr-cfg \
    linux-msm-qrtr-lookup \
    rmtfs \
    tqftpserv

# Radio: Qualcomm RIL (vendor blobs, QMI over QRTR). libmotext_inf forks
# qmi_motext_hook from qcrild; if the exec fails the child carries on as a
# second qcrild and aborts on the parent's binder.
PRODUCT_PACKAGES += \
    libqsap_sdk \
    qcrild \
    qmi_motext_hook

PRODUCT_COPY_FILES += \
    vendor/motorola/sm7250-common/proprietary/vendor/etc/init/qcrild.rc:$(TARGET_COPY_OUT_VENDOR)/etc/init/qcrild.rc \
    $(call find-copy-subdir-files,*,vendor/motorola/sm7250-common/proprietary/vendor/radio/qcril_database,$(TARGET_COPY_OUT_VENDOR)/radio/qcril_database) \
    frameworks/native/data/etc/android.hardware.telephony.gsm.xml:$(TARGET_COPY_OUT_VENDOR)/etc/permissions/android.hardware.telephony.gsm.xml \
    frameworks/native/data/etc/android.hardware.telephony.cdma.xml:$(TARGET_COPY_OUT_VENDOR)/etc/permissions/android.hardware.telephony.cdma.xml

# Mobile data: stock netmgrd sets up the modem's data format and the rmnet
# links on mainline's rmnet_ipa0 (the lito section of netmgr_config.xml uses
# rtnetlink rmnet and QMAPv5); qcrild's data module reads dsi_config.xml.
# Bring-up: what it still needs from the downstream IPA driver is open.
# netmgrd also links the legacy rmnet_data API (unused in rtnetlink mode), as
# stock does on lito through BoardConfigQcom; the header comes from the kernel.
$(call soong_config_set,rmnetctl,old_rmnet_data,true)

PRODUCT_PACKAGES += \
    libnetmgr_nr_fusion \
    libnetmgr_rmnet_ext \
    netmgrd

PRODUCT_COPY_FILES += \
    vendor/motorola/sm7250-common/proprietary/vendor/etc/data/dsi_config.xml:$(TARGET_COPY_OUT_VENDOR)/etc/data/dsi_config.xml \
    vendor/motorola/sm7250-common/proprietary/vendor/etc/data/netmgr_config.xml:$(TARGET_COPY_OUT_VENDOR)/etc/data/netmgr_config.xml

PRODUCT_VENDOR_PROPERTIES += \
    persist.vendor.data.mode=concurrent \
    ro.vendor.use_data_netmgrd=true

# Soong namespaces
PRODUCT_SOONG_NAMESPACES += \
    $(LOCAL_PATH) \
    hardware/motorola \
    vendor/motorola/sm7250-common \
    vendor/qcom/opensource/dataservices \
    hardware/qcom-caf/bootctrl
