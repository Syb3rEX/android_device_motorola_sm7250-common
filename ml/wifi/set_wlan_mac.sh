#!/vendor/bin/sh
#
# SPDX-FileCopyrightText: The LineageOS Project
# SPDX-License-Identifier: Apache-2.0
#
# Give wlan0 its factory MAC, as Motorola's qcacld does (MOTO_UTAGS_MAC):
# the first address of wifimacaddr=<station>,<p2p> on the kernel command
# line, else the Motorola OUI 38:80:DF and the first three bytes of the MD5
# of the serial number. ath10k only knows a random one.

mac=
serial=
for arg in $(cat /proc/cmdline); do
    case "$arg" in
        wifimacaddr=*) mac="${arg#wifimacaddr=}"; mac="${mac%%,*}" ;;
        androidboot.serialno=*) serial="${arg#androidboot.serialno=}" ;;
    esac
done
if [ -z "$mac" ]; then
    [ -n "$serial" ] || serial="$(getprop ro.boot.serialno)"
    [ -n "$serial" ] || exit 0
    hash="$(printf '%s' "$serial" | md5sum | cut -c1-6)"
    mac="38:80:df:$(echo "$hash" | cut -c1-2):$(echo "$hash" | cut -c3-4):$(echo "$hash" | cut -c5-6)"
fi

# ath10k registers wlan0 once the WLAN firmware on the modem is up
for i in $(seq 60); do
    [ -e /sys/class/net/wlan0 ] && break
    sleep 0.5
done
[ -e /sys/class/net/wlan0 ] || exit 1

# Only while down: the framework brings it up when Wi-Fi is enabled
[ "$(cat /sys/class/net/wlan0/operstate)" = "up" ] && exit 0
ifconfig wlan0 hw ether "$mac"
