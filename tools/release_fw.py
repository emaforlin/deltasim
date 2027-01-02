#!/usr/bin/env python3
"""Build, sign and publish a firmware release from this machine (#126, #213).

    git tag fw-v1.4.0
    tools/release_fw.py build --key <release key>     # fw/build-release/fw.bin and stable.json
    tools/xfer_send.py --port /dev/ttyUSB0 fw/build-release/fw.bin   # try it on your dash
    tools/release_fw.py publish [--preview]           # a GitHub Release with those two files

Run it with ESP-IDF's export.sh sourced. Building and publishing are separate
steps, so the bytes tried on a dash are the bytes users get. How to set up the
release key and GitHub's CLI, and what to do about a bad release:
docs/guides/publishing-firmware.md.

build refuses a dirty tree, a HEAD without a fw-v<major>.<minor>.<patch> tag and
a HEAD outside origin/main. It builds the release profile, fw/sdkconfig.defaults
plus fw/sdkconfig.release, from scratch in fw/build-release with its own
sdkconfig, signed with the release key (--key, or DELTASIM_RELEASE_KEY), checks the image's version against the tag and its signature against
fw/release_key.pub.pem, and writes the manifest next to it.

publish rebuilds nothing. It checks fw.bin against stable.json and the release
key again, refuses a private repo, a version that is already released and one
not higher than the newest firmware release (the highest fw-v* that is neither a
draft nor a pre-release), and asks for a typed `yes`. Then it pushes the tag,
creates the GitHub Release fw-v<version> of emaforlin/deltasim with fw.bin and
stable.json attached (gh release create), downloads both back with no login, from
the addresses the exporter uses, and checks that GitHub's list shows it as the
newest firmware release. --preview makes it a pre-release, which is never the
newest firmware release. Run again for a version that is already released the
same way, it publishes nothing and repeats only that check.

Python standard library and GitHub's CLI (gh), signed in. tools/test_release_fw.py
tests it without the network, GitHub or ESP-IDF.
"""

import argparse
import datetime
import hashlib
import http.client
import json
import os
import re
import shutil
import struct
import subprocess
import sys
import urllib.error
import urllib.request
from pathlib import Path

REPO = Path(__file__).resolve().parent.parent

TAG_RE = re.compile(r"^fw-v(0|[1-9][0-9]*)\.(0|[1-9][0-9]*)\.(0|[1-9][0-9]*)$")
VERSION_RE = re.compile(r"^(0|[1-9][0-9]*)\.(0|[1-9][0-9]*)\.(0|[1-9][0-9]*)$")

# ── fw.bin: the same offsets as tools/xfer_send.py ──
ESP_IMAGE_MAGIC = 0xE9
APP_DESC_MAGIC = 0xABCD5432
APP_DESC_OFFSET = 32  # image header (24) + first segment header (8)
APP_DESC_VERSION_OFFSET = APP_DESC_OFFSET + 16
IMAGE_DESC_OFFSET = 288  # libs/protocol/telemetry_protocol.h TELEM_IMAGE_DESC_OFFSET
IMAGE_DESC_MAGIC = 0x48534144  # TELEM_IMAGE_DESC_MAGIC

# ── Where releases go: what the exporter reads (telemetry_exporter/app/update/firmware_manifest.h) ──
GITHUB_REPO = "emaforlin/deltasim"
RELEASES_URL = f"https://github.com/{GITHUB_REPO}/releases/"
MANIFEST_NAME = "stable.json"
FW_NAME = "fw.bin"
LICENCE_FILES = ("LICENSE", "LICENSING.md", "THIRD_PARTY_NOTICES.md")
GH = "gh"

KEY_ENV = "DELTASIM_RELEASE_KEY"
ESPSECURE = "espsecure.py"
IDF_PY = "idf.py"


class ReleaseError(Exception):
    """A refusal or a failed step; the message says which and why."""


class Paths:
    def __init__(self, repo):
        self.repo = Path(repo)
        self.fw = self.repo / "fw"
        self.out = self.fw / "build-release"
        self.fw_bin = self.out / "fw.bin"
        self.manifest = self.out / "stable.json"
        self.overlay = self.out / "sdkconfig.key"
        self.sdkconfig = self.out / "sdkconfig"
        self.defaults = self.fw / "sdkconfig.defaults"
        self.release_defaults = self.fw / "sdkconfig.release"
        self.pubkey = self.fw / "release_key.pub.pem"
        self.protocol_h = self.repo / "libs" / "protocol" / "telemetry_protocol.h"


