#!/usr/bin/env python3
"""Build, sign and publish a firmware release from this machine (#126).

    git tag fw-v1.4.0
    tools/release_fw.py build --key <release key>     # fw/build-release/fw.bin and stable.json
    tools/xfer_send.py --port /dev/ttyUSB0 fw/build-release/fw.bin   # try it on your dash
    tools/release_fw.py publish [--preview]           # uploads those two files

Run it with ESP-IDF's export.sh sourced. Building and publishing are separate
steps, so the bytes tried on a dash are the bytes users get. How to set up the
release key and the AWS profile, and what to do about a bad release:
docs/guides/publishing-firmware.md.

build refuses a dirty tree, a HEAD without a fw-v<major>.<minor>.<patch> tag and
a HEAD outside origin/main. It builds the release profile, fw/sdkconfig.defaults
plus fw/sdkconfig.release, from scratch in fw/build-release with its own
sdkconfig, signed with the release key (--key, or DELTASIM_RELEASE_KEY), checks the image's version against the tag and its signature against
fw/release_key.pub.pem, and writes the manifest next to it.

publish rebuilds nothing. It checks fw.bin against stable.json and the release
key again, refuses a version that is already uploaded or not higher than the
published one, and asks for a typed `yes`. Then it pushes the tag, uploads
fw.bin and, last, stable.json, so the manifest never names a missing file, and
reads both back. --preview uploads to the preview bucket and pushes no tag.

Python standard library only. tools/test_release_fw.py tests it without the
network, AWS or ESP-IDF.
"""

import argparse
import datetime
import hashlib
import json
import os
import re
import shutil
import struct
import subprocess
import sys
import tempfile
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

# ── The bucket (e22labs/deltasim-web infra/modules/environment/data.tf) ──
REGION = "us-east-1"
DEFAULT_PROFILE = "deltasim"  # deltasim-web infra/README.md, "First setup"
MANIFEST_KEY = "firmware/stable.json"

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


def firmware_key(version):
    return f"firmware/{version}/fw.bin"


def make_manifest(data, version, protocol, layout, released):
    """firmware/stable.json, in the field order of the issue."""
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


class S3Bucket:
    """The releases bucket, through the AWS CLI and the owner's own profile."""

    def __init__(self, name, profile, run):
        self.name = name
        self.profile = profile
        self.run = run

    def _s3api(self, op, *args):
        cmd = ["aws", "s3api", op, "--bucket", self.name, *args, "--profile", self.profile, "--region", REGION]
        return self.run(cmd)

    def get(self, key):
        """The object's bytes, or None if there is none."""
        with tempfile.TemporaryDirectory() as tmp:
            dest = Path(tmp) / "object"
            r = self._s3api("get-object", "--key", key, str(dest))
            if r.returncode != 0:
                if "NoSuchKey" in r.stderr:
                    return None
                raise ReleaseError(f"cannot read s3://{self.name}/{key}: {r.stderr.strip()}")
            return dest.read_bytes()

    def exists(self, key):
        r = self._s3api("head-object", "--key", key)
        if r.returncode == 0:
            return True
        if "(404)" in r.stderr or "Not Found" in r.stderr:
            return False
        raise ReleaseError(f"cannot check s3://{self.name}/{key}: {r.stderr.strip()}")

    def put(self, key, path, content_type, create_only=False):
        """create_only: S3 refuses the write if the key exists (a conditional write)."""
        args = ["--key", key, "--body", str(path), "--content-type", content_type]
        if create_only:
            args += ["--if-none-match", "*"]
        r = self._s3api("put-object", *args)
        if r.returncode != 0:
            if "PreconditionFailed" in r.stderr:
                raise ReleaseError(f"s3://{self.name}/{key} already exists: published files are never overwritten")
            raise ReleaseError(f"cannot upload s3://{self.name}/{key}: {r.stderr.strip()}")

    def anonymous_url(self, key):
        return f"https://{self.name}.s3.{REGION}.amazonaws.com/{key}"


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

    def bucket(self, preview, profile, name):
        if name is None:
            r = self.run(["aws", "sts", "get-caller-identity", "--query", "Account", "--output", "text", "--profile", profile])
            if r.returncode != 0:
                raise ReleaseError(f"AWS profile {profile!r} has no session: {r.stderr.strip()}")
            name = f"deltasim-{'preview' if preview else 'production'}-releases-{r.stdout.strip()}"
        return S3Bucket(name, profile, self.run)

    def anonymous_status(self, url):
        """The HTTP status of a GET with no credentials."""
        try:
            with urllib.request.urlopen(urllib.request.Request(url, method="GET"), timeout=15) as resp:
                return resp.status
        except urllib.error.HTTPError as e:
            return e.code
        except urllib.error.URLError as e:
            raise ReleaseError(f"cannot reach {url}: {e.reason}") from None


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
        raise ReleaseError(f"HEAD has {len(good)} release tags ({', '.join(good)}): keep one")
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


