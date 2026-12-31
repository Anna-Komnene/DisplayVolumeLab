#!/usr/bin/env python3
# SPDX-License-Identifier: LicenseRef-MITNC-1.1
"""Check our local distribution build without installing it or running its code."""

import argparse
import base64
import os
from pathlib import Path
import plistlib
import pwd
import re
import subprocess
import tempfile
import xml.etree.ElementTree as ET

ROOT = Path(__file__).resolve().parents[1]
COMPONENT = "DisplayVolumeLab-core.pkg"
PACKAGE_ID = "local.displayvolumelab.pkg"
MAIL = re.compile(rb"[A-Za-z0-9._%+-]{1,100}@[A-Za-z0-9.-]+[.][A-Za-z]{2,20}")
PRIVATE = re.compile(
    rb"/Users[/]|/var/folders/|/Documents/Codex/|DerivedData/|Apple Development:"
    rb"|-----BEGIN [A-Z0-9 ]*PRIVATE KEY|github_pat_|gh[pousr]_[A-Za-z0-9]{30,}"
    rb"|ProvisionedDevices|AppleGFXHDAEngine|AppleHDAEngine|AppleUSBAudioEngine", re.I)
ACCOUNT = re.compile(rb"(?<![\w.-])" + re.escape(pwd.getpwuid(os.getuid()).pw_name.encode())
                     + rb"(?![\w-])", re.I)


def require(condition, message):
    if not condition:
        raise SystemExit("Package check failed: " + message)


def run(command, *args):
    # Tool output can include the signing identity, team and local paths.
    result = subprocess.run([command, *args], capture_output=True,
                            env={**os.environ, "LC_ALL": "C"})
    require(result.returncode == 0, f"{Path(command).name} {args[0]} failed")
    return result.stdout + result.stderr


def privacy(data, area):
    # Also catch text encoded as UTF-16 in binary plists and executables.
    text = data.replace(b"\x00", b"")
    require(not PRIVATE.search(text), f"private build data in {area}")
    require(not ACCOUNT.search(data) and not ACCOUNT.search(text), f"local account in {area}")
    for address in MAIL.findall(text):
        # A CA contact is not a developer's address.
        require(address.lower().endswith((b"appleca@apple.com", b"certs@apple.com")),
                f"email in {area}")


def installer(pkg, scratch, rehearsal):
    toc_file = scratch / "toc.xml"
    run("/usr/bin/xar", "-f", pkg, "--dump-toc=" + str(toc_file))
    toc = ET.parse(toc_file).getroot().find("toc")
    require(toc is not None and bool(toc.findall("file")), "invalid archive")
    require(toc.find(".//user") is None and toc.find(".//uid") is None, "archive owner metadata")
    for node in toc.iter("file"):
        name = node.findtext("name", "")
        require(node.findtext("type") in ("file", "directory") and
                name not in ("", ".", "..") and "/" not in name, "invalid archive entry")
    privacy(toc_file.read_bytes(), "archive metadata")
    signature = toc.find("signature")
    if rehearsal:
        require(signature is None and toc.find("x-signature") is None, "expected unsigned installer")
        return None
    require(signature is not None, "missing installer signature")
    result = run("/usr/sbin/pkgutil", "--check-signature", pkg)
    team = re.search(rb"Developer ID Installer: [^\r\n]+ \(([A-Z0-9]{10})\)", result)
    require(team, "expected Developer ID Installer")
    # XAR stores the certificate chain as base64. Inspect the leaf separately.
    leaf = signature.find(".//{*}X509Certificate")
    require(leaf is not None and leaf.text, "missing installer certificate")
    privacy(base64.b64decode(leaf.text), "installer certificate")
    return team.group(1)


def signed(code, team):
    run("/usr/bin/codesign", "--verify", "--strict", "--deep", code)
    details = run("/usr/bin/codesign", "--display", "--verbose=4", code)
    require(re.search(rb"^CodeDirectory .*\bflags=.*\bruntime\b", details, re.M),
            f"missing hardened runtime on {code.name}")
    if team is None:
        require(b"Signature=adhoc" in details, f"expected ad hoc signature on {code.name}")
        return
    require(b"Authority=Developer ID Application: " in details and
            b"TeamIdentifier=" + team in details.splitlines(), f"unexpected signer on {code.name}")
    require(re.search(rb"^Timestamp=.+", details, re.M), f"missing secure timestamp on {code.name}")


