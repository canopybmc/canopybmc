FILESEXTRAPATHS:prepend := "${THISDIR}/${PN}:"

SRC_URI:append = " \
    file://0004-rakp-prevent-RAKP1-relabeling-of-active-sessions.patch \
    file://0005-rakp-reject-RAKP3-against-stale-or-default-key-mater.patch \
"
