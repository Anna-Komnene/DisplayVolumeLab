#!/bin/sh
# SPDX-License-Identifier: LicenseRef-MITNC-1.1
# Build locally as the user. Only macOS Installer requests elevation.
set -eu
cd "$(dirname "$0")"
die() { printf '%s\n' "$*" >&2; exit 1; }
case "${1:-}" in
  ""|--check|--package-only) ;;
  *) die 'Usage: ./Setup.command [--check | --package-only]' ;;
esac
[ "$(id -u)" -ne 0 ] || die '请使用普通账户运行。安装时 macOS 会请求管理员授权。'
[ "$(uname -s)" = Darwin ] && [ "$(uname -m)" = arm64 ] ||
    die '需要 Apple 芯片的 Mac。请使用原生终端，关闭 Rosetta 后重试。'
[ "$(sw_vers -productVersion | cut -d. -f1)" -ge 15 ] || die '需要 macOS 15 或更新版本。'
printf '%s\n' 'Display Volume' '1/4  检查 Xcode 和本机开发签名'
xcodebuild -version >/dev/null 2>&1 &&
    xcrun --sdk macosx --show-sdk-path >/dev/null 2>&1 ||
    die '请安装并打开完整版 Xcode，完成初始设置后再试。'
# Resolve a full certificate name or fingerprint once. Never print identities.
identity=$(security find-identity -v -p codesigning | awk '
    BEGIN { wanted = ENVIRON["DVL_IDENTITY"] }
    $1 ~ /^[0-9]+[)]$/ && length($2) == 40 && $2 ~ /^[[:xdigit:]]+$/ {
        split($0, parts, /"/)
        name = parts[2]
        if (name !~ /^Apple Development:/) next
        if (wanted != "" && wanted != "Apple Development" &&
            wanted != name && toupper(wanted) != toupper($2)) next
        matchID = $2
        count++
    }
    END { if (count > 1) print "multiple"; else if (count == 1) print matchID }
')
case "$identity" in
    "") die '没有匹配的有效 Apple Development 身份。请检查 Xcode 的 Accounts 和 DVL_IDENTITY。仅测试源码可运行 ./build.sh。' ;;
    multiple) die '有多个匹配的开发签名。请用 DVL_IDENTITY 指定证书全名或完整 SHA-1 指纹。' ;;
esac
if [ "${1:-}" = --check ]; then
    echo '环境检查通过。尚未构建或安装。'
    exit 0
fi
if [ -z "${1:-}" ]; then
    printf '%s\n' '这会编译并用本机身份签名，然后打开 macOS 安装器。' \
        '安装的应用、音频驱动和后台服务由这台 Mac 的所有用户共用。' \
        '请暂停播放并退出旧版。安装后打开 Display Volume，若有提示再重启 Mac。'
    printf '继续构建并打开安装器？ [y/N] '
    read -r answer || exit 0
    case "$answer" in y|Y|yes|YES) ;; *) echo '已取消。'; exit 0;; esac
fi
echo '2/4  编译组件并运行离线测试'
scratch=$(mktemp -d "${TMPDIR:-/tmp}/DisplayVolumeLab.XXXXXXXX")
if ! DVL_BUILD_PARENT="$scratch" ./build.sh >"$scratch/build.log" 2>&1; then
    tail -n 24 "$scratch/build.log" >&2
    die "构建失败，详见 $scratch/build.log"
fi
out=$(head -n 1 "$scratch/build.log")
[ -d "$out/root" ] || die '未找到完整的构建结果。'
echo '3/4  验证开发签名和驱动加载'
./Scripts/sign.sh "$out" "$identity"
echo '4/4  制作本机安装包'
./Scripts/package.sh "$out"
version=$(plutil -extract CFBundleShortVersionString raw "$out/root/Applications/Display Volume.app/Contents/Info.plist")
pkg="$out/DisplayVolume-$version.pkg"
[ -s "$pkg" ] || die '未生成安装包。'
echo '此开发构建未经公证，请保留 macOS 安全保护。'
echo "本机安装包 $pkg"
if [ "${1:-}" != --package-only ]; then
    echo '请在系统安装器中核对操作。'
    open "$pkg"
fi
