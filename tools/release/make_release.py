# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (c) 2026 Oliver Gardiner
"""Prepares DaisyFX firmware releases (docs/firmware-update.md).

  release  Checks built binaries and writes one release's files:
             python tools/release/make_release.py release --version v0.2.0 --out dist \\
               --bin stereo=build-stereo/Perspective.bin --bin amp=build-amp/Perspective.bin \\
               --source-url https://github.com/perspective-amplification/DaisyFX/tree/v0.2.0
           Writes dist/v0.2.0/: DaisyFX-v0.2.0-<platform>.bin, release.json, NOTICE.txt.

  index    Writes index.json for a directory holding one folder per release,
           each with its release.json, newest release first:
             python tools/release/make_release.py index --dir site/firmware --keep 2
           --keep removes the folders of all but the newest that many versions
           from the directory first; without it every release is listed.

Uses only the Python standard library.
"""

import argparse
import datetime
import hashlib
import json
import re
import shutil
import sys
from pathlib import Path

REPO = Path(__file__).resolve().parents[2]
FIRMWARE_NAME = "DaisyFX"
MAGIC = b"PAFWID01"
IDENTITY_SIZE = 96
PLATFORMS = {"stereo": 1, "amp": 2}
MAX_APP_SIZE = 480 * 1024
VERSION_RE = re.compile(r"^v(\d+)\.(\d+)\.(\d+)$")
INDEX_SCHEMA = 1

# Licences that apply to the firmware binary, in NOTICE.txt order.
NOTICES = [
    ("DaisyFX firmware (GPL-3.0-or-later)", "LICENSE"),
    ("libDaisy (MIT)", "dependencies/libDaisy/LICENSE"),
    ("DaisySP (MIT)", "dependencies/DaisySP/LICENSE"),
    ("DaisySP-LGPL (LGPL)", "dependencies/DaisySP/DaisySP-LGPL/LICENSE"),
    ("DaisySeedGFX2 (MIT)", "dependencies/DaisySeedGFX2/LICENSE"),
    ("CMSIS-DSP (Apache-2.0)", "dependencies/CMSIS-DSP/LICENSE"),
    ("Liberation Sans, in the DaisyFX Body display font (SIL OFL 1.1)", "fonts/Liberation Sans/LICENSE"),
    ("Bravura, in the DaisyFX Body display font (SIL OFL 1.1)", "fonts/Bravura/OFL.txt"),
    ("Cabin, the display font for the tuner (SIL OFL 1.1)", "fonts/Cabin/OFL.txt"),
]


def fail(message):
    print(f"error: {message}", file=sys.stderr)
    sys.exit(1)


def read_identity(data):
    """Returns (platform, name, version) from a binary's identity record."""
    count = data.count(MAGIC)
    if count != 1:
        raise ValueError(f"expected one identity record, found {count}")
    at = data.find(MAGIC)
    record = data[at:at + IDENTITY_SIZE]
    if len(record) != IDENTITY_SIZE:
        raise ValueError("identity record is truncated")

    def text(raw):
        return raw.split(b"\0", 1)[0].decode("utf-8")

    return record[8], text(record[12:32]), text(record[32:96])


def version_key(version):
    match = VERSION_RE.match(version)
    return tuple(int(part) for part in match.groups()) if match else (-1, -1, -1)


DEFAULT_CONFIGURATION = REPO / "configs" / "default.json"
CHAIN_LIBRARY_URL = "https://github.com/perspective-amplification/DaisyChains"
LICENCE_URLS = {"CC-BY-4.0": "https://creativecommons.org/licenses/by/4.0/"}


def chain_credits():
    """Lines crediting each chain of the built-in configuration, from the
    author and licence it carries (docs/design/chain-json.md, Credits and
    versions). A chain without them stops the release."""
    config = json.loads(DEFAULT_CONFIGURATION.read_text(encoding="utf-8"))
    lines, licences = [], set()
    for entry in config.get("chains", []):
        chain = entry.get("chain")
        if not isinstance(chain, dict):
            continue
        author, licence = chain.get("author"), chain.get("licence")
        if not author or not licence:
            fail(f"configs/default.json: chain {chain.get('key')} has no author or licence to credit")
        lines.append(f"  {chain['name']}, by {author} ({licence})")
        licences.add(licence)
    if not lines:
        return []
    out = ["=" * 78, "Effect chains in the built-in configuration", "(configs/default.json)", "=" * 78, "",
           "These chains are from the DaisyChains library, and are shared by their",
           "authors under the licence each names:", f"{CHAIN_LIBRARY_URL}", ""]
    out += lines + [""]
    for licence in sorted(licences):
        url = LICENCE_URLS.get(licence, f"https://spdx.org/licenses/{licence}.html")
        out.append(f"{licence}: {url}")
    return out + [""]


