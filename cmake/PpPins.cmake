# pp-ledger-apps' pin list: every people-post library these apps build against, at one release tag each, in one place
# (pp-browser projects/capability-repos CR012: the app owns the version set). The cmake/Pp<Lib>.cmake files add each
# library with its options and hold no tag; the mechanism is cmake/PpFetchPin.cmake, a byte copy of pp-cpp-common's
# (scripts/check_common_cmake_copies.sh).
#
# Bump a pin here, and only here. -D<PREFIX>_GIT_TAG=… overrides one tag for a build, -D<PREFIX>_SOURCE_DIR=… one
# library's source, -DPP_SIBLINGS_DIR=.. all of them (never in a release build). The versions follow pp-browser's
# where both build a library: pp-cpp-core's capabilities are built against them there.
include_guard(GLOBAL)
include(PpFetchPin)

#      repo           tag                  used by
pp_pin(pp-cpp-common  TAG v1.15.0)         # all: the runtime, JSON
pp_pin(pp-cpp-crypto  TAG v2.2.0)          # all: sodium, ML-DSA, BoringSSL (namespace pp::crypto)
pp_pin(pp-ledger      TAG lib-v4.4.0)      # all: the operation file, the client and chain libraries (pp::ledger)
pp_pin(pp-cpp-ui      TAG v0.9.3)          # the apps' GUI
pp_pin(pp-cpp-core    TAG v7.20.1)         # the relay certificate codec (pp_core_net_cert), the card (pp_core_people_card),
                                           # the payment request (pp_core_payment_codec)
pp_pin(pp-cpp-amp     TAG v9.9.1)          # pp-ledger's client
pp_pin(pp-cpp-mesh-types TAG v2.6.0)      # pp-cpp-core's people module, which the certificate links (the mesh's vocabulary)
pp_pin(pp-specs       TAG v1.5.0)          # tests: the shared contracts' frozen vectors
pp_pin(pp-cpp-third-party TAG v1.2.1)     # zlib (pp-cpp-core's curl); tests: googletest (pp-specs cpp-source-layout CS020)
