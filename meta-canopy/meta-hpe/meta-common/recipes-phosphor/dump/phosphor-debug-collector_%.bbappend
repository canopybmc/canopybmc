FILESEXTRAPATHS:prepend := "${THISDIR}/${BPN}:"

SRC_URI:append = " file://gxp-chif-evs"

PACKAGECONFIG:append = " dump-rotate-config"

do_install:prepend() {
    install -m 0755 ${UNPACKDIR}/gxp-chif-evs ${S}/tools/dreport.d/plugins.d/
}
