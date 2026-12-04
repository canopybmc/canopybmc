FILESEXTRAPATHS:prepend := "${THISDIR}/${PN}:"

# 'asset_tag' hosts a persistent, user-settable
# xyz.openbmc_project.Inventory.Decorator.AssetTag on the well-known system
# object /xyz/openbmc_project/inventory/system. Don't enable it together with
# phosphor-inventory-manager-assettag, which creates the same object.
PACKAGECONFIG[asset_tag] = ""
SRC_URI += "${@bb.utils.contains('PACKAGECONFIG', 'asset_tag', 'file://asset_tag.override.yml', '', d)}"
