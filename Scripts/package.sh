#!/bin/sh
# SPDX-License-Identifier: LicenseRef-MITNC-1.1
# Assemble a local package. This command does not install or run postinstall.
set -eu
cd "$(dirname "$0")/.."
out="$1"
version=$(plutil -extract CFBundleShortVersionString raw "$out/root/Applications/Display Volume.app/Contents/Info.plist")
pkg="$out/DisplayVolume-$version.pkg"
pkgbuild --analyze --root "$out/root" "$out/components.plist"
for i in 0 1; do
  plutil -replace "$i.BundleIsRelocatable" -bool NO "$out/components.plist"
  plutil -replace "$i.BundleOverwriteAction" -string upgrade "$out/components.plist"
done
pkgbuild --root "$out/root" --component-plist "$out/components.plist" --ownership recommended --install-location / --identifier local.displayvolumelab.pkg --version "$version" --scripts Packaging/Installer "$pkg"
pkgutil --payload-files "$pkg" | grep -v '/\._'
