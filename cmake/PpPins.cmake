# pp-ledger-apps' pin list: every people-post library these apps build against, at one release tag each, in one place
# (pp-browser projects/capability-repos CR012: the app owns the version set). The cmake/Pp<Lib>.cmake files add each
# library with its options and hold no tag; the mechanism is cmake/PpFetchPin.cmake (pp-browser's).
#
# Bump a pin here, and only here. -D<PREFIX>_GIT_TAG=… overrides one tag for a build, -D<PREFIX>_SOURCE_DIR=… one
# library's source, -DPP_SIBLINGS_DIR=.. all of them (never in a release build). The versions follow pp-browser's
# where both build a library: pp-cpp-core's capabilities are built against them there.
include_guard(GLOBAL)
include(PpFetchPin)

#      repo           tag                  used by
pp_pin(pp-cpp-common  TAG v1.5.2)          # all: the runtime, JSON
pp_pin(pp-cpp-crypto  TAG v1.4.1)          # all: sodium, ML-DSA, BoringSSL
pp_pin(pp-ledger      TAG release/v1.8.1)  # all: the operation file, the client and chain libraries
pp_pin(pp-cpp-ui      TAG v0.4.0)          # the apps' GUI
pp_pin(pp-cpp-core    TAG v0.1.3)          # the operator app: base, people, net (the relay certificate; OP008)
pp_pin(pp-cpp-amp     TAG v6.1.0)          # pp-cpp-core's base (built only as far as net links it)
pp_pin(pp-cpp-mesh    TAG v10.2.0)         # pp-cpp-core's base (likewise)
pp_pin(pp-specs       TAG v1.0.0)          # tests: the shared contracts' frozen vectors