# ── Versions ───────────────────────────────────────────────────────────────


def parse_version(text):
    """'1.4.0' -> (1, 4, 0); None for anything else (no leading zeros, no suffix)."""
    m = VERSION_RE.match(text or "")
    return tuple(int(g) for g in m.groups()) if m else None


def tag_version(tag):
    """'fw-v1.4.0' -> '1.4.0'; None if the tag is not a release tag."""
    return tag[len("fw-v") :] if TAG_RE.match(tag) else None


def is_newer(new, published):
    """Numeric order: 1.10.0 is newer than 1.9.0."""
    return parse_version(new) > parse_version(published)


def newest_firmware(releases):
    """The highest fw-v* tag of (tag, is_draft, is_prerelease) rows, without drafts and pre-releases; None if none."""
    tags = [tag for tag, draft, prerelease in releases if not draft and not prerelease and tag_version(tag)]
    return max(tags, key=lambda tag: parse_version(tag_version(tag)), default=None)


# ── The image and the manifest ─────────────────────────────────────────────


def image_info(data):
    """The version (esp_app_desc_t) and partition layout (telemetry_image_desc_t) of fw.bin."""
    if len(data) < IMAGE_DESC_OFFSET + 8 or data[0] != ESP_IMAGE_MAGIC:
        raise ReleaseError("fw.bin is not an ESP image")
    (magic,) = struct.unpack_from("<I", data, APP_DESC_OFFSET)
    if magic != APP_DESC_MAGIC:
        raise ReleaseError("fw.bin has no esp_app_desc_t")
    version = data[APP_DESC_VERSION_OFFSET : APP_DESC_VERSION_OFFSET + 32].split(b"\0", 1)[0].decode("ascii", "replace")
    magic, layout = struct.unpack_from("<IB", data, IMAGE_DESC_OFFSET)
    if magic != IMAGE_DESC_MAGIC:
        raise ReleaseError("fw.bin has no telemetry_image_desc_t: it does not say which partition layout it boots on")
    return version, layout


def read_protocol(header_text):
    """(TELEM_PROTOCOL_MAJOR, TELEM_PROTOCOL_MINOR) from telemetry_protocol.h."""
    values = []
    for name in ("TELEM_PROTOCOL_MAJOR", "TELEM_PROTOCOL_MINOR"):
        m = re.search(rf"^#define\s+{name}\s+([0-9]+)\b", header_text, re.MULTILINE)
        if not m:
            raise ReleaseError(f"telemetry_protocol.h does not define {name}")
        values.append(int(m.group(1)))
    return tuple(values)


def release_tag_of(version):
    return f"fw-v{version}"


def firmware_key(version):
    """The image's path in stable.json, under <releases>/download/."""
    return f"{release_tag_of(version)}/{FW_NAME}"


def manifest_url(version, base=RELEASES_URL):
    """The manifest of a version's release, as the exporter asks for it."""
    return download_url(f"{release_tag_of(version)}/{MANIFEST_NAME}", base)


def download_url(path, base=RELEASES_URL):
    return f"{base}download/{path}"


def make_manifest(data, version, protocol, layout, released):
    """stable.json, in the field order of #126."""
    return {
        "product": "firmware",
        "version": version,
        "protocol": {"major": protocol[0], "minor": protocol[1]},
        "layout": layout,
        "path": firmware_key(version),
        "sha256": hashlib.sha256(data).hexdigest(),
        "size": len(data),
        "released": released.astimezone(datetime.timezone.utc).strftime("%Y-%m-%dT%H:%M:%SZ"),
    }


def manifest_bytes(manifest):
    return (json.dumps(manifest, indent=2) + "\n").encode()


