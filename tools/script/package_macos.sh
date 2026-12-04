#!/usr/bin/env bash
set -euo pipefail

ROOT_DIR="$PWD"
BUILD_DIR="$PWD/build"

function package_macos() {
    local APP_BUNDLE="$BUILD_DIR/$1/shipping/macos/$1.app"

    mkdir -p $BUILD_DIR/$1/shipping/macos

    # NOTE: Replace the whole bundle so that files removed from the build do not remain.
    rm -rf "$APP_BUNDLE"
    ditto $BUILD_DIR/macos/examples/$1/Release/$1.app "$APP_BUNDLE"

    # NOTE: Without --archive-file, the runtime opens content.idx in Contents/Resources.
    cp $BUILD_DIR/$1/shipping/macos/content.idx "$APP_BUNDLE/Contents/Resources/content.idx"
    cp $BUILD_DIR/$1/shipping/macos/content.pak "$APP_BUNDLE/Contents/Resources/content.pak"

    find $BUILD_DIR/$1/shipping -name ".DS_Store" -type f -delete

    # NOTE: Adding files breaks the signature made by Xcode, so sign the bundle again.
    # Signing without entitlements drops get-task-allow, which Xcode adds to
    # Release builds too. The ad-hoc signature lets the app run on Apple silicon,
    # but Gatekeeper blocks it after a download. Distribution needs a Developer ID
    # signature and notarization.
    codesign --force --sign - "$APP_BUNDLE"
    codesign --verify --deep --strict "$APP_BUNDLE"

    local ARCHS
    ARCHS="$(lipo -archs "$APP_BUNDLE/Contents/MacOS/$1")"
    echo "$1.app: $ARCHS"
    if [[ " $ARCHS " != *" arm64 "* || " $ARCHS " != *" x86_64 "* ]]; then
        echo "warning: $1.app does not run natively on both Apple silicon and Intel Macs." \
            "Configure build/macos with -DCMAKE_OSX_ARCHITECTURES=\"arm64;x86_64\" to build a universal binary." >&2
    fi
}

package_macos "quickstart"
package_macos "pong"
package_macos "feature_showcase"
