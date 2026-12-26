FILESEXTRAPATHS:prepend := "${THISDIR}/${PN}:"

SRC_URI:append = " \
    file://0001-dbus-sdr-hold-sensor-tree-snapshots-across-yields.patch \
    file://0002-dbus-sdr-getFruSdrs-copy-FRU-data-before-yields.patch \
    file://0003-dbus-sdr-count-every-record-in-Get-Device-SDR-Info.patch \
    file://0004-dbus-sdr-do-not-change-the-request-LUN-while-reading.patch \
    file://0005-dbus-sdr-reject-an-SDR-whose-sensor-number-or-LUN-do.patch \
    file://0006-dbus-sdr-cancel-the-SDR-reservation-when-sensors-cha.patch \
    file://0007-dbus-sdr-follow-the-specification-for-the-Platform-E.patch \
    file://0008-dbus-sdr-accept-IPMI-1.0-Platform-Event-messages.patch \
    file://0009-dbus-sdr-implement-Add-SEL-Entry.patch \
    file://0010-dbus-sdr-log-Platform-Event-messages-in-the-SEL.patch \
    file://0011-sensorhandler-leave-Platform-Event-to-dbus-sdr-with-.patch \
    file://0012-dbus-sdr-optionally-read-the-SEL-from-phosphor-loggi.patch \
    file://0013-dbus-sdr-implement-Delete-SEL-Entry-for-the-phosphor.patch \
    file://0014-dbus-sdr-assign-sensor-numbers-in-a-testable-helper.patch \
    file://0015-dbus-sdr-count-the-sensors-of-each-LUN-in-Get-Device.patch \
    file://0016-dbus-sdr-optionally-keep-sensor-numbers-stable.patch \
    file://0017-dbus-sdr-mark-Percent-sensors-as-percentage-in-the-S.patch \
    file://0018-dbus-sdr-make-the-Management-Engine-locator-record-o.patch \
    "

# phosphor-sel-logger keeps the SEL in phosphor-logging with dbus-logging.
EXTRA_OEMESON:append:df-dbus-logging = " -Dsel-phosphor-logging=enabled"

EXTRA_OEMESON:append = " -Dpersistent-sensor-numbers=enabled"