def write_notice(path, version, source_url):
    lines = [
        f"{FIRMWARE_NAME} firmware {version}",
        "",
        "This firmware is free software, licensed under the GNU General Public",
        "License version 3 or (at your option) any later version.",
        f"Complete corresponding source code: {source_url}",
        "",
        "The firmware includes the effect chains and third-party components below.",
        "Their credits and licences follow.",
        "",
    ]
    lines += chain_credits()
    for title, rel in NOTICES:
        licence = REPO / rel
        if not licence.is_file():
            fail(f"licence file missing: {rel}")
        lines += ["=" * 78, title, f"({rel})", "=" * 78, "",
                  licence.read_text(encoding="utf-8", errors="replace").rstrip(), ""]
    path.write_text("\n".join(lines) + "\n", encoding="utf-8", newline="\n")


def cmd_release(args):
    if not VERSION_RE.match(args.version):
        fail(f"version must look like v1.2.3, got {args.version!r}")

    bins = {}
    for item in args.bin:
        platform, _, path = item.partition("=")
        if platform not in PLATFORMS or not path:
            fail(f"--bin must be PLATFORM=PATH with PLATFORM in {sorted(PLATFORMS)}: {item!r}")
        bins[platform] = Path(path)
    if set(bins) != set(PLATFORMS):
        fail(f"need a binary for each platform: {sorted(PLATFORMS)}")

    out = Path(args.out) / args.version
    if out.exists():
        shutil.rmtree(out)
    out.mkdir(parents=True)

    files = []
    for platform in sorted(bins):
        data = bins[platform].read_bytes()
        try:
            platform_id, name, version = read_identity(data)
        except ValueError as error:
            fail(f"{bins[platform]}: {error}")
        problems = []
        if platform_id != PLATFORMS[platform]:
            problems.append(f"platform is {platform_id}, expected {PLATFORMS[platform]}")
        if name != FIRMWARE_NAME:
            problems.append(f"name is {name!r}")
        if version.endswith("-cputest"):
            problems.append("it is the CPU limit test build (make CPU_LIMIT_TEST=1), never released")
        elif version.endswith("-cabirtest"):
            problems.append("it is the cab IR test build (make CAB_IR_TEST=1), never released")
        elif version != args.version:
            problems.append(f"version is {version!r}, expected {args.version!r} (build from a clean checkout of the tag)")
        if not 0 < len(data) <= MAX_APP_SIZE:
            problems.append(f"size {len(data)} is outside 1..{MAX_APP_SIZE}")
        if problems:
            fail(f"{bins[platform]}: " + "; ".join(problems))

        filename = f"{FIRMWARE_NAME}-{args.version}-{platform}.bin"
        (out / filename).write_bytes(data)
        files.append({
            "platform": platform,
            "platform_id": PLATFORMS[platform],
            "url": f"{args.version}/{filename}",
            "size": len(data),
            "sha256": hashlib.sha256(data).hexdigest(),
        })

    write_notice(out / "NOTICE.txt", args.version, args.source_url)
    release = {
        "version": args.version,
        "date": datetime.date.today().isoformat(),
        "source_url": args.source_url,
        "notice_url": f"{args.version}/NOTICE.txt",
        "files": files,
    }
    (out / "release.json").write_text(json.dumps(release, indent=2) + "\n", encoding="utf-8", newline="\n")
    print(f"wrote {out}")


def cmd_index(args):
    root = Path(args.dir)
    if args.keep is not None and args.keep < 1:
        fail("--keep must be at least 1")
    releases = []
    for path in sorted(root.glob("*/release.json")):
        release = json.loads(path.read_text(encoding="utf-8"))
        if release.get("version") != path.parent.name or not VERSION_RE.match(release["version"]):
            fail(f"{path}: version does not match its folder")
        for f in release["files"]:
            data = (root / f["url"]).read_bytes()
            if len(data) != f["size"] or hashlib.sha256(data).hexdigest() != f["sha256"]:
                fail(f"{f['url']}: size or hash does not match release.json")
        releases.append(release)
    releases.sort(key=lambda r: version_key(r["version"]), reverse=True)
    if args.keep is not None:
        for release in releases[args.keep:]:
            shutil.rmtree(root / release["version"])
            print(f"left out {release['version']}")
        releases = releases[:args.keep]
    index = {"schema": INDEX_SCHEMA, "name": FIRMWARE_NAME, "releases": releases}
    (root / "index.json").write_text(json.dumps(index, indent=2) + "\n", encoding="utf-8", newline="\n")
    print(f"wrote {root / 'index.json'} with {len(releases)} release(s)")


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    sub = parser.add_subparsers(dest="command", required=True)

    release = sub.add_parser("release", help="check binaries and write one release")
    release.add_argument("--version", required=True)
    release.add_argument("--out", required=True)
    release.add_argument("--bin", action="append", default=[], metavar="PLATFORM=PATH")
    release.add_argument("--source-url", required=True)
    release.set_defaults(func=cmd_release)

    index = sub.add_parser("index", help="write index.json for published releases")
    index.add_argument("--dir", required=True)
    index.add_argument("--keep", type=int, metavar="N", help="keep only the newest N versions")
    index.set_defaults(func=cmd_index)

    args = parser.parse_args()
    args.func(args)


if __name__ == "__main__":
    main()
