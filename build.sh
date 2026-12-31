#!/bin/sh
# SPDX-License-Identifier: Apache-2.0 AND LicenseRef-MITNC-1.1
# Upstream portions remain Apache-2.0. Local build changes are MITNC-1.1. See NOTICE.
# Offline build only. No installation or audio I/O.
set -eu
cd "$(dirname "$0")"
out=$(mktemp -d "${DVL_BUILD_PARENT:-$PWD}/build.XXXXXX")
echo "$out"
sh Tests/SetupCheck.sh
sh Tests/CheckVersion.sh
sh Tests/InstallCheck.sh
root="$out/root"
app="$root/Applications/Display Volume.app/Contents"
drv="$root/Library/Audio/Plug-Ins/HAL/DisplayVolumeLab.driver/Contents"
base="$root/Library/Application Support/DisplayVolumeLab"
mkdir -p "$base" "$app/MacOS" "$app/Resources" "$drv/MacOS" "$drv/Resources" "$root/Library/LaunchDaemons"
compile(){
    xcrun clang++ -std=c++20 -O2 -arch arm64 -mmacosx-version-min=15.0 -Wall -Wextra -Werror \
        -ISources/Shared -ISources/Driver -ISources/Relay -I. \
        -framework CoreAudio -framework CoreFoundation "$@"
}
for test in Tests/*Tests.cpp Tests/Legacy/RelayTests.cpp Tests/Legacy/SmallBlocks.cpp Tests/Legacy/Simulation.cpp; do
    name=$(basename "$test" .cpp)
    compile "$test" -o "$out/$name"
    "$out/$name"
done
compile -framework IOKit -bundle -fvisibility=hidden Sources/Driver/PureDriver.cpp -o "$drv/MacOS/DisplayVolumeLab"
if nm -u "$drv/MacOS/DisplayVolumeLab" | grep -E ' _Audio(Object|Device|Hardware)'; then
    echo 'Client HAL functions found in pure driver.' >&2
    exit 1
fi
cp Sources/Driver/Info.plist "$drv/"
cp LICENSE NOTICE licenses/Apache-2.0.txt licenses/UPSTREAM.txt "$drv/Resources/"
compile Sources/Relay/RelayService.cpp -o "$base/RelayService"
compile Tools/ProbeBundle.cpp -o "$out/probe"
compile Tools/Diagnostics/Measure.cpp -o "$base/measure05"
compile Tools/Diagnostics/Bench.cpp -o "$base/bench05"
mkdir -p "$root/Library/LaunchAgents"
cp Packaging/local.displayvolumelab.Route.plist "$root/Library/LaunchAgents/"
plutil -lint "$root/Library/LaunchAgents/local.displayvolumelab.Route.plist"
cp Packaging/local.displayvolumelab.Install.plist "$root/Library/LaunchAgents/"
plutil -lint "$root/Library/LaunchAgents/local.displayvolumelab.Install.plist"
cp Packaging/local.displayvolumelab.Relay.plist "$root/Library/LaunchDaemons/"
cp Sources/Settings/Info.plist "$app/Info.plist"
for locale in en zh-Hans; do
    strings="$locale.lproj/InfoPlist.strings"
    plutil -lint "Sources/Settings/$strings"
    mkdir -p "$app/Resources/$locale.lproj"
    cp "Sources/Settings/$strings" "$app/Resources/$strings"
done
cp LICENSE NOTICE licenses/Apache-2.0.txt licenses/UPSTREAM.txt "$app/Resources/"
swiftBuild() {
    xcrun swiftc -O -target arm64-apple-macosx15.0 -module-cache-path "$out/swift-cache" "$@"
}
swiftBuild Sources/Settings/SetupPlan.swift Tests/SetupTests.swift -o "$out/SetupTests"
"$out/SetupTests"
swiftBuild Sources/Settings/OutputRoute.swift Tests/OutputRouteTests.swift -o "$out/OutputRouteTests"
"$out/OutputRouteTests"
swiftBuild Sources/Settings/OutputRoute.swift Sources/Settings/RemovalRoute.swift Tests/RemovalRouteTests.swift -o "$out/RemovalRouteTests"
"$out/RemovalRouteTests"
swiftBuild Sources/Settings/VolumeObserver.swift Tests/VolumeObserverTests.swift -o "$out/VolumeObserverTests"
"$out/VolumeObserverTests"
swiftBuild -D SETUP_PREVIEW -parse-as-library Sources/Settings/*.swift Tests/FlowTests.swift -o "$out/FlowTests"
"$out/FlowTests"
sh Scripts/build-icon.sh "$out" "$app"
compile -fobjc-arc -framework Foundation Sources/CLI/DisplayCtl.mm -o "$app/MacOS/displayctl"
swiftBuild -parse-as-library Sources/Settings/OutputRoute.swift Sources/Settings/RemovalRoute.swift Sources/Settings/Removal.swift Sources/Settings/Maintenance.swift Tests/MaintenanceTests.swift -o "$out/MaintenanceTests"
"$out/MaintenanceTests"
xcrun clang++ -std=c++20 -O2 -arch arm64 -mmacosx-version-min=15.0 -Wall -Wextra -Werror \
    -ISources/Shared -c Sources/CLI/DisplayWatch.cpp -o "$out/DisplayWatch.o"
swiftBuild -parse-as-library -D DVL_WATCH -import-objc-header Sources/CLI/InstallBridge.h \
    Sources/Settings/OutputRoute.swift Sources/Settings/RemovalRoute.swift Sources/Settings/Removal.swift \
    "$out/DisplayWatch.o" -lc++ -framework CoreAudio -framework AppKit -o "$base/DisplayWatch"
xcrun clang++ -std=c++20 -O2 -arch arm64 -mmacosx-version-min=15.0 -Wall -Wextra -Werror -ISources/Shared \
    -c Sources/Settings/VolumeCheck.cpp -o "$out/VolumeCheck.o"
swiftBuild -D DVL_VOLUME_CHECK -import-objc-header Sources/Settings/VolumeCheck.h "$out/VolumeCheck.o" -lc++ \
    -framework AppKit -framework SwiftUI Sources/Settings/*.swift -o "$app/MacOS/DisplayVolumeSettings"
plutil -lint "$app/Info.plist" "$drv/Info.plist" "$root/Library/LaunchDaemons/local.displayvolumelab.Relay.plist"
echo "Output $out"
