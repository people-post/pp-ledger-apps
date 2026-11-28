# people-post/pp-cpp-ui (ui:: engine, SDL3 + OpenGL 3 backend), at its pin (cmake/PpPins.cmake) or a local checkout
# (-DPP_CPP_UI_SOURCE_DIR).
include(PpPins)


set(PP_UI_BUILD_TESTS OFF CACHE BOOL "Build pp-cpp-ui standalone tests" FORCE)
set(UI_TESTS OFF CACHE BOOL "Build UI engine unit tests" FORCE)
# Its -Werror follows ours, as pp-ledger's (PpLedger.cmake).
set(PP_UI_WARNINGS_AS_ERRORS ${PP_APPS_WARNINGS_AS_ERRORS})
set(FT_DISABLE_BROTLI ON CACHE BOOL "" FORCE)
set(FT_REQUIRE_BROTLI OFF CACHE BOOL "" FORCE)

pp_pin_make_available(pp-cpp-ui)

if(NOT TARGET pp_ui OR NOT TARGET pp_ui_backend OR NOT TARGET ui::core)
  message(FATAL_ERROR "pp-cpp-ui did not define pp_ui / pp_ui_backend / ui::core")
endif()
if(NOT PP_UI_SDL3_TARGET OR NOT PP_UI_SDL3_IMAGE_TARGET)
  message(FATAL_ERROR "pp-cpp-ui did not export PP_UI_SDL3_TARGET / PP_UI_SDL3_IMAGE_TARGET")
endif()
