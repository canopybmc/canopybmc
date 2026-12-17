FILESEXTRAPATHS:prepend := "${THISDIR}/${PN}:"

KBRANCH:kommando-ipmi-card = "dev-7.3"
LINUX_VERSION:kommando-ipmi-card = "7.3.9"
SRCREV:kommando-ipmi-card = "0d39a5db708b79b5326fa2a6a2e3f3cdbf4fa76b"

SRC_URI:append:kommando-ipmi-card = " \
     file://kommando-ipmi-card.cfg \
     file://aspeed-bmc-asus-kommando-ipmi-card.dts \
     file://bmc-device/v5-0001-dt-bindings-serial-8250-aspeed-add-ast2600-and-as.patch \
     file://bmc-device/v5-0002-serial-8250_aspeed_vuart-add-aspeed-ast2600-vuart.patch \
     file://bmc-device/v5-0003-serial-8250_aspeed_vuart-add-VUART-over-PCI.patch \
     file://bmc-device/v5-0005-ARM-dts-aspeed-g6-Change-vuart-compatible-string-.patch \
     file://bmc-device/v5-0006-ARM-dts-aspeed-g6-add-aspeed-vuart-over-pci-prop-.patch \
     file://pcie-lpc/v2-0001-ipmi-kcs_bmc_aspeed-g6-Add-KCS-Channel-4-over-PCI.patch \
     file://pcie-lpc/v2-0002-ARM-dts-aspeed-g6-add-pcie-kcs4.patch \
    "

do_configure:prepend:kommando-ipmi-card() {
    # copy the new dts file to the dts aspeed folder
    install -m 0644 ${UNPACKDIR}/aspeed-bmc-asus-kommando-ipmi-card.dts \
        ${S}/arch/arm/boot/dts/aspeed/aspeed-bmc-asus-kommando-ipmi-card.dts
}
