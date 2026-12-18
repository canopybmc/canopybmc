FILESEXTRAPATHS:prepend := "${THISDIR}/${PN}:"

SRC_URI:append = " \
    file://0001-network_protocol-support-OpenSSH-as-SSH-server.patch \
    file://0002-Serialize-If-Match-requests-to-the-same-resource.patch \
    file://0003-Inventory-look-up-the-AssetTag-provider-by-interface.patch \
    "

PACKAGECONFIG:append:df-dbus-logging = " redfish-dbus-log"

PACKAGECONFIG:append = " \
        redfish-dump-log \
"
