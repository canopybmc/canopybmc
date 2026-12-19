FILESEXTRAPATHS:prepend := "${THISDIR}/${PN}:"

SRC_URI:append = " \
    file://0001-sel_logger-return-the-record-ID-with-send-to-logger.patch \
    file://0002-sel_logger-implement-AddExtended.patch \
    file://0003-sel_logger-support-Clear-and-SELDelete-with-send-to-.patch \
    "

PACKAGECONFIG:append:df-dbus-logging = " send-to-logger"

PACKAGECONFIG:append = " log-threshold log-pulse sel-delete"

