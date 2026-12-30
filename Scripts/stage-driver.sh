#!/bin/sh
# SPDX-License-Identifier: LicenseRef-MITNC-1.1
# Xcode stages the signed driver directly in a local distribution root.
# Keep signing and validation inside Xcode. Never edit the system's installed copy.
set -eu
cd "$(dirname "$0")/.."
dest="$(cd "$1" && pwd)"
test -d "$dest/root/Library/Audio/Plug-Ins/HAL"
test -n "$2"
xcodebuild -project DisplayVolumeLab.xcodeproj -scheme DisplayVolumeLab -configuration Release \
   -destination 'platform=macOS,arch=arm64' -derivedDataPath "$dest/Derived" \
   DEVELOPMENT_TEAM="$2" DSTROOT="$dest/root" INSTALL_PATH=/Library/Audio/Plug-Ins/HAL \
   SKIP_INSTALL=NO INSTALL_OWNER="$(id -un)" INSTALL_GROUP="$(id -gn)" install -quiet
drv="$dest/root/Library/Audio/Plug-Ins/HAL/DisplayVolumeLab.driver"
codesign --verify --strict "$drv"
"$dest/probe" "$drv"
