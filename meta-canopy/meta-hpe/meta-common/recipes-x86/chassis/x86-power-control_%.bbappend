FILESEXTRAPATHS:prepend := "${THISDIR}/${PN}:"

SRC_URI += " \
	file://power-config-host0.json \
	file://10-after-chif.conf \
	file://0001-Add-a-minimum-power-off-time-before-power-on.patch \
	"

EXTRA_OEMESON:append = " \
    -Dbutton-passthrough=enabled \
    "

FILES:${PN}:append = " \
	${systemd_system_unitdir}/xyz.openbmc_project.Chassis.Control.Power@.service.d/ \
	"

do_install:append() {
	install -d ${D}/${datadir}/${PN}
	install -m 0644 ${UNPACKDIR}/power-config-host0.json ${D}/${datadir}/${PN}
	install -D -m 0644 ${UNPACKDIR}/10-after-chif.conf \
		${D}${systemd_system_unitdir}/xyz.openbmc_project.Chassis.Control.Power@.service.d/10-after-chif.conf
}
