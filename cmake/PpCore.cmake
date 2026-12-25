# people-post/pp-cpp-core: the relay certificate codec (operator-app OP008), the card (pp-specs cards SC010) and the
# payment request codec (pp-specs contracts/relay/PAYMENT.md), all network-free, and what they build on (error, crypto,
# people, directory, base). Fetched at its pin (cmake/PpPins.cmake) or a
# local checkout (-DPP_CPP_CORE_SOURCE_DIR, -DPP_SIBLINGS_DIR). Not added as a project: its cmake/ joins the module
# path after this tree's, and only the modules those two link are added here (EXCLUDE_FROM_ALL).
include_guard(GLOBAL)
include(PpPins)

pp_pin_make_available(pp-cpp-core FILES_ONLY)
pp_pin_source_dir(pp-cpp-core PP_CPP_CORE_DIR)
list(APPEND CMAKE_MODULE_PATH "${PP_CPP_CORE_DIR}/cmake")

# Headless: the certificate codec draws nothing. Core's own tests run in its CI.
# Names are pp-cpp-core's, v7 to v9 (PP_HEADLESS, PP_CORE_BUILD_TESTS, PP_WARNINGS_AS_ERRORS).
set(PP_HEADLESS ON CACHE BOOL "pp-cpp-core modules built here are headless" FORCE)
set(PP_CORE_BUILD_TESTS OFF CACHE BOOL "pp-cpp-core's own tests (its CI runs them)" FORCE)
set(PP_WARNINGS_AS_ERRORS ${PP_APPS_WARNINGS_AS_ERRORS})
set(PP_APP_ROOT "${PROJECT_SOURCE_DIR}")

include(PpCoreWarnings)
include(PpCoreCapability)
include(PpCoreBase)
include(PpCppMeshTypes)
include(PpCoreDependencies)

# src/core/<module>/, only as far as pp_core_net_cert links (its CMakeLists is under net/certificate).
set(_pp_core_modules types base error crypto directory people)
foreach(_pp_mod IN LISTS _pp_core_modules)
  add_subdirectory("${PP_CORE_ROOT}/src/core/${_pp_mod}" "${PROJECT_BINARY_DIR}/core/${_pp_mod}" EXCLUDE_FROM_ALL)
endforeach()
add_subdirectory("${PP_CORE_ROOT}/src/core/net/certificate" "${PROJECT_BINARY_DIR}/core/net/certificate"
                 EXCLUDE_FROM_ALL)

if(NOT TARGET pp_core_net_cert)
  message(FATAL_ERROR "pp-cpp-core did not define pp_core_net_cert (the relay certificate codec)")
endif()
# The payment request a wallet reads (pp_core_payment_codec): on pp_common alone, added by core's own module.
include(PpCorePaymentCodec)

if(NOT TARGET pp_core_people_card)
  message(FATAL_ERROR "pp-cpp-core did not define pp_core_people_card (the card, pp-specs contracts/sharing)")
endif()
