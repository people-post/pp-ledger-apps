# GoogleTest, pp-cpp-third-party's (its pin in cmake/PpPins.cmake; pp-specs cpp-source-layout CS020), and a helper
# registering a test executable.
include(PpPins)

if(NOT TARGET GTest::gtest)
  pp_pin_make_available(pp-cpp-third-party)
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