def contents(tree, team):
    component = tree / COMPONENT
    payload = component / "Payload"
    info = ET.parse(component / "PackageInfo").getroot()
    version = info.get("version")
    require(version and info.get("identifier") == PACKAGE_ID and info.get("install-location") == "/",
            "unexpected package identity or destination")
    dist = ET.parse(tree / "Distribution").getroot()
    refs = [(ref.get("id"), ref.get("version"), ref.text.strip())
            for ref in dist.findall("pkg-ref") if ref.text and ref.text.strip()]
    require(refs == [(PACKAGE_ID, version, "#" + COMPONENT)], "distribution component mismatch")
    require(dist.find(f"pkg-ref[@id='{PACKAGE_ID}']/must-close/app[@id='local.displayvolumelab.Settings']")
            is not None, "missing application close check")
    expected = {tree / "Distribution", component / "PackageInfo", component / "Bom"}
    for language in ("en", "zh-Hans"):
        for page in ("Welcome.html", "Conclusion.html"):
            expected.add(tree / "Resources" / (language + ".lproj") / page)
    for name in ("preinstall", "postinstall"):
        script = component / "Scripts" / name
        require(info.find(f"scripts/{name}[@file='./{name}']") is not None and
                os.access(script, os.X_OK) and script.read_bytes() == (ROOT / "Packaging/Installer" / name).read_bytes(),
                f"unexpected {name}")
        expected.add(script)
    for folder, label in (("LaunchAgents", "Route"), ("LaunchAgents", "Install"), ("LaunchDaemons", "Relay")):
        job = payload / "Library" / folder / f"local.displayvolumelab.{label}.plist"
        require(job.read_bytes() == (ROOT / "Packaging" / job.name).read_bytes(), "launchd definition changed")
        expected.add(job)

    app = payload / "Applications/Display Volume.app"
    driver = payload / "Library/Audio/Plug-Ins/HAL/DisplayVolumeLab.driver"
    base = payload / "Library/Application Support/DisplayVolumeLab"
    tools = [base / name for name in ("RelayService", "DisplayWatch", "measure05", "bench05")]
    tools.append(app / "Contents/MacOS/displayctl")
    code = {item: item for item in tools}
    for bundle, source in ((app, "Settings"), (driver, "Driver")):
        directory = bundle / "Contents"
        plist = directory / "Info.plist"
        actual = plistlib.loads(plist.read_bytes())
        original = plistlib.loads((ROOT / "Sources" / source / "Info.plist").read_bytes())
        for key in ("CFBundleIdentifier", "CFBundleExecutable", "CFBundleVersion", "CFBundleShortVersionString"):
            require(actual[key] == original[key], f"{source} {key} mismatch")
        if bundle == app:
            require(actual.get("DVLReleaseChannel") == original.get("DVLReleaseChannel"),
                    "release channel mismatch")
            if team is not None:
                require("DVLReleaseChannel" not in actual, "expected a stable release")
            require(actual["CFBundleName"] == actual["CFBundleDisplayName"] == app.stem,
                    "application name mismatch")
            require(actual["CFBundleIconFile"] == "AppIcon", "missing fallback icon reference")
            if "CFBundleIconName" in actual:
                require(actual["CFBundleIconName"] == "AppIcon", "unexpected asset name")
                catalog = directory / "Resources/Assets.car"
                require(catalog.stat().st_size > 0, "empty asset catalog")
                expected.add(catalog)
        require(actual["CFBundleShortVersionString"] == version, "component version mismatch")
        code[directory / "MacOS" / actual["CFBundleExecutable"]] = bundle
        expected.update((plist, directory / "_CodeSignature/CodeResources"))
        for name in ("LICENSE", "NOTICE", "licenses/Apache-2.0.txt", "licenses/UPSTREAM.txt"):
            notice = directory / "Resources" / Path(name).name
            require(notice.read_bytes() == (ROOT / name).read_bytes(), "license or notice mismatch")
            expected.add(notice)
    icon = app / "Contents/Resources/AppIcon.icns"
    require(icon.read_bytes().startswith(b"icns"), "invalid fallback icon")
    expected.add(icon)
    for language in ("en", "zh-Hans"):
        relative = Path(language + ".lproj") / "InfoPlist.strings"
        localized = app / "Contents/Resources" / relative
        require(localized.read_bytes() == (ROOT / "Sources/Settings" / relative).read_bytes(),
                "localized application name mismatch")
        expected.add(localized)
    expected.update(code)
    files = set()
    for path in tree.rglob("*"):
        require(not path.is_symlink(), "unexpected symbolic link")
        if not path.is_dir():
            require(path.is_file() and path in expected, "unexpected file in package")
            files.add(path)
            data = path.read_bytes()
            privacy(data, path.name)
            # 64-bit little-endian Mach-O, CPU_TYPE_ARM64.
            require(data.startswith(bytes.fromhex("cffaedfe0c000001")) == (path in code),
                    "unexpected executable format")
    require(files == expected and len(code) == 7, "incomplete package")
    for binary, target in code.items():
        require(os.access(binary, os.X_OK), f"{binary.name} lacks execute permission")
        signed(target, team)
    return version


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("package", type=Path)
    parser.add_argument("--rehearsal", action="store_true", help="require unsigned pkg with ad hoc code")
    args = parser.parse_args()
    pkg = args.package.resolve()
    require(pkg.is_file(), "package not found")
    with tempfile.TemporaryDirectory() as tmp:
        scratch = Path(tmp)
        team = installer(pkg, scratch, args.rehearsal)
        tree = scratch / "expanded"
        run("/usr/sbin/pkgutil", "--expand-full", pkg, tree)
        version = contents(tree, team)
    mode = "rehearsal only" if args.rehearsal else "Developer ID"
    print(f"PASS {mode} {version}: installer layout, 7 signed arm64 binaries, notices and privacy checks")


if __name__ == "__main__":
    try:
        main()
    except (OSError, ET.ParseError, ValueError, KeyError, plistlib.InvalidFileException):
        raise SystemExit("Package check failed: unreadable package or build metadata") from None
