#!/usr/bin/env python3
"""Merge ci/build-release.sh fragments into a release's manifest.json and SHA256SUMS.

    ci/release-manifest.py --out DIR [--base manifest.json] [--tag TAG] [--version VER]
                           [--min-hyprland VER] [--asset FILE]... FRAGMENT...

Each FRAGMENT is a fragment-<channel>-<arch>.json with its packages beside it. Packages new to
the manifest are copied into DIR; DIR also gets manifest.json and SHA256SUMS (every package in the
manifest, plus each --asset, such as install.sh). With --base (the release's current manifest, for
hyprland-watch), its entries are kept, so a Hyprland build that is no longer served still matches.

Two channels serving the same Hyprland build give the same plugin file name: the first one's
package is kept and the entry lists both channels.

manifest.json (format 1):
  {"format": 1, "name": "tapestry", "tag": "v0.3.0", "version": "0.3.0-1",
   "min_hyprland": "0.56.0", "created": "<UTC ISO 8601>", "updated": "<UTC ISO 8601>",
   "packages": [
     {"name": "omarchy-tapestry", "version": "0.3.0-1", "arch": "x86_64",
      "file": "omarchy-tapestry-0.3.0-1-x86_64-hypr0123456789ab.pkg.tar.zst",
      "sha256": "...", "size": 123, "channels": ["rc", "edge"], "hyprland_version": "0.57.2-12",
      "hyprland_pkg_sha256": "...", "hyprland_build_id": "0123456789ab..."},
     {"name": "passkey-push", "version": "0.3.0-1", "arch": "any", "file": ..., "sha256": ..., "size": ...},
     {"name": "cable-uhid-bridge", "version": "0.1.1-1", "arch": "aarch64", ...}]}
"""

import argparse
import datetime
import hashlib
import json
import os
import re
import shutil
import sys

FORMAT = 1
FILE_RE = re.compile(r"^[A-Za-z0-9][A-Za-z0-9._+-]*\.pkg\.tar\.zst$")


def sha256(path):
    digest = hashlib.sha256()
    with open(path, "rb") as f:
        for block in iter(lambda: f.read(1 << 20), b""):
            digest.update(block)
    return digest.hexdigest()


def now():
    return datetime.datetime.now(datetime.timezone.utc).strftime("%Y-%m-%dT%H:%M:%SZ")


def fail(message):
    print(f"release-manifest: {message}", file=sys.stderr)
    sys.exit(1)


def main():
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("--out", required=True)
    parser.add_argument("--base")
    parser.add_argument("--tag")
    parser.add_argument("--version")
    parser.add_argument("--min-hyprland")
    parser.add_argument("--asset", action="append", default=[])
    parser.add_argument("fragments", nargs="*")
    args = parser.parse_args()

    if args.base:
        with open(args.base) as f:
            manifest = json.load(f)
        if manifest.get("format") != FORMAT:
            fail(f"{args.base} is format {manifest.get('format')}, not {FORMAT}")
        for key in ("tag", "version"):
            given = getattr(args, key)
            if given and given != manifest.get(key):
                fail(f"--{key} {given} differs from the base manifest's {manifest.get(key)}")
    else:
        if not (args.tag and args.version):
            fail("a new manifest needs --tag and --version")
        manifest = {"format": FORMAT, "name": "tapestry", "tag": args.tag,
                    "version": args.version, "created": now(), "packages": []}
    if args.min_hyprland:
        manifest["min_hyprland"] = args.min_hyprland
    manifest["updated"] = now()
    packages = manifest.setdefault("packages", [])
    by_file = {p["file"]: p for p in packages}

    os.makedirs(args.out, exist_ok=True)
    added = []
    for fragment_path in args.fragments:
        with open(fragment_path) as f:
            fragment = json.load(f)
        here = os.path.dirname(os.path.abspath(fragment_path))
        for pkg in fragment.get("packages", []):
            name, file = pkg.get("name"), pkg.get("file", "")
            if not FILE_RE.match(file):
                fail(f"{fragment_path}: unexpected file name {file!r}")
            if name in ("omarchy-tapestry", "passkey-push") and pkg.get("version") != manifest["version"]:
                fail(f"{fragment_path}: {file} is version {pkg.get('version')}, the release is {manifest['version']}")
            existing = by_file.get(file)
            if existing:
                if name == "omarchy-tapestry":
                    if existing.get("hyprland_build_id") != pkg.get("hyprland_build_id"):
                        fail(f"{file}: two Hyprland builds share a name")
                    for channel in pkg.get("channels", []):
                        if channel not in existing.setdefault("channels", []):
                            existing["channels"].append(channel)
                continue
            path = os.path.join(here, file)
            if not os.path.isfile(path):
                fail(f"{fragment_path}: {file} isn't beside it")
            if sha256(path) != pkg.get("sha256"):
                fail(f"{file}: its sha256 isn't the fragment's")
            shutil.copyfile(path, os.path.join(args.out, file))
            packages.append(pkg)
            by_file[file] = pkg
            added.append(file)

    with open(os.path.join(args.out, "manifest.json"), "w") as f:
        json.dump(manifest, f, indent=2)
        f.write("\n")
    sums = {p["file"]: p["sha256"] for p in packages}
    for asset in args.asset:
        sums[os.path.basename(asset)] = sha256(asset)
    with open(os.path.join(args.out, "SHA256SUMS"), "w") as f:
        for file in sorted(sums):
            f.write(f"{sums[file]}  {file}\n")
    for file in added:
        print(f"added {file}")
    print(f"{len(packages)} packages in the manifest for {manifest['tag']}")


if __name__ == "__main__":
    main()
