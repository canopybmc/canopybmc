#!/bin/sh
# SPDX-License-Identifier: Apache-2.0
set -eu

cd "$(dirname "$0")/.."
BUILD_ROOT=${BUILD_ROOT:-build-ci}

sources() {
    find src test fuzz -name '*.cpp' -o -name '*.hpp'
}

SUBPROJECT_OPTS="-Dsdbusplus:werror=false -Dphosphor-logging:werror=false
    -Dphosphor-dbus-interfaces:werror=false"

run_tests() {
    meson test -C "$1" --print-errorlogs
}

case "${1:-}" in
    format)
        # shellcheck disable=SC2046
        clang-format --dry-run --Werror $(sources)
        meson format --check-only meson.build meson.options test/meson.build \
            fuzz/meson.build
        ;;
    gcc)
        rm -rf "$BUILD_ROOT/gcc"
        CC=gcc CXX=g++ meson setup "$BUILD_ROOT/gcc" \
            -Dbuildtype=debug -Dtests=enabled $SUBPROJECT_OPTS
        meson compile -C "$BUILD_ROOT/gcc"
        run_tests "$BUILD_ROOT/gcc"
        ;;
    sanitize)
        export ASAN_OPTIONS=detect_leaks=1:abort_on_error=1
        export UBSAN_OPTIONS=halt_on_error=1:print_stacktrace=1
        rm -rf "$BUILD_ROOT/sanitize"
        CC=clang CXX=clang++ meson setup "$BUILD_ROOT/sanitize" \
            -Dbuildtype=debug -Dtests=enabled $SUBPROJECT_OPTS \
            -Db_sanitize=address,undefined -Db_lundef=false
        meson compile -C "$BUILD_ROOT/sanitize"
        run_tests "$BUILD_ROOT/sanitize"
        ;;
    tidy)
        rm -rf "$BUILD_ROOT/tidy"
        CC=clang CXX=clang++ meson setup "$BUILD_ROOT/tidy" \
            -Dbuildtype=debug -Dtests=enabled $SUBPROJECT_OPTS
        # The generated D-Bus headers must exist before clang-tidy runs.
        meson compile -C "$BUILD_ROOT/tidy"
        run-clang-tidy -p "$BUILD_ROOT/tidy" -quiet \
            "$(pwd)/(src|test)/.*\.cpp$"
        ;;
    fuzz)
        rm -rf "$BUILD_ROOT/fuzz"
        CC=clang CXX=clang++ meson setup "$BUILD_ROOT/fuzz" \
            -Dbuildtype=debug -Dtests=disabled -Dfuzzing=enabled \
            $SUBPROJECT_OPTS -Db_sanitize=address,undefined -Db_lundef=false
        meson compile -C "$BUILD_ROOT/fuzz"
        for f in "$BUILD_ROOT"/fuzz/fuzz/fuzz_*; do
            [ -x "$f" ] && [ -f "$f" ] || continue
            echo "Fuzzing $(basename "$f")"
            "$f" -max_total_time="${FUZZ_SECONDS:-30}" -rss_limit_mb=2048
        done
        ;;
    *)
        echo "usage: $0 format|gcc|sanitize|tidy|fuzz" >&2
        exit 2
        ;;
esac
