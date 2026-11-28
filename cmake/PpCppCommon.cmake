# people-post/pp-cpp-common (target pp_common), at its pin (cmake/PpPins.cmake) or a local checkout
# (-DPP_CPP_COMMON_SOURCE_DIR).
include(PpPins)

if(TARGET pp_common)
  return()
endif()

set(PP_COMMON_BUILD_TESTS OFF CACHE BOOL "Build pp-cpp-common tests" FORCE)

pp_pin_make_available(pp-cpp-common)
if(NOT TARGET pp_common)
  message(FATAL_ERROR "pp-cpp-common did not define target pp_common")
endif()
