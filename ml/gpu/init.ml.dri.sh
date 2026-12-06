#!/vendor/bin/sh
#
# SPDX-FileCopyrightText: The LineageOS Project
# SPDX-License-Identifier: Apache-2.0
#
# The Qualcomm sepolicy labels /dev/dri/renderD128 graphics_device: on the
# downstream kernel it is the display's render node. On mainline it is the
# GPU's (msm, minor 1), which apps and isolated renderers must open as
# gpu_device. That file_contexts entry can't be overridden, so relabel the
# node once it exists (the msm module loads with modules.load).

node=/dev/dri/renderD128
for i in $(seq 50); do
    [ -c $node ] && break
    sleep 0.1
done
[ -c $node ] || exit 1
chcon u:object_r:gpu_device:s0 $node
