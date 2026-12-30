#!/bin/sh
# SPDX-License-Identifier: LicenseRef-MITNC-1.1
# Supply an available local signing identity explicitly. Never export key material.
set -eu
cd "$(dirname "$0")/.."
out="$1"
identity="${2:?Pass a local code signing identity}"
root="$out/root"
app="$root/Applications/Display Volume Lab.app"
base="$root/Library/Application Support/DisplayVolumeLab"
drv="$root/Library/Audio/Plug-Ins/HAL/DisplayVolumeLab.driver"
if [ -d "$drv" ]; then mv "$drv" "$out/standalone-test.driver"; fi
for item in "$base/RelayService" "$base/measure05" "$base/DisplayWatch" "$base/bench05" "$app/Contents/MacOS/displayctl" "$app" "$out/probe"; do
    # Finder may attach a custom icon flag to a newly generated .app in synced folders.
    if [ "$item" = "$app" ] && xattr "$app" | grep -qx 'com.apple.FinderInfo'; then
        xattr -d com.apple.FinderInfo "$app"
    fi
    if [ "$item" = "$base/RelayService" ]; then
        codesign --force --sign "$identity" --identifier local.displayvolumelab.Relay --options runtime --timestamp=none "$item"
    else
        codesign --force --sign "$identity" --timestamp=none "$item"
    fi
    codesign --verify --strict "$item"
done
codesign --verify --deep --strict "$app"
team=$(codesign -dv --verbose=2 "$app" 2>&1 | sed -n 's/^TeamIdentifier=//p')
[ -n "$team" ] && [ "$team" != "not set" ] || exit 2
./Scripts/stage-driver.sh "$out" "$team"
