FILESEXTRAPATHS:prepend := "${THISDIR}/${PN}:"

SRC_URI:append:dcscm = " file://led-group-config.json"

do_install:append:dcscm() {
    install -d ${D}${datadir}/phosphor-led-manager
    install -m 0644 ${UNPACKDIR}/led-group-config.json ${D}${datadir}/phosphor-led-manager/
}
