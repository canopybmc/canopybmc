FILESEXTRAPATHS:prepend := "${THISDIR}/${PN}:"

SRC_URI:append = " \
    file://0001-dbus-sdr-hold-sensor-tree-snapshots-across-yields.patch \
    "
