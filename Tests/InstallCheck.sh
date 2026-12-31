#!/bin/sh
# SPDX-License-Identifier: LicenseRef-MITNC-1.1
# Mock Installer's tools, filesystem, launchd domains and users. No package is
# installed, and no real service, process list or audio device is touched.
set -eu
cd "$(dirname "$0")/.."
dir=$(mktemp -d /private/tmp/DisplayVolume-install.XXXXXXXX)
trap 'rm -rf "$dir"' EXIT
trap 'exit 1' HUP INT TERM
base="$dir/Library/Application Support/DisplayVolumeLab"
mkdir -p "$dir/Library/LaunchAgents" "$dir/Library/LaunchDaemons" "$base/State"
cp Packaging/local.displayvolumelab.Install.plist Packaging/local.displayvolumelab.Route.plist "$dir/Library/LaunchAgents/"
cp Packaging/local.displayvolumelab.Relay.plist "$dir/Library/LaunchDaemons/"
echo 'existing profile' > "$base/State/profile"
cat > "$dir/mock" <<'MOCK'
mock_id() { echo 0; }
mock_pgrep() {
    if [ "$mode" = running ]; then
        echo './Applications/Display Volume.app/Contents/MacOS/DisplayVolumeSettings' | /usr/bin/grep -E "$2"
    elif [ "$mode" = legacy ]; then
        echo './Applications/Display Volume Lab.app/Contents/MacOS/DisplayVolumeSettings' | /usr/bin/grep -E "$2"
    elif [ "$mode" = unknown ]; then return 2
    else return 1; fi
}
mock_stat() {
    if [ "$3" = ./console ]; then
        if [ "$mode" = login ]; then echo 0; else echo 501; fi
    elif [ "$2" = '%u:%Lp' ]; then echo 0:700
    else echo 0; fi
}
mock_mkdir() { /bin/mkdir "$@"; }
mock_rmdir() { /bin/rmdir "$@"; }
mock_rm() { [ "$2" = ./lock/install ] && /bin/rm -f ./lock/install; }
mock_chmod() { :; }
mock_chown() { :; }
mock_install() { [ -d "./Library/Application Support/DisplayVolumeLab/State" ]; }
mock_plutil() { /usr/bin/plutil "$@"; }
mock_codesign() { [ "$mode" != unsigned ]; }
mock_sleep() {
    # A failed sleep after bootout exercises recovery on interrupted registration.
    if [ "$mode" = interrupt ] && [ "$1" = 0.3 ]; then exit 76; fi
    return 0
}
mock_launchctl() {
    label=${2##*.}
    case "$1" in
        print) [ "$2" = gui/501 ] || [ -f "$label.job" ] ;;
        bootout) /bin/mv "$label.job" "$label.stopped" ;;
        bootstrap)
            [ -f "$3" ] || return 10
            label=${3##*/}; label=${label%.plist}; label=${label##*.}
            case "$2:$label" in system:Relay|gui/501:Install|gui/501:Route) ;; *) return 9 ;; esac
            if [ "$mode" = blocked ] && [ "$label" = Install ]; then return 1; fi
            if [ "$mode" = retry ] && [ ! -f "$label.retried" ]; then
                : > "$label.retried"
                return 1
            fi
            : > "$label.job" ;;
        *) return 7 ;;
    esac
}
MOCK
for script in preinstall postinstall; do
    source="Packaging/Installer/$script"
    test -x "$source"
    sh -n "$source"
    sed -e 's|/private/var/run/local.displayvolumelab.maintenance|./lock|g' \
        -e 's|/Applications/|./Applications/|g' -e 's|/Library/|./Library/|g' \
        -e 's|/dev/console|./console|g' -e 's|/usr/sbin/|mock_|g' \
        -e 's|/usr/bin/|mock_|g' -e 's|/bin/|mock_|g' "$source" > "$dir/body"
    if grep -E '/(private|usr|bin|sbin|var)/' "$dir/body"; then exit 1; fi
    cat "$dir/mock" "$dir/body" > "$dir/$script"
done
cd "$dir"
check() {
    rc=0
    /usr/bin/env -i PATH=/nonexistent mode="$2" /bin/sh "$1" package / "${4:-/}" > log 2>&1 || rc=$?
    if [ "$rc" -ne "$3" ]; then
        cat log >&2
        echo "FAIL $1 $2 expected $3, got $rc" >&2
        exit 1
    fi
    [ "$(cat "$base/State/profile")" = 'existing profile' ]
}
for mode in running legacy unknown; do check preinstall "$mode" 1; done
check preinstall otherVolume 1 /Volumes/Test
[ ! -e lock ]
mkdir lock
touch lock/uninstall
check preinstall locked 1
check postinstall locked 1
[ -f lock/uninstall ]
rm lock/uninstall
rmdir lock
ln -s "$base/State" "$base/DisplayWatch"
check preinstall symlink 1
unlink "$base/DisplayWatch"
check preinstall install 0
check preinstall retryExtraction 0
check postinstall unsigned 1
[ ! -e lock ] && [ ! -e Relay.job ] || exit 1
check preinstall install 0
check postinstall login 0
[ -f Relay.job ] && [ ! -e Install.job ] && [ ! -e Route.job ] || exit 1
check preinstall update 0
check postinstall blocked 1
[ -f Relay.job ] && [ ! -e Relay.stopped ] && [ ! -e lock ] || exit 1
check preinstall update 0
check postinstall retry 0
for name in Install Relay Route; do
    [ -f "$name.job" ] && [ -f "$name.retried" ] || exit 1
done
check preinstall update 0
check postinstall interrupt 76
[ -f Install.stopped ] && [ -f Install.job ] && [ ! -e lock ] || exit 1
check preinstall update 0
check postinstall update 0
[ -f Relay.job ] && [ -f Route.job ] && [ -f Install.job ] && [ ! -e lock ] || exit 1
echo 'PASS installer preflight, exclusion, preserved settings, launchd retries, interrupted update and repair.'
