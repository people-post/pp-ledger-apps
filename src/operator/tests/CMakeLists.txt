# pp-specs' vectors, at the pin (cmake/PpPins.cmake): files only.
pp_pin_make_available(pp-specs FILES_ONLY)
pp_pin_source_dir(pp-specs _pp_specs)
pp_apps_add_test(apps_operator_tests
    relay_certificate_vectors_test.cpp
    LIBS pp_lib_net_certificate)
target_compile_definitions(apps_operator_tests PRIVATE
    PP_RELAY_CERTIFICATE_VECTORS_PATH="${_pp_specs}/vectors/relay_certificate_vectors.json")
