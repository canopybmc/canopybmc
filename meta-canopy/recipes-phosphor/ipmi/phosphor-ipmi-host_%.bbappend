FILESEXTRAPATHS:prepend := "${THISDIR}/${PN}:"

SRC_URI:append = " \
    file://0001-dbus-sdr-hold-sensor-tree-snapshots-across-yields.patch \
    file://0002-dbus-sdr-getFruSdrs-copy-FRU-data-before-yields.patch \
    file://0003-dbus-sdr-count-every-record-in-Get-Device-SDR-Info.patch \
    "
