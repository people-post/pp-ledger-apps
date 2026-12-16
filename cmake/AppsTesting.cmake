# GoogleTest, pp-cpp-third-party's (its pin in cmake/PpPins.cmake; pp-specs cpp-source-layout CS020), and a helper
# registering a test executable.
include(PpPins)

if(NOT TARGET GTest::gtest)
  # Its googletest module alone (pp-cpp-third-party v1.1.0+): another module, such as pp-cpp-core's zlib, may have
  # fetched the repository already.
  pp_pin_make_available(pp-cpp-third-party FILES_ONLY)
  pp_pin_source_dir(pp-cpp-third-party _pp_apps_third_party)
  include("${_pp_apps_third_party}/cmake/PpThirdPartyGoogletest.cmake")
endif()
include(GoogleTest)

# pp_apps_add_test(<name> <sources...> LIBS <libs...>)
function(pp_apps_add_test name)
  cmake_parse_arguments(ARG "" "" "LIBS" ${ARGN})
  add_executable(${name} ${ARG_UNPARSED_ARGUMENTS})
  target_link_libraries(${name} PRIVATE ${ARG_LIBS} GTest::gtest GTest::gtest_main)
  pp_apps_apply_warnings(${name})
  gtest_discover_tests(${name} DISCOVERY_MODE PRE_TEST)
endfunction()