def check_manifest_matches(manifest, data):
    """fw.bin is the file stable.json describes, and that file is the version it names."""
    version = manifest.get("version")
    if manifest.get("product") != "firmware" or parse_version(version) is None:
        raise ReleaseError(f"stable.json does not describe a firmware version: {manifest!r}")
    if manifest.get("path") != firmware_key(version):
        raise ReleaseError(f"stable.json names {manifest.get('path')!r}, not {firmware_key(version)!r}")
    problems = []
    if manifest.get("size") != len(data):
        problems.append(f"size {len(data)}, stable.json says {manifest.get('size')}")
    sha = hashlib.sha256(data).hexdigest()
    if manifest.get("sha256") != sha:
        problems.append(f"sha256 {sha}, stable.json says {manifest.get('sha256')}")
    image_version, layout = image_info(data)
    if image_version != version:
        problems.append(f"version {image_version}, stable.json says {version}")
    if manifest.get("layout") != layout:
        problems.append(f"layout {layout}, stable.json says {manifest.get('layout')}")
    if problems:
        raise ReleaseError("fw.bin does not match stable.json: " + "; ".join(problems) + ". Run build again.")
    return version


# ── What the steps touch outside Python ────────────────────────────────────


def release_notes(tag):
    """What the release page says: the source of its fw.bin and the licence, both at the release's tag."""
    base = f"https://github.com/{GITHUB_REPO}"
    links = [f"[{name}]({base}/blob/{tag}/{name})" for name in LICENCE_FILES]
    return (
        f"Firmware {tag_version(tag)}, published with tools/release_fw.py.\n\n"
        f"The source of this {FW_NAME} is the tag [{tag}]({base}/tree/{tag}).\n\n"
        f"Licence: {', '.join(links[:-1])} and {links[-1]}.\n"
    )


class GitHubReleases:
    """The repo's releases, through GitHub's CLI and the owner's own login."""

    def __init__(self, repo, run):
        self.repo = repo
        self.run = run

    def _gh(self, *args):
        return self.run([GH, *args])

    def is_private(self):
        r = self._gh("api", f"repos/{self.repo}", "--jq", ".private")
        if r.returncode != 0:
            raise ReleaseError(f"cannot read {self.repo} with gh (run gh auth login): {r.stderr.strip()}")
        return r.stdout.strip() != "false"

    def release(self, tag):
        """{'isDraft': …, 'isPrerelease': …} for the release with this tag, or None if there is none."""
        r = self._gh("release", "view", tag, "--repo", self.repo, "--json", "tagName,isDraft,isPrerelease")
        if r.returncode != 0:
            if "release not found" in r.stderr:
                return None
            raise ReleaseError(f"cannot read the release {tag} of {self.repo}: {r.stderr.strip()}")
        try:
            return json.loads(r.stdout)
        except ValueError:
            raise ReleaseError(f"gh release view {tag} did not answer JSON: {r.stdout.strip()!r}") from None

    def newest_firmware_tag(self):
        """The tag of the newest firmware release (newest_firmware), or None if there is none."""
        r = self._gh(
            "api", "--paginate", f"repos/{self.repo}/releases?per_page=100",
            "--jq", ".[] | [.tag_name, .draft, .prerelease] | @tsv",
        )
        if r.returncode != 0:
            raise ReleaseError(f"cannot list the releases of {self.repo}: {r.stderr.strip()}")
        rows = []
        for line in r.stdout.splitlines():
            fields = line.split("\t")
            if len(fields) != 3:
                raise ReleaseError(f"cannot list the releases of {self.repo}: gh answered the row {line!r}")
            tag, draft, prerelease = fields
            rows.append((tag, draft == "true", prerelease == "true"))
        return newest_firmware(rows)

    def create(self, tag, files, prerelease):
        """The release, from the tag already pushed (--verify-tag): gh never makes a tag of its own."""
        version = tag_version(tag)
        cmd = [
            "release", "create", tag, *(str(f) for f in files),
            "--repo", self.repo,
            "--verify-tag",
            "--title", f"Firmware {version}{' (preview)' if prerelease else ''}",
            "--notes", release_notes(tag),
        ]
        # --latest: exporters built before #227 read latest/download/stable.json.
        cmd += ["--prerelease"] if prerelease else ["--latest"]
        r = self._gh(*cmd)
        if r.returncode != 0:
            raise ReleaseError(
                f"gh release create {tag} failed: {r.stderr.strip()}. If it left a draft release, delete it on "
                f"GitHub and publish again"
            )


