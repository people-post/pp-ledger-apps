# apps_core: vault, key cards and address book, the operation workflow. No network code: the
# Signer links this and the UI only (DESIGN.md § Shape of the code, AD005).
add_library(apps_core STATIC
    AddressBook.cpp
    Amounts.cpp
    Amounts.h
    AddressBook.h
    AtomicFile.cpp
    AtomicFile.h
    CertificateOperation.cpp
    CertificateOperation.h
    FeeRounds.cpp
    FeeRounds.h
    KeyCard.cpp
    KeyCard.h
    KeyBackups.cpp
    KeyBackups.h
    Localization.cpp
    Localization.h
    NoteText.cpp
    NoteText.h
    OperationStore.cpp
    OperationStore.h
    Operations.cpp
    Operations.h
    Roles.cpp
    Roles.h
    SharedFiles.cpp
    SharedFiles.h
    SigningLog.cpp
    SigningLog.h
    TokenUnits.cpp
    TokenUnits.h
    UnitNames.h
    Vault.cpp
    Vault.h
)
target_include_directories(apps_core PUBLIC ${PROJECT_SOURCE_DIR}/src)
# pp_core_net_cert: pp-cpp-core's relay certificate codec (operator-app OP008); pp_core_people_card: its card (pp-specs
# contracts/sharing); pp_core_payment_codec: its payment request and reference codec. None links network code.
target_link_libraries(apps_core PUBLIC pp::operation pp_core_net_cert pp_core_people_card pp_core_payment_codec pp_common
                      sodium)
pp_apps_apply_warnings(apps_core)

if(PP_APPS_BUILD_TESTS)
  add_subdirectory(tests)
endif()
