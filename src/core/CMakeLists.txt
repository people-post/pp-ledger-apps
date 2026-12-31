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
    TransferFacts.cpp
    TransferFacts.h
    UnitNames.h
    Vault.cpp
    Vault.h
)
target_include_directories(apps_core PUBLIC ${PROJECT_SOURCE_DIR}/src)
# English is built in (EnglishCatalog.cpp, from assets/locales/en.json): every screen and test reads real English
# with no asset at hand, and the app loads only the chosen language's file.
set(_apps_en_json ${PROJECT_SOURCE_DIR}/assets/locales/en.json)
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS ${_apps_en_json})
file(READ ${_apps_en_json} APPS_ENGLISH_CATALOG_JSON)
string(FIND "${APPS_ENGLISH_CATALOG_JSON}" ")en_json\"" _apps_en_delimiter)
if(NOT _apps_en_delimiter EQUAL -1)
  message(FATAL_ERROR "assets/locales/en.json holds the raw string's delimiter")
endif()
configure_file(EnglishCatalog.cpp.in ${CMAKE_CURRENT_BINARY_DIR}/EnglishCatalog.cpp @ONLY)
target_sources(apps_core PRIVATE ${CMAKE_CURRENT_BINARY_DIR}/EnglishCatalog.cpp)
# pp_core_net_cert: pp-cpp-core's relay certificate codec (operator-app OP008); pp_core_people_card: its card (pp-specs
# contracts/sharing); pp_core_payment_codec: its payment request and reference codec. None links network code.
target_link_libraries(apps_core PUBLIC pp::operation pp_core_net_cert pp_core_people_card pp_core_payment_codec pp_common
                      sodium)
pp_apps_apply_warnings(apps_core)

if(PP_APPS_BUILD_TESTS)
  add_subdirectory(tests)
endif()