class Env:
    """Commands, the person at the keyboard, the clock and the network."""

    def __init__(self, repo=REPO):
        self.paths = Paths(repo)

    def run(self, cmd, stream=False):
        """stream: the output goes to the terminal (the build), not into the result."""
        try:
            if stream:
                return subprocess.run(cmd, cwd=self.paths.repo, check=False)
            return subprocess.run(cmd, cwd=self.paths.repo, check=False, capture_output=True, text=True)
        except FileNotFoundError:
            raise ReleaseError(f"{cmd[0]} not found: run it with ESP-IDF's export.sh sourced") from None

    def which(self, name):
        return shutil.which(name)

    def getenv(self, name):
        return os.environ.get(name)

    def ask(self, prompt):
        return input(prompt)

    def say(self, text):
        print(text, flush=True)

    def now(self):
        return datetime.datetime.now(datetime.timezone.utc)

    def releases(self):
        return GitHubReleases(GITHUB_REPO, self.run)

    def anonymous_get(self, url):
        """(status, body) of a GET with no credentials, following GitHub's redirect to its asset host."""
        try:
            with urllib.request.urlopen(urllib.request.Request(url, method="GET"), timeout=60) as resp:
                return resp.status, resp.read()
        except urllib.error.HTTPError as e:
            return e.code, b""
        except urllib.error.URLError as e:
            raise ReleaseError(f"cannot reach {url}: {e.reason}") from None
        except (OSError, http.client.HTTPException) as e:
            # A connection cut mid-download: IncompleteRead, a reset, a timeout.
            raise ReleaseError(f"cannot read {url}: {e!r}") from None


# ── Shared checks ──────────────────────────────────────────────────────────


def git(env, *args):
    r = env.run(["git", *args])
    if r.returncode != 0:
        raise ReleaseError(f"git {' '.join(args)} failed: {r.stderr.strip()}")
    return r.stdout


def require_idf(env):
    for tool in (IDF_PY, ESPSECURE):
        if not env.which(tool):
            raise ReleaseError(f"{tool} not found: source ESP-IDF first (. $HOME/esp/esp-idf/export.sh)")


def verify_signature(env, image_path):
    p = env.paths
    if not p.pubkey.is_file():
        raise ReleaseError(
            f"{p.pubkey.relative_to(p.repo)} is missing: extract the release key's public half once and commit it "
            f"({ESPSECURE} extract_public_key --version 2 --keyfile <release key> fw/release_key.pub.pem)"
        )
    r = env.run([ESPSECURE, "verify_signature", "--version", "2", "--keyfile", str(p.pubkey), str(image_path)])
    if r.returncode != 0:
        detail = (r.stderr.strip() or r.stdout.strip()).splitlines()
        raise ReleaseError(
            f"{image_path.name} is not signed with the release key (fw/release_key.pub.pem): "
            + (detail[-1] if detail else f"{ESPSECURE} exited {r.returncode}")
        )


# ── build ──────────────────────────────────────────────────────────────────


def release_tag(env):
    """The one fw-v<major>.<minor>.<patch> tag at HEAD."""
    tags = [t for t in git(env, "tag", "--points-at", "HEAD").split() if t.startswith("fw-v")]
    good = [t for t in tags if tag_version(t)]
    if not good:
        bad = f" ({', '.join(tags)} is not fw-v<major>.<minor>.<patch>)" if tags else ""
        raise ReleaseError(f"HEAD has no release tag{bad}: tag it first, e.g. git tag fw-v1.4.0")
    if len(good) > 1:
        raise ReleaseError(
            f"HEAD has {len(good)} release tags ({', '.join(good)}): keep one. A preview's tag can go "
            f"(git tag -d <tag>): its pre-release on GitHub stays"
        )
    return good[0]


