#!/bin/sh
# SPDX-License-Identifier: Apache-2.0
# Local build derived from Mac Display Volume. No installation or audio I/O.
set -eu
cd "$(dirname "$0")"
out=$(mktemp -d "${DVL_BUILD_PARENT:-$PWD}/build.XXXXXX")
echo "$out"
root="$out/root"
app="$root/Applications/Display Volume Lab.app/Contents"
drv="$root/Library/Audio/Plug-Ins/HAL/DisplayVolumeLab.driver/Contents"
base="$root/Library/Application Support/DisplayVolumeLab"
mkdir -p "$base" "$app/MacOS" "$app/Resources" "$drv/MacOS" "$drv/Resources" "$root/Library/LaunchDaemons"
compile(){
    xcrun clang++ -std=c++20 -O2 -arch arm64 -mmacosx-version-min=15.0 -Wall -Wextra -Werror -framework CoreAudio -framework CoreFoundation "$@"
}
for name in TargetTests DriverTests ChannelTests StreamTests RecoveryTests RelayTests SmallBlocks Simulation; do
    compile "$name.cpp" -o "$out/$name"
    "$out/$name"
done
compile -framework IOKit -bundle -fvisibility=hidden PureDriver.cpp -o "$drv/MacOS/DisplayVolumeLab"
if nm -u "$drv/MacOS/DisplayVolumeLab" | grep -E ' _Audio(Object|Device|Hardware)'; then
    echo 'Client HAL functions found in pure driver.' >&2
    exit 1
fi
cp Info.plist "$drv/"
cp LICENSE NOTICE "$drv/Resources/"
compile RelayService.cpp -o "$base/RelayService"
compile ProbeBundle.cpp -o "$out/probe"
compile CheckTarget.cpp -o "$out/check-output"
compile Measure04.cpp -o "$base/measure05"
compile Select04.cpp -o "$base/select05"
compile DisplayWatch.cpp -o "$base/DisplayWatch"
compile Bench05.cpp -o "$base/bench05"
mkdir -p "$root/Library/LaunchAgents"
cp local.displayvolumelab.Route.plist "$root/Library/LaunchAgents/"
plutil -lint "$root/Library/LaunchAgents/local.displayvolumelab.Route.plist"
cp local.displayvolumelab.Relay.plist "$root/Library/LaunchDaemons/"
cp SettingsInfo.plist "$app/Info.plist"
cp LICENSE NOTICE "$app/Resources/"
compile -fobjc-arc -framework Foundation DisplayCtl.mm -o "$app/MacOS/displayctl"
xcrun swiftc -O -target arm64-apple-macosx15.0 -module-cache-path "$out/swift-cache" -framework AppKit Settings.swift -o "$app/MacOS/DisplayVolumeSettings"
plutil -lint "$app/Info.plist" "$drv/Info.plist" "$root/Library/LaunchDaemons/local.displayvolumelab.Relay.plist"
echo "Output $out"
