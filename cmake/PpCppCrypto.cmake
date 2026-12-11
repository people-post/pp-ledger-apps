# people-post/pp-cpp-crypto (pp_crypto, sodium, mldsa_native, mlkem_native, BoringSSL), at its pin (cmake/PpPins.cmake)
# or a local checkout (-DPP_CPP_CRYPTO_SOURCE_DIR).
include(PpPins)

if(TARGET pp_crypto AND TARGET sodium)
  return()
endif()

# Its tests are its own CI's: off inside this build by default (pp-specs cpp-source-layout CS014).
pp_pin_make_available(pp-cpp-crypto)
foreach(_target pp_crypto sodium mldsa_native)
  if(NOT TARGET ${_target})
    message(FATAL_ERROR "pp-cpp-crypto did not define target ${_target}")
  endif()
endforeach()
