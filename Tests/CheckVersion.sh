#!/bin/sh
# SPDX-License-Identifier: LicenseRef-MITNC-1.1
# Keep the application, HAL bundle and strict routing checks in step. The
# shared memory layout number and accepted older diagnostics are independent.
set -eu
cd "$(dirname "$0")/.."
fail() { echo "Version mismatch in $1" >&2; exit 1; }
app=Sources/Settings/Info.plist
driver=Sources/Driver/Info.plist
version=$(plutil -extract CFBundleShortVersionString raw "$app")
build=$(plutil -extract CFBundleVersion raw "$app")
printf '%s\n' "$version" | grep -Eq '^[0-9]+\.[0-9]+\.[0-9]+$' || fail "$app"
printf '%s\n' "$build" | grep -Eq '^[0-9]+$' || fail "$app"
[ "$version" = "$(plutil -extract CFBundleShortVersionString raw "$driver")" ] || fail "$driver"
[ "$build" = "$(plutil -extract CFBundleVersion raw "$driver")" ] || fail "$driver"
for src in Sources/Driver/DriverBridge.h Sources/Shared/Channel.h Sources/CLI/DisplayWatch.cpp; do
    grep -Fq "version=$version," "$src" || fail "$src"
done
grep -Fq "driverVersion: Substring = \"$version\"" Sources/Settings/OutputRoute.swift || fail Sources/Settings/OutputRoute.swift
grep -Fq "diagnosticVersion(\"$version\")" Tests/PreferenceTests.cpp || fail Tests/PreferenceTests.cpp
echo "PASS Display Volume $version ($build) bundle and routing versions."
