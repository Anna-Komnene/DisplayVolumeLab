#!/bin/sh
# SPDX-License-Identifier: LicenseRef-MITNC-1.1
# Compile the layered artwork and its macOS 15 fallback with the selected Xcode.
set -eu
out=$1
app=$2
resources="$app/Resources"
sdk=$(xcrun --sdk macosx --show-sdk-version)
if [ "${sdk%%.*}" -ge 26 ]; then
    xcrun actool --compile "$resources" --platform macosx --target-device mac \
        --minimum-deployment-target 15.0 --app-icon AppIcon \
        --output-partial-info-plist "$out/AppIcon.plist" --output-format human-readable-text \
        --notices --warnings --errors Sources/Settings/AppIcon.icon
    test -s "$resources/Assets.car"
else
    # Xcode 16 predates Icon Composer. Use the same approved default artwork.
    plutil -remove CFBundleIconName "$app/Info.plist"
    icons="$out/AppIcon.iconset"
    mkdir "$icons"
    for points in 16 32 128 256 512; do
        for scale in 1 2; do
            suffix=''
            if [ "$scale" = 2 ]; then suffix='@2x'; fi
            sips -Z "$((points * scale))" Sources/Settings/AppIcon.png \
                --out "$icons/icon_${points}x${points}$suffix.png" >/dev/null
        done
    done
    iconutil -c icns "$icons" -o "$resources/AppIcon.icns"
fi
test -s "$resources/AppIcon.icns"
