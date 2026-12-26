gtest_dep = dependency('gtest', main: true, disabler: true, required: false)
gmock_dep = dependency('gmock', disabler: true, required: false)
if not gtest_dep.found() or not gmock_dep.found()
    gtest_proj = import('cmake').subproject('googletest', required: false)
    if gtest_proj.found()
        gtest_dep = declare_dependency(
            dependencies: [
                dependency('threads'),
                gtest_proj.dependency('gtest'),
                gtest_proj.dependency('gtest_main'),
            ],
        )
        gmock_dep = gtest_proj.dependency('gmock')
    else
        assert(
            not get_option('tests').enabled(),
            'Googletest is required if tests are enabled',
        )
    endif
endif

tests = [
    'bios_config_service',
    'boot_service',
    'ev_storage',
    'health_service',
    'host_event_registry',
    'net_config',
    'net_packets',
    'platdef_extract',
    'platdef_query',
    'platform_info',
    'protocol',
    'rom_service',
    'smif_event_log',
    'smbios_writer',
    'sram_regions',
    'trace',
    'wire',
]

foreach t : tests
    test(
        t,
        executable(
            'test_' + t,
            'test_' + t + '.cpp',
            dependencies: [chif_core_dep, gtest_dep, gmock_dep],
        ),
    )
endforeach
