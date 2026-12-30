#!/bin/sh
# SPDX-License-Identifier: LicenseRef-MITNC-1.1
# Assemble a local package. This command does not install or run postinstall.
set -eu
cd "$(dirname "$0")/.."
out="$1"
pkgbuild --analyze --root "$out/root" "$out/components.plist"
for i in 0 1; do
  plutil -replace "$i.BundleIsRelocatable" -bool NO "$out/components.plist"
  plutil -replace "$i.BundleOverwriteAction" -string upgrade "$out/components.plist"
done
pkgbuild --root "$out/root" --component-plist "$out/components.plist" --ownership recommended --install-location / --identifier local.displayvolumelab.pkg --version 0.5.2 --scripts Packaging/Installer "$out/DisplayVolumeLab-0.5.2.pkg"
pkgutil --payload-files "$out/DisplayVolumeLab-0.5.2.pkg" | grep -v '/\._'
