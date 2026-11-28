# The operator app (projects/operator-app). Its certificate codec is pp-cpp-core's, net's pp_lib_net_certificate
# (OP008), which links no network code; the certificate operation file and the signing log are apps_core's (op1). This
# folder holds the app's own code as it comes (op2–op6), and a test that the codec built here reads pp-specs' relay
# certificate vectors as every other side does.
if(PP_APPS_BUILD_TESTS)
  add_subdirectory(tests)
endif()
