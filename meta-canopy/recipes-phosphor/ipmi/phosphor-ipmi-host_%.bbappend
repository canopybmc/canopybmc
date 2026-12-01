FILESEXTRAPATHS:prepend := "${THISDIR}/${PN}:"

SRC_URI:append = " file://0001-user_channel-detect-user-data-file-changes-by-inode.patch"
