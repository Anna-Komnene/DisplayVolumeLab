#!/bin/sh
# SPDX-License-Identifier: LicenseRef-MITNC-1.1
# Assemble a local package. This command does not install or run postinstall.
set -eu
cd "$(dirname "$0")/.."
out="$(cd "$1" && pwd)"
info="$out/root/Applications/Display Volume.app/Contents/Info.plist"
version=$(plutil -extract CFBundleShortVersionString raw "$info")
printf '%s\n' "$version" | grep -Eq '^[0-9]+\.[0-9]+\.[0-9]+$' || exit 1
channel=$(plutil -extract DVLReleaseChannel raw "$info" 2>/dev/null || :)
if ! printf '%s\n' "$channel" | grep -Eq '^RC [0-9]+$'; then channel=''; fi
pkg="$out/DisplayVolume-$version.pkg"
stage=$(mktemp -d "$out/Installer.XXXXXXXX")
trap 'rm -rf "$stage"' EXIT
trap 'exit 1' HUP INT TERM
component="$stage/DisplayVolumeLab-core.pkg"
pkgbuild --analyze --root "$out/root" "$out/components.plist"
for i in 0 1; do
  plutil -replace "$i.BundleIsRelocatable" -bool NO "$out/components.plist"
  plutil -replace "$i.BundleOverwriteAction" -string upgrade "$out/components.plist"
done
pkgbuild --root "$out/root" --component-plist "$out/components.plist" --ownership recommended \
    --install-location / --identifier local.displayvolumelab.pkg --version "$version" \
    --scripts Packaging/Installer "$component"
# Exercise the same installer UI and compatibility checks as the public build.
# Identify the local package even when opened directly from Finder.
sed "s/@VERSION@/$version/g" Packaging/Distribution/Distribution.xml.in > "$stage/Distribution.xml"
for lang in en zh-Hans; do
    src="Packaging/Distribution/Resources/$lang.lproj"
    dst="$stage/Resources/$lang.lproj"
    mkdir -p "$dst"
    if [ "$lang" = zh-Hans ]; then
        note='本机开发版，未经 Apple 公证。'
    else
        note='Local development build. Not notarized by Apple.'
    fi
    sed -e "s|</h1>| $version${channel:+ $channel}</h1>|" -e "s|</body>|  <p>$note</p></body>|" \
        "$src/Welcome.html" > "$dst/Welcome.html"
    cp "$src/Conclusion.html" "$dst/"
done
productbuild --distribution "$stage/Distribution.xml" --package-path "$stage" \
    --resources "$stage/Resources" "$pkg"
pkgutil --payload-files "$component" | grep -v '/\._'
