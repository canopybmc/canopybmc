FILESEXTRAPATHS:prepend := "${THISDIR}/${PN}:"

SRC_URI:append = " \
    file://0001-imjournal-stop-invalidation-reopen-busy-loop.patch \
    "
