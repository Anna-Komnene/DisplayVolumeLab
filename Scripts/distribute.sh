#!/bin/sh
# SPDX-License-Identifier: LicenseRef-MITNC-1.1
# Use a trusted, freshly built ./build.sh output. No installation or notarization.
set +x
set -eu
PATH=/usr/bin:/bin:/usr/sbin:/sbin
export PATH
cd "$(dirname "$0")/.."

fail() { printf '%s\n' "$*" >&2; exit 1; }
usage() { fail "Usage: $0 /absolute/build.directory {--rehearsal | --sign TEAM_ID}"; }
case "${1:-}" in /*) ;; *) usage ;; esac
build=$(cd "$1" && pwd -P)
[ -d "$build/root" ] && [ -x "$build/probe" ] || fail "Expected a complete ./build.sh output."
version=$(plutil -extract CFBundleShortVersionString raw Sources/Settings/Info.plist)
printf '%s\n' "$version" | grep -Eq '^[0-9]+\.[0-9]+\.[0-9]+$' || fail "Invalid release version."

mode=${2:-}
case "$mode" in
    --rehearsal)
        [ "$#" -eq 2 ] || usage
        application=-
        timestamp=--timestamp=none
        name="DisplayVolumeLab-$version-arm64-REHEARSAL.pkg"
        ;;
    --sign)
        [ "$#" -eq 3 ] || usage
        # Select valid identities only. Never print keychain results or certificate names.
        pair=$(security find-identity -v 2>/dev/null | python3 -c '
import re, sys
team = sys.argv[1]
if not re.fullmatch(r"[A-Z0-9]{10}", team):
    sys.exit("Expected a 10-character Team ID.")
matches = {"Application": [], "Installer": []}
for line in sys.stdin:
    match = re.fullmatch(
        r"""\s*\d+\)\s+([0-9A-Fa-f]{40})\s+"(Developer ID (Application|Installer): (.+) \((\w{10})\))"\s*""",
        line)
    if match and match[5] == team:
        matches[match[3]].append(match)
if any(len(group) != 1 for group in matches.values()):
    sys.exit("Expected exactly one valid Developer ID Application and Installer identity for this team.")
app, installer = matches["Application"][0], matches["Installer"][0]
if app[4] != installer[4]:
    sys.exit("Developer ID certificate names do not match.")
print(app[1])
print(installer[2])
' "$3") || exit 1
        application=$(printf '%s\n' "$pair" | head -n 1)
        installer=$(printf '%s\n' "$pair" | tail -n 1)
        timestamp=--timestamp
        name="DisplayVolumeLab-$version-arm64.pkg"
        ;;
    *) usage ;;
esac

# Stage outside synced folders. File providers can attach FinderInfo while signing,
# and intermediate packages may still contain the local account name.
stage=$(mktemp -d /private/tmp/DisplayVolumeLab.XXXXXX)
trap 'rm -rf "$stage"' EXIT
trap 'exit 1' HUP INT TERM
root="$stage/root"
cp -RX "$build/root" "$root"
[ -z "$(find "$root" -type l -print -quit)" ] || fail "Unexpected symlink in build."
app="$root/Applications/Display Volume Lab.app"
driver="$root/Library/Audio/Plug-Ins/HAL/DisplayVolumeLab.driver"
base="$root/Library/Application Support/DisplayVolumeLab"
sign_code() {
    item=$1
    shift
    codesign --force --sign "$application" --options runtime "$timestamp" "$@" "$item" \
        >/dev/null 2>&1 || fail "Code signing failed for $(basename "$item"). Check identity access and timestamp availability."
    codesign --verify --strict "$item" >/dev/null 2>&1 || fail "Signature check failed for $(basename "$item")."
}
sign_code "$app/Contents/MacOS/displayctl"
sign_code "$app"
sign_code "$base/RelayService" --identifier local.displayvolumelab.Relay
sign_code "$base/DisplayWatch"
sign_code "$base/measure05"
sign_code "$base/bench05"
sign_code "$driver"
"$build/probe" "$driver"

components="$stage/components.plist"
pkgbuild --quiet --analyze --root "$root" "$components"
for index in 0 1; do
    plutil -replace "$index.BundleIsRelocatable" -bool NO "$components"
    plutil -replace "$index.BundleOverwriteAction" -string upgrade "$components"
done
pkgbuild --quiet --root "$root" --component-plist "$components" --ownership recommended \
    --install-location / --identifier local.displayvolumelab.pkg --version "$version" \
    --scripts Packaging/Installer "$stage/DisplayVolumeLab-core.pkg"
sed "s/@VERSION@/$version/g" Packaging/Distribution/Distribution.xml.in > "$stage/Distribution.xml"
productbuild --quiet --distribution "$stage/Distribution.xml" --package-path "$stage" \
    --resources Packaging/Distribution/Resources "$stage/product.pkg"

# Remove local owner and group metadata before applying the outer signature.
mkdir "$stage/archive"
(
    cd "$stage/archive"
    xar -xf ../product.pkg
    # Payload and Scripts are already compressed cpio streams. Keep them directly readable.
    xar -cf ../clean.pkg --distribution --toc-cksum=sha256 --file-cksum=sha256 \
        --compression=none Distribution Resources DisplayVolumeLab-core.pkg
)
if [ "$mode" = --sign ]; then
    productsign --sign "$installer" --timestamp "$stage/clean.pkg" "$stage/$name" \
        >/dev/null 2>&1 || fail "Installer signing failed. Check identity access and timestamp availability."
    python3 Scripts/verify-package.py "$stage/$name"
    # A previous product may already have a stapled ticket. Never replace it.
    mv -n "$stage/$name" "$build/$name"
    [ ! -e "$stage/$name" ] || fail "Product exists. Use a fresh build directory."
else
    python3 Scripts/verify-package.py "$stage/clean.pkg" --rehearsal
    mv "$stage/clean.pkg" "$build/$name"
fi
printf '%s\n' "$build/$name"
