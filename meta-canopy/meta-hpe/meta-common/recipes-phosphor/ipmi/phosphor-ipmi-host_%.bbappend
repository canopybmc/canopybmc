FILESEXTRAPATHS:prepend := "${THISDIR}/${BPN}:"

PACKAGECONFIG:append = " dynamic-sensors"

# The BMC has no IPMB connection to an Intel Management Engine.
EXTRA_OEMESON:append = " -Dsdr-me-locator=disabled"

SRC_URI:append = " \
    file://0001-apphandler-fall-back-to-ObjectMapper-when-settings-U.patch \
    file://0002-apphandler-report-the-BMC-as-available-unless-it-is-upd.patch \
    "
