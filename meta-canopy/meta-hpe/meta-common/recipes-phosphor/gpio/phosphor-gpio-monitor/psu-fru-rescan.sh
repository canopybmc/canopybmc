#!/bin/sh
set -eu

event=$1
slot=$2

addr=$(printf '%04x' $((0x57 + slot)))
dev=
for d in /sys/bus/i2c/drivers/gxp-psu/*-"$addr"; do
    [ -e "$d" ] && dev=$d
done
if [ -z "$dev" ]; then
    echo "PSU $slot: no gxp-psu device at address 0x$addr" >&2
    exit 0
fi
bus=${dev##*/}
bus=${bus%-*}

# A PSU that was just inserted needs some time before it answers. Wait for
# the format version of the FRU common header.
if [ "$event" = inserted ]; then
    tries=30
    while [ "$(dd if="$dev/eeprom" bs=1 count=1 2>/dev/null)" != "$(printf '\001')" ]; do
        tries=$((tries - 1))
        if [ "$tries" -eq 0 ]; then
            echo "PSU $slot: no FRU on bus $bus after 30 s" >&2
            break
        fi
        sleep 1
    done
fi

busctl call xyz.openbmc_project.FruDevice /xyz/openbmc_project/FruDevice \
    xyz.openbmc_project.FruDeviceManager ReScanBus q "$bus"
