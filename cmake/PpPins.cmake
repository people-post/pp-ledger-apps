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
pp_pin(pp-cpp-common  TAG v1.10.0)         # all: the runtime, JSON
pp_pin(pp-cpp-crypto  TAG v2.1.0)          # all: sodium, ML-DSA, BoringSSL (namespace pp::crypto)
pp_pin(pp-ledger      TAG lib-v2.2.0)      # all: the operation file, the client and chain libraries (pp::ledger)
pp_pin(pp-cpp-ui      TAG v0.6.4)          # the apps' GUI
pp_pin(pp-cpp-core    TAG v2.4.0)          # the relay certificate codec (pp_core_net_cert), the card (pp_core_people_card)
pp_pin(pp-cpp-amp     TAG v9.5.0)          # pp-ledger's client; pp-cpp-core's base (as far as the certificate links it)
pp_pin(pp-cpp-mesh    TAG v11.0.0)         # pp-cpp-core's base (likewise)
pp_pin(pp-specs       TAG v1.3.0)          # tests: the shared contracts' frozen vectors
pp_pin(pp-cpp-third-party TAG v1.0.0)     # tests: googletest (pp-specs cpp-source-layout CS020)
