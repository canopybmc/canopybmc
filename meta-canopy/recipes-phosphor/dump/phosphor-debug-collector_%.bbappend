PACKAGECONFIG:append = " dump-rotate-config"

EXTRA_OEMESON:append = " \
    -DBMC_DUMP_MAX_SIZE=1024 \
    -DBMC_DUMP_MIN_SPACE_REQD=1024 \
    -DBMC_DUMP_TOTAL_SIZE=1024 \
    "

# json output does not format the json and saves space because of no
# whitespaces and newlines.
do_install[postfuncs] += "journal_plain_json"
journal_plain_json() {
    sed -i 's/-o json-pretty/-o json/' \
        ${D}${dreport_plugin_dir}/journalpretty
}
