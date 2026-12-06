#!/vendor/bin/sh
#
# SPDX-FileCopyrightText: The LineageOS Project
# SPDX-License-Identifier: Apache-2.0
#
# The modem's read-write files (stock: /mnt/vendor/persist/rfs/msm/mpss) are
# served from a copy on /data, as /persist stays read only. Copy once.

[ -d /data/vendor/rfs/mpss ] || cp -a /mnt/vendor/persist/rfs/msm/mpss /data/vendor/rfs/mpss
