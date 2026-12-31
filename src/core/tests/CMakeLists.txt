pp_apps_add_test(apps_core_tests
    vault_test.cpp
    amounts_test.cpp
    key_card_test.cpp
    operations_test.cpp
    fee_rounds_test.cpp
    key_backups_test.cpp
    portable_test.cpp
    certificate_operation_test.cpp
    signing_log_test.cpp
    note_text_test.cpp
    transfer_facts_test.cpp
    operation_store_test.cpp
    localization_test.cpp
    summary_words_test.cpp
    LIBS apps_core)
# The certificate tests read pp-specs' relay certificate vectors (cmake/PpPins.cmake), with their operators' seeds.
pp_pin_make_available(pp-specs FILES_ONLY)
pp_pin_source_dir(pp-specs _pp_specs)
target_compile_definitions(apps_core_tests PRIVATE
    PP_RELAY_CERTIFICATE_VECTORS_PATH="${_pp_specs}/vectors/relay_certificate_vectors.json"
    # The shipped catalogs, read as the apps read them (summary_words_test).
    APPS_LOCALES_DIR="${PROJECT_SOURCE_DIR}/assets/locales")