def build(env, key=None):
    p = env.paths
    dirty = git(env, "status", "--porcelain")
    if dirty.strip():
        raise ReleaseError("the tree has uncommitted changes; commit or remove them first:\n" + dirty.rstrip())
    tag = release_tag(env)
    version = tag_version(tag)
    git(env, "fetch", "--quiet", "origin", "main")
    r = env.run(["git", "merge-base", "--is-ancestor", "HEAD", "origin/main"])
    if r.returncode == 1:
        raise ReleaseError(f"HEAD ({tag}) is not on origin/main: release only what is merged")
    if r.returncode != 0:
        raise ReleaseError(f"git merge-base failed: {r.stderr.strip()}")

    key = key or env.getenv(KEY_ENV)
    if not key:
        raise ReleaseError(f"no release key: pass --key <file> or set {KEY_ENV}")
    key = Path(key).expanduser().resolve()
    if not key.is_file():
        raise ReleaseError(f"release key {key} does not exist")
    require_idf(env)

    # From scratch, with an sdkconfig of its own: fw/sdkconfig and fw/build keep the
    # bench's options and the version of the last configure.
    shutil.rmtree(p.out, ignore_errors=True)
    p.out.mkdir(parents=True)
    p.overlay.write_text(f'CONFIG_SECURE_BOOT_SIGNING_KEY="{key}"\n')
    env.say(f"building {tag} in {p.out.relative_to(p.repo)}")
    r = env.run(
        [
            IDF_PY,
            "-C", str(p.fw),
            "-B", str(p.out),
            "-D", f"SDKCONFIG={p.sdkconfig}",
            "-D", f"SDKCONFIG_DEFAULTS={p.defaults};{p.release_defaults};{p.overlay}",
            "build",
        ],
        stream=True,
    )
    if r.returncode != 0:
        raise ReleaseError(f"idf.py build failed (exit {r.returncode})")

    data = p.fw_bin.read_bytes()
    image_version, layout = image_info(data)
    if image_version != version:
        raise ReleaseError(f"the image says version {image_version!r}, the tag {tag}")
    verify_signature(env, p.fw_bin)
    protocol = read_protocol(p.protocol_h.read_text())
    manifest = make_manifest(data, version, protocol, layout, env.now())
    p.manifest.write_bytes(manifest_bytes(manifest))
    env.say(
        f"{p.fw_bin.relative_to(p.repo)}: {version}, {manifest['size']} bytes, sha256 {manifest['sha256']}\n"
        f"Try it on your dash: tools/xfer_send.py --port <port> {p.fw_bin.relative_to(p.repo)}\n"
        "Then: tools/release_fw.py publish"
    )
    return manifest


# ── publish ────────────────────────────────────────────────────────────────


def publish(env, preview=False):
    p = env.paths
    if not p.fw_bin.is_file() or not p.manifest.is_file():
        raise ReleaseError(f"no {p.out.relative_to(p.repo)}/fw.bin and stable.json: run tools/release_fw.py build first")
    data = p.fw_bin.read_bytes()
    manifest_raw = p.manifest.read_bytes()
    try:
        manifest = json.loads(manifest_raw)
    except ValueError as e:
        raise ReleaseError(f"stable.json is not JSON: {e}") from None
    version = check_manifest_matches(manifest, data)
    require_idf(env)
    verify_signature(env, p.fw_bin)
    tag = release_tag_of(version)
    if env.run(["git", "rev-parse", "--quiet", "--verify", f"refs/tags/{tag}"]).returncode != 0:
        raise ReleaseError(f"no local tag {tag}: build and publish from the same clone")
    if not env.which(GH):
        raise ReleaseError(f"{GH} not found: install GitHub's CLI and run gh auth login")

    releases = env.releases()
    # The exporter downloads with no login, and a private repo's release files need one.
    if releases.is_private():
        raise ReleaseError(f"{releases.repo} is private: exporters could not download the release. Make it public first")
    existing = releases.release(tag)
    if existing is not None:
        if existing.get("isDraft"):
            raise ReleaseError(
                f"{tag} is a draft release of {releases.repo}, left by a publish that stopped: delete it on GitHub "
                "and publish again"
            )
        if bool(existing.get("isPrerelease")) != preview:
            if existing.get("isPrerelease"):
                raise ReleaseError(
                    f"{tag} is already a pre-release of {releases.repo}: a preview uses its version. To release the "
                    "same commit, delete the local tag (git tag -d " + tag + "), tag it with the next version and "
                    "run build and publish again"
                )
            raise ReleaseError(f"{tag} is already a release of {releases.repo}: it cannot become a preview")
        # The same publish again, after one that stopped in the read-back: check the files, change nothing.
        env.say(f"{tag} is already {'a pre-release' if preview else 'a release'} of {releases.repo}: "
                "reading its files back, nothing is published")
        read_back(env, releases, version, data, manifest_raw, offered=not preview)
        env.say(f"{tag}: both files read back equal with no login")
        return

    newest_tag = releases.newest_firmware_tag()
    newest = tag_version(newest_tag) if newest_tag else None
    if newest is not None and not is_newer(version, newest):
        raise ReleaseError(f"{version} is not higher than the newest firmware release {newest}")

    if not preview:
        effect = "becomes the newest firmware"
    elif newest is not None:
        effect = f"a pre-release: exporters keep offering {newest}"
    else:
        effect = "a pre-release: exporters offer nothing"
    summary = [
        f"repo       {releases.repo}",
        f"newest     {newest or 'none'}",
        f"new        {version}, {manifest['size']} bytes, sha256 {manifest['sha256']}",
        f"release    {tag}, {effect}",
        f"tag        {tag} is pushed to origin",
    ]
    env.say("\n".join(summary))
    if env.ask("Type yes to publish: ").strip() != "yes":
        raise ReleaseError("not confirmed: nothing published")

    git(env, "push", "origin", f"refs/tags/{tag}")
    releases.create(tag, [p.fw_bin, p.manifest], prerelease=preview)
    read_back(env, releases, version, data, manifest_raw, offered=not preview)
    where = "as a pre-release" if preview else "as the newest firmware release"
    env.say(f"published {version} {where} of {releases.repo}; both files read back equal with no login")


