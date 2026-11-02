FILESEXTRAPATHS:prepend := "${THISDIR}/${PN}:"

SRC_URI:append = " file://80-canopy.preset"

# Backport of the following openembedded-core commits, drop once OpenBMC
# picks them up:
#   6feb8fee75 systemd: add ukify packageconfig
#   2ea15e0cf3 systemd: add sysinstall packageconfig
#   9781d2da2c systemd: add hwdb packageconfig
#   6327636672 systemd: add fdisk packageconfig
PACKAGECONFIG[fdisk] = "-Dfdisk=enabled,-Dfdisk=disabled"
PACKAGECONFIG[hwdb] = "-Dhwdb=true,-Dhwdb=false"
PACKAGECONFIG[sysinstall] = "-Dsysinstall=true,-Dsysinstall=false"
PACKAGECONFIG[ukify] = "-Dukify=enabled,-Dukify=disabled"

RRECOMMENDS:${PN}:remove = "${@bb.utils.contains('PACKAGECONFIG', 'hwdb', '', 'udev-hwdb', d)}"

python __anonymous() {
    if bb.utils.contains('PACKAGECONFIG', 'repart', True, False, d) and not bb.utils.contains('PACKAGECONFIG', 'fdisk', True, False, d):
        bb.error("PACKAGECONFIG[repart] requires PACKAGECONFIG[openssl] and PACKAGECONFIG[fdisk]")

    if bb.utils.contains('PACKAGECONFIG', 'homed', True, False, d) and not bb.utils.contains('PACKAGECONFIG', 'fdisk', True, False, d):
        bb.error("PACKAGECONFIG[homed] requires PACKAGECONFIG[userdb], PACKAGECONFIG[openssl], PACKAGECONFIG[cryptsetup] and PACKAGECONFIG[fdisk]")

    if bb.utils.contains('PACKAGECONFIG', 'sysinstall', True, False, d) and not bb.utils.contains('PACKAGECONFIG', 'repart', True, False, d):
        bb.warn("PACKAGECONFIG[sysinstall] may call commands from PACKAGECONFIG[repart]. Consider adding it")
}

do_install:append() {
    for f in systemd-storage-block systemd-storage-fs systemd-report \
             systemd-report-basic systemd-report-cgroup; do
        rm ${D}${nonarch_libdir}/systemd/${f}
    done
    rm ${D}${bindir}/storagectl ${D}${bindir}/systemd-mstack
    rm ${D}${base_sbindir}/mount.storage ${D}${base_sbindir}/mount.mstack
    for f in systemd-storage-block.socket systemd-storage-block@.service \
             systemd-storage-fs.socket systemd-storage-fs@.service \
             systemd-report-basic.socket systemd-report-basic@.service \
             systemd-report-cgroup.socket systemd-report-cgroup@.service \
             sockets.target.wants/systemd-storage-block.socket \
             sockets.target.wants/systemd-storage-fs.socket; do
        rm ${D}${systemd_system_unitdir}/${f}
    done
    for f in systemd-storage-fs.socket systemd-storage-fs@.service \
             sockets.target.wants/systemd-storage-fs.socket; do
        rm ${D}${systemd_user_unitdir}/${f}
    done
    rm ${D}${datadir}/polkit-1/actions/io.systemd.storage.policy

    install -m 0644 ${UNPACKDIR}/80-canopy.preset \
        ${D}${systemd_unitdir}/system-preset/80-canopy.preset

    # BMCs have no EFI, so there is no EFI pstore backend to load.
    install -d ${D}${sysconfdir}/systemd/system
    ln -sf /dev/null ${D}${sysconfdir}/systemd/system/modprobe@efi_pstore.service

    # Only mount fusectl when the fuse module is loaded instead of
    # unconditionally trying to modprobe fuse on every boot.
    rm ${D}${systemd_system_unitdir}/sysinit.target.wants/sys-fs-fuse-connections.mount
}
