# libFuzzer harnesses, built with clang and -Dfuzzing=enabled:
#   CC=clang CXX=clang++ meson setup build-fuzz -Dfuzzing=enabled \
#       -Db_sanitize=address,undefined -Db_lundef=false
#   build-fuzz/fuzz/fuzz_packet -max_total_time=60
foreach f : ['packet', 'flash', 'store', 'event']
    executable(
        'fuzz_' + f,
        'fuzz_' + f + '.cpp',
        dependencies: chif_core_dep,
        cpp_args: ['-fsanitize=fuzzer'],
        link_args: ['-fsanitize=fuzzer'],
    )
endforeach
