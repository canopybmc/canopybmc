FILESEXTRAPATHS:prepend := "${THISDIR}/${PN}:"

SRC_URI:append = " \
    file://0001-sel_logger-return-the-record-ID-with-send-to-logger.patch \
    "

PACKAGECONFIG:append:df-dbus-logging = " send-to-logger"

PACKAGECONFIG:append = " log-threshold log-pulse"

