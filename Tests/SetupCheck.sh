#!/bin/sh
# SPDX-License-Identifier: LicenseRef-MITNC-1.1
# The isolated copy has no build scripts, keychain tools, signing or installer commands.
set -eu
dir=$(mktemp -d /private/tmp/DisplayVolumeLab-check.XXXXXXXX)
trap 'rm -rf "$dir"' EXIT
trap 'exit 1' HUP INT TERM
cp "$(dirname "$0")/../Setup.command" "$dir/"
for tool in dirname cut awk; do ln -s "/usr/bin/$tool" "$dir/$tool"; done
cat > "$dir/mock" <<'MOCK'
#!/bin/sh
case "${0##*/} $*" in
    "id -u") echo 501 ;;
    "uname -s") echo Darwin ;;
    "uname -m") echo arm64 ;;
    "sw_vers -productVersion") echo 15.0 ;;
    "xcodebuild -version"|"xcrun --sdk macosx --show-sdk-path") exit 0 ;;
    "security find-identity -v -p codesigning") printf '%s\n' "$MOCK_IDENTITIES" ;;
    *) exit 2 ;;
esac
MOCK
chmod 700 "$dir/mock"
for tool in id uname sw_vers xcodebuild xcrun security; do ln -s mock "$dir/$tool"; done

check() {
    result=0
    log=$(/usr/bin/env -i PATH="$dir" MOCK_IDENTITIES="$2" DVL_IDENTITY="$3" \
        /bin/sh "$dir/Setup.command" --check </dev/null 2>&1) || result=$?
    [ "$result" -eq "$1" ] || { echo "Setup check expected $1, got $result" >&2; exit 1; }
    case "$log" in *Example*|*AAAA*|*BBBB*|*CCCC*) echo 'Printed a mock identity.' >&2; exit 1 ;; esac
}
other='  1) CCCCCCCCCCCCCCCCCCCCCCCCCCCCCCCCCCCCCCCC "Developer ID Application: Example Three (XXXXXXXXXX)"'
single="$other
  2) AAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAA \"Apple Development: Example One (ZZZZZZZZZZ)\""
both="$single
  3) BBBBBBBBBBBBBBBBBBBBBBBBBBBBBBBBBBBBBBBB \"Apple Development: Example Two (ZZZZZZZZZZ)\""
check 0 "$single" ''
check 0 "$single" 'Apple Development'
check 1 "$both" ''
check 1 "$both" 'Apple Development'
check 1 "$both" 'DVL-NONEXISTENT-FIXTURE'
check 1 "$both" 'Apple Development: Example'
check 1 "$both" 'Developer ID Application: Example Three (XXXXXXXXXX)'
check 1 "$both" 'CCCCCCCCCCCCCCCCCCCCCCCCCCCCCCCCCCCCCCCC'
check 0 "$both" 'Apple Development: Example Two (ZZZZZZZZZZ)'
check 0 "$both" 'aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa'
check 0 "$both" 'BBBBBBBBBBBBBBBBBBBBBBBBBBBBBBBBBBBBBBBB'
check 1 '' ''
check 1 '' 'BBBBBBBBBBBBBBBBBBBBBBBBBBBBBBBBBBBBBBBB'
check 1 "$other" ''
echo 'PASS setup preflight with 14 simulated signing identity checks.'
