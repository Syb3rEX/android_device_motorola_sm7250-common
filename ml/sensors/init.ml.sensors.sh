#!/vendor/bin/sh
#
# SPDX-FileCopyrightText: The LineageOS Project
# SPDX-License-Identifier: Apache-2.0
#
# The ADSP sensors core writes its registry as it applies the JSON configs;
# /persist stays read only, so it gets a copy of stock's registry directory
# (registry, config, sns_reg_version) on /data. Copy once.

R=/data/vendor/sensors/persist_registry

# Empty registry entries (stock has only sensors_registry empty) make the
# sensors core assert at boot, crashing the ADSP: start over from persist
if [ -n "$(find $R/registry -type f -size 0 ! -name sensors_registry 2>/dev/null)" ]; then
    rm -rf $R
fi

if [ ! -d $R ]; then
    cp -R /mnt/vendor/persist/sensors/registry $R.tmp && mv $R.tmp $R
fi
# Earlier builds' read-only copy of the registry alone
rm -rf /data/vendor/sensors/registry