def publish(env, preview=False, profile=DEFAULT_PROFILE, bucket_name=None):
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
    tag = f"fw-v{version}"
    if env.run(["git", "rev-parse", "--quiet", "--verify", f"refs/tags/{tag}"]).returncode != 0:
        raise ReleaseError(f"no local tag {tag}: build and publish from the same clone")

    bucket = env.bucket(preview, profile, bucket_name)
    fw_key = firmware_key(version)
    published_raw = bucket.get(MANIFEST_KEY)
    published = None
    if published_raw is not None:
        try:
            published = json.loads(published_raw)["version"]
        except (ValueError, KeyError, TypeError):
            raise ReleaseError(f"s3://{bucket.name}/{MANIFEST_KEY} has no version: fix it by hand first") from None
        if parse_version(published) is None:
            raise ReleaseError(f"s3://{bucket.name}/{MANIFEST_KEY} has version {published!r}: fix it by hand first")
    if published == version:
        raise ReleaseError(f"{version} is already published in s3://{bucket.name}: tag and build a higher version")
    if published is not None and not is_newer(version, published):
        raise ReleaseError(f"{version} is not higher than the published {published}")
    # A fw.bin that no manifest names yet is left by a publish that stopped before
    # stable.json. The same bytes finish that publish; other bytes are refused, since
    # published files are never overwritten.
    resume = bucket.exists(fw_key)
    if resume and bucket.get(fw_key) != data:
        raise ReleaseError(
            f"s3://{bucket.name}/{fw_key} already exists with other bytes: tag and build a higher version"
        )

    summary = [
        f"bucket     s3://{bucket.name}{' (preview)' if preview else ''}",
        f"published  {published or 'none'}",
        f"new        {version}, {manifest['size']} bytes, sha256 {manifest['sha256']}",
        "tag        not pushed (preview)" if preview else f"tag        {tag} is pushed to origin",
    ]
    if resume:
        summary.append("fw.bin     already uploaded by a publish that stopped before stable.json; only stable.json goes up")
    env.say("\n".join(summary))
    if env.ask("Type yes to publish: ").strip() != "yes":
        raise ReleaseError("not confirmed: nothing uploaded")

    if not preview:
        git(env, "push", "origin", f"refs/tags/{tag}")
    if not resume:
        bucket.put(fw_key, p.fw_bin, "application/octet-stream", create_only=True)
    bucket.put(MANIFEST_KEY, p.manifest, "application/json")

    for key, local in ((fw_key, data), (MANIFEST_KEY, manifest_raw)):
        remote = bucket.get(key)
        if remote != local:
            raise ReleaseError(f"s3://{bucket.name}/{key} differs from the local file after the upload")
    status = env.anonymous_status(bucket.anonymous_url(fw_key))
    if status != 403:
        raise ReleaseError(f"an anonymous GET of {fw_key} got {status}, not 403: the bucket is not private")
    env.say(f"published {version} to s3://{bucket.name}; both files read back equal, anonymous access is refused")


# ── Command line ───────────────────────────────────────────────────────────


def main(argv=None, env=None):
    parser = argparse.ArgumentParser(description=__doc__.split("\n\n", 1)[0])
    sub = parser.add_subparsers(dest="command", required=True)
    b = sub.add_parser("build", help="build and sign fw/build-release/fw.bin and write stable.json")
    b.add_argument("--key", help=f"the release signing key (default: ${KEY_ENV})")
    pub = sub.add_parser("publish", help="upload fw.bin and stable.json to the releases bucket")
    pub.add_argument("--preview", action="store_true", help="upload to the preview bucket and push no tag")
    pub.add_argument(
        "--profile",
        default=os.environ.get("AWS_PROFILE") or DEFAULT_PROFILE,
        help=f"AWS CLI profile (default: $AWS_PROFILE, else {DEFAULT_PROFILE})",
    )
    pub.add_argument("--bucket", help="bucket name, instead of deltasim-<env>-releases-<account>")
    args = parser.parse_args(argv)
    env = env or Env()
    try:
        if args.command == "build":
            build(env, key=args.key)
        else:
            publish(env, preview=args.preview, profile=args.profile, bucket_name=args.bucket)
    except ReleaseError as e:
        print(f"release_fw.py {args.command}: {e}", file=sys.stderr)
        return 1
    except KeyboardInterrupt:
        print(f"\nrelease_fw.py {args.command}: interrupted", file=sys.stderr)
        return 1
    return 0


if __name__ == "__main__":
    sys.exit(main())
