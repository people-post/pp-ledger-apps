# people-post/pp-ledger, libraries only (its apps are not built when embedded): pp::operation (the
# operation file, network-free — all the Signer links), pp::client and pp::chain (the role apps).
# At its pin (cmake/PpPins.cmake), or a local checkout (-DPP_LEDGER_SOURCE_DIR).
include(PpPins)

# Its -Werror follows ours: a plain variable overrides pp-ledger's option() (CMP0077), in a fresh or an existing build
# folder. A pp-ledger release before PP_LEDGER_WARNINGS_AS_ERRORS ignores it.
set(PP_LEDGER_WARNINGS_AS_ERRORS ${PP_APPS_WARNINGS_AS_ERRORS})

pp_pin_make_available(pp-ledger)
foreach(_target pp::operation pp::client)
  if(NOT TARGET ${_target})
    message(FATAL_ERROR "pp-ledger did not define target ${_target}")
  endif()
endforeach()
