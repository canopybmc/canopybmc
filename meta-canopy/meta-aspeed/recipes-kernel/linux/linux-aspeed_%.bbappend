FILESEXTRAPATHS:prepend := "${THISDIR}/${PN}:"

# The vendored recipe lists fragments that vendor/ deletes
SRC_URI:remove = "file://ipmi_ssif.cfg file://mtd_test.cfg"

SRC_URI:append:dcscm = " file://dcscm.cfg"

SRC_URI:append:ast2700-a1-dcscm = " file://ast2700-a1-dcscm.dts"

do_configure:append:ast2700-a1-dcscm() {
    cp ${UNPACKDIR}/ast2700-a1-dcscm.dts ${S}/arch/arm64/boot/dts/aspeed/
}

# Named so it doesn't replace the SDK's ast2700-dcscm.dts, which it includes
SRC_URI:append:ast2700-dcscm = " file://ast2700-dcscm-canopy.dts"

do_configure:append:ast2700-dcscm() {
    cp ${UNPACKDIR}/ast2700-dcscm-canopy.dts ${S}/arch/arm64/boot/dts/aspeed/
}
