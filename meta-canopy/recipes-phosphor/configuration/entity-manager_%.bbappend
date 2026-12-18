PACKAGECONFIG[validate-json] = "\
    -Dvalidate-json=true, \
    -Dvalidate-json=false, \
    ${PYTHON_PN}-jsonschema-native ${PYTHON_PN}-referencing nlohmann-json-native valijson-native"
