FILESEXTRAPATHS:prepend := "${THISDIR}/${PN}:"

SRC_URI:append = " \
    file://0001-network_protocol-support-OpenSSH-as-SSH-server.patch \
    file://0002-http2-fix-heap-use-after-free-from-re-entrant-memSen.patch \
    file://0002-Serialize-If-Match-requests-to-the-same-resource.patch \
    "

PACKAGECONFIG:append:df-dbus-logging = " redfish-dbus-log"

PACKAGECONFIG:append = " \
        redfish-dump-log \
"
