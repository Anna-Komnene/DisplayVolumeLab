#!/bin/sh
# SPDX-License-Identifier: LicenseRef-MITNC-1.1
# Submit a signed product, or resume a previous submission without uploading again.
set +x
set -eu
PATH=/usr/bin:/bin:/usr/sbin:/sbin
export PATH
[ "$#" -ge 2 ] && [ "$#" -le 3 ] || {
    echo 'Usage: Scripts/notarize.sh /absolute/product.pkg KEYCHAIN_PROFILE [submission-id]' >&2
    exit 2
}
case "$1" in /*.pkg) ;; *) echo 'Expected an absolute package path.' >&2; exit 2 ;; esac
pkg=$1
profile=${2:?Missing keychain profile}
cd "$(dirname "$0")/.."
python3 Scripts/verify-package.py "$pkg"
if xcrun stapler validate "$pkg" >/dev/null 2>&1; then
    echo "A ticket is already attached. Checking the existing product."
else
    response=$(mktemp -d /private/tmp/DVLNotary.XXXXXXXX)
    trap 'rm -rf "$response"' EXIT
    if [ -z "${3:-}" ]; then
        xcrun notarytool submit "$pkg" --keychain-profile "$profile" --no-wait \
            --no-progress --output-format json >"$response/submission.json"
        submission=$(plutil -extract id raw "$response/submission.json")
    else
        submission=$3
    fi
    printf 'Submission %s\n' "$submission"
    xcrun notarytool wait "$submission" --keychain-profile "$profile" --timeout 30m --no-progress \
        --output-format json >"$response/status.json"
    status=$(plutil -extract status raw "$response/status.json")
    [ "$status" = Accepted ] || { printf 'Apple returned %s\n' "$status" >&2; exit 1; }
    xcrun notarytool log "$submission" --keychain-profile "$profile" "$response/result.json"
    expected=$(plutil -extract sha256 raw "$response/result.json" | tr 'A-F' 'a-f')
    actual=$(shasum -a 256 "$pkg" | cut -d' ' -f1)
    [ "$expected" = "$actual" ] || { echo 'Notarization log and package differ.' >&2; exit 1; }
    xcrun stapler staple "$pkg"
fi
xcrun stapler validate "$pkg"
python3 Scripts/verify-package.py "$pkg"
spctl --assess --type install "$pkg"
(cd "$(dirname "$pkg")" && shasum -a 256 "$(basename "$pkg")" >"$(basename "$pkg").sha256")
echo "PASS Apple notarization, Gatekeeper and package checks"