def read_back(env, releases, version, data, manifest_raw, offered):
    """Download the release's files with no login, where the exporter does, and compare them with the local ones.
    Then, if exporters are to offer it, check that GitHub's list has nothing older as the newest firmware.

    It runs once the release is live, so a failure says so: running publish again repeats only this check.
    """
    tag = release_tag_of(version)
    reads = [(download_url(firmware_key(version)), data), (manifest_url(version), manifest_raw)]
    for url, local in reads:
        try:
            status, remote = env.anonymous_get(url)
        except ReleaseError as e:
            raise ReleaseError(f"{tag} is published, but {e}. Run publish again to repeat only this check") from None
        if status != 200:
            raise ReleaseError(
                f"{tag} is published, but an anonymous GET of {url} got {status}, not 200: exporters cannot read it. "
                "Check the release on GitHub, then run publish again to repeat only this check"
            )
        if remote != local:
            raise ReleaseError(
                f"{tag} is published, but {url} differs from the local file: the release has other files than "
                "fw/build-release. Check the release on GitHub; to replace it, tag and build a higher version"
            )
    if not offered:
        return
    try:
        newest_tag = releases.newest_firmware_tag()
    except ReleaseError as e:
        raise ReleaseError(f"{tag} is published, but {e}. Run publish again to repeat only this check") from None
    # A higher release already out is fine.
    if newest_tag is None or is_newer(version, tag_version(newest_tag)):
        raise ReleaseError(
            f"{tag} is published, but the newest firmware release GitHub lists is {newest_tag or 'none'}: exporters "
            f"do not offer {version}. Check the release on GitHub, then run publish again to repeat only this check"
        )


# ── Command line ───────────────────────────────────────────────────────────


def main(argv=None, env=None):
    parser = argparse.ArgumentParser(description=__doc__.split("\n\n", 1)[0])
    sub = parser.add_subparsers(dest="command", required=True)
    b = sub.add_parser("build", help="build and sign fw/build-release/fw.bin and write stable.json")
    b.add_argument("--key", help=f"the release signing key (default: ${KEY_ENV})")
    pub = sub.add_parser("publish", help="create the GitHub Release fw-v<version> with fw.bin and stable.json")
    pub.add_argument("--preview", action="store_true", help="a pre-release, which is never the newest firmware release")
    args = parser.parse_args(argv)
    env = env or Env()
    try:
        if args.command == "build":
            build(env, key=args.key)
        else:
            publish(env, preview=args.preview)
    except ReleaseError as e:
        print(f"release_fw.py {args.command}: {e}", file=sys.stderr)
        return 1
    except KeyboardInterrupt:
        print(f"\nrelease_fw.py {args.command}: interrupted", file=sys.stderr)
        return 1
    return 0


if __name__ == "__main__":
    sys.exit(main())
