#!/bin/sh
# Merge the iOS build (engine + its vcpkg libraries) into one static library
# for a host app, with the runtime assets next to it:
#   out/ios/dist/libkrkr2_ios.a, libkrkr2_plugins.a (link with -force_load),
#   out/ios/dist/include/krkr2_ios.h,
#   out/ios/dist/resources/
# Run after `cmake --build out/ios/release`.
set -e
cd "$(dirname "$0")/../.."
BUILD=out/ios/release
DIST=out/ios/dist
TRIPLET=${VCPKG_TARGET_TRIPLET:-arm64-ios-release}
rm -rf "$DIST"
mkdir -p "$DIST/include"
# The plugins register themselves from static initializers: the host links
# libkrkr2_plugins.a with -force_load (as the desktop build does). Everything
# else (engine + vcpkg libraries) goes into libkrkr2_ios.a.
PLUGINS=$(find "$BUILD/cpp/plugins" -name '*.a' | sort)
LIBS=$(find "$BUILD" -name '*.a' -not -path "*/vcpkg_installed/*" -not -path "$BUILD/cpp/plugins/*" | sort)
DEPS=$(find "$BUILD/vcpkg_installed/$TRIPLET/lib" -maxdepth 1 -name '*.a' | sort)
merge() {
    out=$1; shift
    libtool -static -no_warning_for_no_symbols -o "$out" "$@" 2>&1 \
        | grep -v "same member name" || true
}
merge "$DIST/libkrkr2_plugins.a" $PLUGINS
merge "$DIST/libkrkr2_ios.a" $LIBS $DEPS
cp platforms/ios/krkr2_ios.h "$DIST/include/"
cp -R assets "$DIST/resources"
ls -lh "$DIST"/*.a
