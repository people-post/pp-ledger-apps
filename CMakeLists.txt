# pp-ledger-apps: desktop apps for pp-ledger — its system key holders', token issuers', the fee
# account's, and everyone's wallet (Linux, macOS).
cmake_minimum_required(VERSION 3.24)

# The release workflow sets the version from its tag (v1.2.3).
set(PP_APPS_VERSION "0.1.0" CACHE STRING "Version of the apps and packages")

# macOS: pin the minimum macOS before project(). Unpinned, clang targets the build machine's own version,
# so a newer CI runner (macos-15) would quietly raise what the apps need. 14.0 is what the macos-14 runners
# built for (packaging/macos/Info.plist.in says the same).
if(CMAKE_HOST_APPLE AND NOT CMAKE_OSX_DEPLOYMENT_TARGET)
  set(CMAKE_OSX_DEPLOYMENT_TARGET "14.0" CACHE STRING "Minimum macOS version for the apps" FORCE)
endif()
project(pp-ledger-apps VERSION ${PP_APPS_VERSION} LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)
if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
  set(CMAKE_BUILD_TYPE Release CACHE STRING "Build type" FORCE)
endif()

option(PP_APPS_BUILD_TESTS "Build the unit tests" ON)
# Development only (never in a release): a fixture tool, and apps unlocking with
# $PP_APPS_DEV_PASSPHRASE / opening a screen with --show, for screenshots.
option(PP_APPS_DEV_HOOKS "Development hooks (fixture tool, unattended unlock)" OFF)
# A release build (the release workflow sets it): no path of the build machine in the binaries, so
# anyone rebuilding the same source gets the same bytes (projects/wallet-app WL007).
option(PP_APPS_RELEASE "A release build: reproducible binaries" OFF)
# Paths in debug info and __FILE__ relative to the source and build trees, for every target fetched too.
add_compile_options("-ffile-prefix-map=${PROJECT_SOURCE_DIR}=." "-ffile-prefix-map=${PROJECT_BINARY_DIR}=build")

list(APPEND CMAKE_MODULE_PATH "${PROJECT_SOURCE_DIR}/cmake")
include(AppsWarnings)
# The pin list (every people-post library's tag), then each library: pp-cpp-common and pp-cpp-crypto first (pp-ledger
# and pp-cpp-core reuse them), pp-cpp-core's capabilities before pp-cpp-ui (its FreeType reuses core's zlib).
include(PpPins)
include(PpCppCommon)
include(PpCppCrypto)
include(PpLedger)
include(PpCore)
include(PpCppUi)
if(PP_APPS_BUILD_TESTS)
  include(AppsTesting)
  enable_testing()
endif()

include(AppsApps)
add_subdirectory(src)
include(AppsPackaging)
