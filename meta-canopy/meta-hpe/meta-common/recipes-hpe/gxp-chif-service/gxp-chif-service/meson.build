project(
    'gxp-chif-svc',
    'cpp',
    version: '1.0.0',
    license: 'Apache-2.0',
    default_options: [
        'cpp_std=c++23',
        'warning_level=3',
        'werror=true',
    ],
    meson_version: '>=0.63.0',
)

systemd_dep = dependency('systemd')
sdbusplus_dep = dependency('sdbusplus')
phosphor_dbus_dep = dependency('phosphor-dbus-interfaces')
phosphor_logging_dep = dependency('phosphor-logging')
zlib_dep = dependency('zlib')

systemd_system_unit_dir = systemd_dep.get_variable(
    'systemdsystemunitdir',
    pkgconfig_define: ['prefix', get_option('prefix')],
)

install_data(
    'service_files/xyz.openbmc_project.GxpChif.service',
    install_dir: systemd_system_unit_dir,
)

udev_dep = dependency('udev')
udev_rules_dir = udev_dep.get_variable(
    'udev_dir',
    pkgconfig_define: ['prefix', get_option('prefix')],
) / 'rules.d'

install_data(
    'service_files/90-gxp-chif.rules',
    install_dir: udev_rules_dir,
)

src_files = files(
    'src/main.cpp',
    'src/chif_daemon.cpp',
    'src/boot_service.cpp',
    'src/bios_config_service.cpp',
    'src/smif_service.cpp',
    'src/smif_network.cpp',
    'src/net_config.cpp',
    'src/health_service.cpp',
    'src/ev_storage.cpp',
    'src/sram_regions.cpp',
    'src/uefi_fv.cpp',
    'src/platdef_extract.cpp',
    'src/platdef_query.cpp',
    'src/rom_service.cpp',
    'src/smbios_writer.cpp',
    'src/mdr_bridge.cpp',
    'src/utils.cpp',
)

executable(
    'chif',
    src_files,
    dependencies: [
        sdbusplus_dep,
        phosphor_dbus_dep,
        phosphor_logging_dep,
        systemd_dep,
        zlib_dep,
    ],
    install: true,
    install_dir: get_option('bindir'),
)

if get_option('tests').enabled()
    gtest_dep = dependency('gtest', main: true)
    gtest_main_dep = dependency('gtest_main')

    test_src_common = files(
        'src/smif_service.cpp',
        'src/platdef_query.cpp',
        'src/smif_network.cpp',
        'src/net_config.cpp',
        'src/health_service.cpp',
        'src/ev_storage.cpp',
        'src/sram_regions.cpp',
        'src/rom_service.cpp',
        'src/smbios_writer.cpp',
        'src/mdr_bridge.cpp',
        'src/chif_daemon.cpp',
        'src/boot_service.cpp',
        'src/bios_config_service.cpp',
        'src/utils.cpp',
    )

    test_packet = executable(
        'test_packet',
        'test/test_packet.cpp',
        test_src_common,
        dependencies: [
            gtest_dep,
            gtest_main_dep,
            sdbusplus_dep,
            phosphor_dbus_dep,
            phosphor_logging_dep,
            systemd_dep,
            zlib_dep,
        ],
    )
    test('packet', test_packet)

    test_smbios_writer = executable(
        'test_smbios_writer',
        'test/test_smbios_writer.cpp',
        test_src_common,
        dependencies: [
            gtest_dep,
            gtest_main_dep,
            sdbusplus_dep,
            phosphor_dbus_dep,
            phosphor_logging_dep,
            systemd_dep,
            zlib_dep,
        ],
    )
    test('smbios_writer', test_smbios_writer)

    test_rom_service = executable(
        'test_rom_service',
        'test/test_rom_service.cpp',
        test_src_common,
        dependencies: [
            gtest_dep,
            gtest_main_dep,
            sdbusplus_dep,
            phosphor_dbus_dep,
            phosphor_logging_dep,
            systemd_dep,
            zlib_dep,
        ],
    )
    test('rom_service', test_rom_service)

    test_boot_service = executable(
        'test_boot_service',
        'test/test_boot_service.cpp',
        test_src_common,
        dependencies: [
            gtest_dep,
            gtest_main_dep,
            sdbusplus_dep,
            phosphor_dbus_dep,
            phosphor_logging_dep,
            systemd_dep,
            zlib_dep,
        ],
    )
    test('boot_service', test_boot_service)

    test_bios_config_service = executable(
        'test_bios_config_service',
        'test/test_bios_config_service.cpp',
        test_src_common,
        dependencies: [
            gtest_dep,
            gtest_main_dep,
            sdbusplus_dep,
            phosphor_dbus_dep,
            phosphor_logging_dep,
            systemd_dep,
            zlib_dep,
        ],
    )
    test('bios_config_service', test_bios_config_service)

    test_health_service = executable(
        'test_health_service',
        'test/test_health_service.cpp',
        test_src_common,
        dependencies: [
            gtest_dep,
            gtest_main_dep,
            sdbusplus_dep,
            phosphor_dbus_dep,
            phosphor_logging_dep,
            systemd_dep,
            zlib_dep,
        ],
    )
    test('health_service', test_health_service)

    test_platdef_query = executable(
        'test_platdef_query',
        'test/test_platdef_query.cpp',
        'src/platdef_query.cpp',
        dependencies: [gtest_dep, gtest_main_dep],
    )
    test('platdef_query', test_platdef_query)

    test_ev_storage = executable(
        'test_ev_storage',
        'test/test_ev_storage.cpp',
        'src/ev_storage.cpp',
        'src/sram_regions.cpp',
        dependencies: [
            gtest_dep,
            gtest_main_dep,
            phosphor_logging_dep,
            zlib_dep,
        ],
    )
    test('ev_storage', test_ev_storage)

    test_sram_regions = executable(
        'test_sram_regions',
        'test/test_sram_regions.cpp',
        'src/sram_regions.cpp',
        dependencies: [
            gtest_dep,
            gtest_main_dep,
            phosphor_logging_dep,
            zlib_dep,
        ],
    )
    test('sram_regions', test_sram_regions)
endif
