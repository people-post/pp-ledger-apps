# people-post/pp-cpp-core (pp-browser projects/capability-repos CR027): the capabilities apps share. The operator app
# takes the relay certificate code from it (projects/operator-app OP008): net's pp_lib_net_certificate, which links no
# network code (the Signer's check, AD005), with what it builds on, people and base. Fetched at its pin (cmake/PpPins.cmake) or found at -DPP_CPP_CORE_SOURCE_DIR, never added as a
# project: its cmake/ joins the module path after this tree's, and the three folders are added here. Their targets
# build only as far as something here links them (EXCLUDE_FROM_ALL), with pp-cpp-amp and pp-cpp-mesh, which base needs
# at configure.
include_guard(GLOBAL)
include(PpPins)

pp_pin_make_available(pp-cpp-core FILES_ONLY)
pp_pin_source_dir(pp-cpp-core PP_CPP_CORE_DIR)
list(APPEND CMAKE_MODULE_PATH "${PP_CPP_CORE_DIR}/cmake")

# Core's build settings: headless (core draws nothing), its tests not built here (its own CI runs them), its -Werror
# following ours.
set(PP_BROWSER_HEADLESS ON CACHE BOOL "pp-cpp-core's capabilities: headless" FORCE)
set(PP_BROWSER_BUILD_TESTS OFF CACHE BOOL "pp-cpp-core's own tests (its CI runs them)" FORCE)
set(PP_BROWSER_WARNINGS_AS_ERRORS ${PP_APPS_WARNINGS_AS_ERRORS})
# The app's root, where an app target's own src/ is (core's lib helpers; none here uses them).
set(PP_APP_ROOT "${PROJECT_SOURCE_DIR}")
include(Platform)
include(PpBrowserWarnings)
include(PpBrowserCapability)
include(PpCppAmp)
include(PpCppMesh)
include(PpCoreDependencies)
find_package(Threads REQUIRED)

foreach(_pp_cap base people net)
  add_subdirectory("${PP_CPP_CORE_DIR}/capabilities/${_pp_cap}" "${PROJECT_BINARY_DIR}/capabilities/${_pp_cap}"
                   EXCLUDE_FROM_ALL)
endforeach()
