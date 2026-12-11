SUMMARY = "GXP CHIF Service"
DESCRIPTION = "CHIF (Channel Interface) service for HPE GXP BMC. \
Receives SMBIOS data from host BIOS via /dev/chif24 and triggers \
smbios-mdr to populate the Redfish inventory."

LICENSE = "Apache-2.0"
LIC_FILES_CHKSUM = "file://${COMMON_LICENSE_DIR}/Apache-2.0;md5=89aea4e17d99a7cacdbeed46a0096b10"

# Local source. Replace with a git:// URI once the repo is published.
FILESEXTRAPATHS:prepend := "${THISDIR}/${PN}:"
SRC_URI = "file://src;subdir=${BP} \
           file://test;subdir=${BP} \
           file://service_files;subdir=${BP} \
           file://meson.build;subdir=${BP} \
           file://meson.options;subdir=${BP} \
           file://run-ptest \
           "

S = "${UNPACKDIR}/${BP}"

inherit meson pkgconfig ptest systemd

SYSTEMD_SERVICE:${PN} = "xyz.openbmc_project.GxpChif.service"

DEPENDS += " \
    systemd \
    sdbusplus \
    phosphor-dbus-interfaces \
    phosphor-logging \
    stdplus \
    zlib \
    cli11 \
    ${@bb.utils.contains('PTEST_ENABLED', '1', 'gtest gmock', '', d)} \
    "

RDEPENDS:${PN} += "smbios-mdr"

FILES:${PN} += "${nonarch_base_libdir}/udev/rules.d"

EXTRA_OEMESON = " \
    -Dtests=${@bb.utils.contains('PTEST_ENABLED', '1', 'enabled', 'disabled', d)} \
"

do_install_ptest() {
        install -d ${D}${PTEST_PATH}/test
        for t in ${B}/test/test_*; do
                if [ -f "$t" ] && [ -x "$t" ]; then
                        install -m 0755 "$t" ${D}${PTEST_PATH}/test/
                fi
        done
}
