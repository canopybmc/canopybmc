project(
    'chif-service',
    'cpp',
    version: '1.0.0',
    license: 'Apache-2.0',
    default_options: [
        'cpp_std=c++23',
        'warning_level=3',
        'werror=true',
    ],
    meson_version: '>=1.3.0',
)

systemd_dep = dependency('systemd')
libsystemd_dep = dependency('libsystemd')
sdbusplus_dep = dependency('sdbusplus')
phosphor_dbus_dep = dependency('phosphor-dbus-interfaces')
phosphor_logging_dep = dependency('phosphor-logging')
stdplus_dep = dependency('stdplus')
zlib_dep = dependency('zlib')
cli11_dep = dependency('CLI11')

systemd_system_unit_dir = systemd_dep.get_variable(
    'systemdsystemunitdir',
    pkgconfig_define: ['prefix', get_option('prefix')],
)

install_data(
    'service_files/xyz.openbmc_project.Chif.service',
    install_dir: systemd_system_unit_dir,
)

udev_dep = dependency('udev')
udev_rules_dir = udev_dep.get_variable(
    'udev_dir',
    pkgconfig_define: ['prefix', get_option('prefix')],
) / 'rules.d'

install_data('service_files/90-chif.rules', install_dir: udev_rules_dir)

core_deps = [
    libsystemd_dep,
    phosphor_dbus_dep,
    phosphor_logging_dep,
    sdbusplus_dep,
    stdplus_dep,
    zlib_dep,
]

chif_core = static_library(
    'chif-core',
    'src/bios_config_service.cpp',
    'src/boot_service.cpp',
    'src/channel.cpp',
    'src/chif_daemon.cpp',
    'src/dbus.cpp',
    'src/ev_storage.cpp',
    'src/flash.cpp',
    'src/health_service.cpp',
    'src/host_event_registry.cpp',
    'src/mdr_bridge.cpp',
    'src/net_config.cpp',
    'src/net_packets.cpp',
    'src/platdef_extract.cpp',
    'src/platdef_query.cpp',
    'src/platform_info.cpp',
    'src/protocol.cpp',
    'src/rom_service.cpp',
    'src/smbios_writer.cpp',
    'src/smif_ev.cpp',
    'src/smif_event_log.cpp',
    'src/smif_i2c.cpp',
    'src/smif_network.cpp',
    'src/smif_platdef.cpp',
    'src/smif_service.cpp',
    'src/sram_regions.cpp',
    'src/trace.cpp',
    'src/uefi_fv.cpp',
    'src/utils.cpp',
    dependencies: core_deps,
)

chif_core_dep = declare_dependency(
    include_directories: include_directories('src'),
    link_with: chif_core,
    dependencies: core_deps,
)

executable(
    'chif',
    'src/main.cpp',
    dependencies: [chif_core_dep, cli11_dep],
    install: true,
    install_dir: get_option('libexecdir'),
)

if get_option('tests').allowed()
    subdir('test')
endif

if get_option('fuzzing').enabled()
    subdir('fuzz')
endif
