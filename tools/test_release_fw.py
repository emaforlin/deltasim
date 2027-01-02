#!/usr/bin/env python3
"""Tests for tools/release_fw.py (#126, #213): no network, no GitHub, no ESP-IDF.

    python3 -m unittest discover -s tools -p 'test_*.py' -v

git, idf.py, espsecure.py, GitHub's releases and the anonymous downloads are fakes; the repository is a
temporary directory with the real telemetry_protocol.h.
"""

import datetime
import hashlib
import http.client
import io
import json
import shutil
import struct
import subprocess
import sys
import tempfile
import unittest
from contextlib import redirect_stderr
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import release_fw as rf  # noqa: E402

REAL_PROTOCOL_H = rf.REPO / "libs" / "protocol" / "telemetry_protocol.h"
RELEASED = datetime.datetime(2026, 12, 6, 12, 0, 0, tzinfo=datetime.timezone.utc)


def make_image(version, layout=2, size=8192):
    """Enough of a signed fw.bin for release_fw.py: magic, esp_app_desc_t, image descriptor."""
    img = bytearray(size)
    img[0] = rf.ESP_IMAGE_MAGIC
    struct.pack_into("<I", img, rf.APP_DESC_OFFSET, rf.APP_DESC_MAGIC)
    raw = version.encode()
    img[rf.APP_DESC_VERSION_OFFSET : rf.APP_DESC_VERSION_OFFSET + len(raw)] = raw
    struct.pack_into("<IB", img, rf.IMAGE_DESC_OFFSET, rf.IMAGE_DESC_MAGIC, layout)
    img[-1] = 0x5A
    return bytes(img)


class FakeReleases:
    """GitHub's releases of the repo, and what an anonymous GET of their files answers."""

    def __init__(self):
        self.repo = rf.GITHUB_REPO
        self.private = False
        self.releases = {}  # tag -> {"isDraft", "isPrerelease", "files": {name: bytes}}
        self.created = []  # (tag, [file names], prerelease), in order
        self.mangle = None  # a file name whose stored bytes differ from what was sent

    def is_private(self):
        return self.private

    def release(self, tag):
        r = self.releases.get(tag)
        return None if r is None else {"tagName": tag, "isDraft": r["isDraft"], "isPrerelease": r["isPrerelease"]}

    def newest_firmware_tag(self):
        return rf.newest_firmware([(tag, r["isDraft"], r["isPrerelease"]) for tag, r in self.releases.items()])

    def create(self, tag, files, prerelease):
        stored = {}
        for f in files:
            data = Path(f).read_bytes()
            stored[Path(f).name] = data + b"x" if Path(f).name == self.mangle else data
        self.releases[tag] = {"isDraft": False, "isPrerelease": prerelease, "files": stored}
        self.created.append((tag, [Path(f).name for f in files], prerelease))

    def add(self, version, prerelease=False, draft=False):
        files = {"fw.bin": make_image(version)}
        self.add_tag(rf.release_tag_of(version), prerelease=prerelease, draft=draft, files=files)

    def add_tag(self, tag, prerelease=False, draft=False, files=None):
        """A release of any tag, another product's too."""
        self.releases[tag] = {"isDraft": draft, "isPrerelease": prerelease, "files": files or {}}

    def anonymous_get(self, url):
        if self.private:
            return 404, b""
        base = rf.RELEASES_URL
        if not url.startswith(base + "download/"):
            return 404, b""
        tag, name = url[len(base + "download/") :].split("/", 1)
        files = self.releases.get(tag, {}).get("files", {})
        return (200, files[name]) if name in files else (404, b"")


class FakeEnv(rf.Env):
    def __init__(self, repo):
        super().__init__(repo)
        self.commands = []
        self.dirty = ""
        self.tags = ["fw-v1.4.0"]
        self.on_main = True
        self.built_version = "1.4.0"
        self.signed = True
        self.local_tags = {"fw-v1.4.0"}
        self.answer = "yes"
        self.asked = False
        self.shown = None
        self.vars = {}
        self.tools = {"idf.py", "espsecure.py", "gh"}
        self.gh = FakeReleases()
        self.gets = []  # anonymous GETs, in order
        self.output = []

    def run(self, cmd, stream=False):
        self.commands.append(list(cmd))

        def done(rc=0, out="", err=""):
            return subprocess.CompletedProcess(cmd, rc, out, err)

        if cmd[:3] == ["git", "status", "--porcelain"]:
            return done(out=self.dirty)
        if cmd[:3] == ["git", "tag", "--points-at"]:
            return done(out="".join(t + "\n" for t in self.tags))
        if cmd[:2] == ["git", "fetch"]:
            return done()
        if cmd[:3] == ["git", "merge-base", "--is-ancestor"]:
            return done(0 if self.on_main else 1)
        if cmd[:2] == ["git", "rev-parse"]:
            return done(0 if cmd[-1].removeprefix("refs/tags/") in self.local_tags else 1)
        if cmd[:2] == ["git", "push"]:
            return done()
        if cmd[0] == "idf.py":
            out = Path(cmd[cmd.index("-B") + 1])
            (out / "fw.bin").write_bytes(make_image(self.built_version))
            return done()
        if cmd[:2] == ["espsecure.py", "verify_signature"]:
            if self.signed:
                return done(out="Signature block 0 is valid (RSA).")
            return done(2, err="A fatal error occurred: Signature is not valid")
        raise AssertionError(f"unexpected command {cmd}")

    def which(self, name):
        return f"/fake/{name}" if name in self.tools else None

    def getenv(self, name):
        return self.vars.get(name)

    def ask(self, prompt):
        self.asked = True
        self.shown = "\n".join(self.output)  # what was on screen when the question came
        return self.answer

    def say(self, text):
        self.output.append(text)

    def now(self):
        return RELEASED

    def releases(self):
        return self.gh

    def anonymous_get(self, url):
        self.gets.append(url)
        return self.gh.anonymous_get(url)

    # ── what the tests look at ──
    def ran(self, *prefix):
        return [c for c in self.commands if c[: len(prefix)] == list(prefix)]


class RepoTestCase(unittest.TestCase):
    def setUp(self):
        self.tmp = Path(tempfile.mkdtemp())
        (self.tmp / "fw").mkdir()
        (self.tmp / "fw" / "sdkconfig.defaults").write_text('CONFIG_IDF_TARGET="esp32s3"\n')
        (self.tmp / "fw" / "release_key.pub.pem").write_text("-----BEGIN PUBLIC KEY-----\n")
        (self.tmp / "libs" / "protocol").mkdir(parents=True)
        shutil.copy(REAL_PROTOCOL_H, self.tmp / "libs" / "protocol")
        self.key = self.tmp / "release_key.pem"
        self.key.write_text("-----BEGIN PRIVATE KEY-----\n")
        self.env = FakeEnv(self.tmp)
        self.p = self.env.paths

    def tearDown(self):
        shutil.rmtree(self.tmp)

    def build(self):
        return rf.build(self.env, key=str(self.key))

    def assertRefused(self, fn, *fragments):
        with self.assertRaises(rf.ReleaseError) as cm:
            fn()
        for fragment in fragments:
            self.assertIn(fragment, str(cm.exception))
        return str(cm.exception)


# ── Versions ───────────────────────────────────────────────────────────────


class VersionTests(unittest.TestCase):
    def test_release_tags(self):
        self.assertEqual(rf.tag_version("fw-v1.4.0"), "1.4.0")
        self.assertEqual(rf.tag_version("fw-v0.0.1"), "0.0.1")
        self.assertEqual(rf.tag_version("fw-v10.20.30"), "10.20.30")
        for tag in ("fw-v1.4", "fw-v1.4.0-rc1", "v1.4.0", "fw-v01.4.0", "fw-v1.4.0.1", "exporter-v1.4.0", "fw-v1.4.x"):
            self.assertIsNone(rf.tag_version(tag), tag)

    def test_order_is_numeric(self):
        self.assertTrue(rf.is_newer("1.10.0", "1.9.0"))
        self.assertTrue(rf.is_newer("2.0.0", "1.99.99"))
        self.assertTrue(rf.is_newer("1.4.1", "1.4.0"))
        self.assertTrue(rf.is_newer("1.5.0", "1.4.9"))

    def test_same_or_lower_is_not_newer(self):
        self.assertFalse(rf.is_newer("1.4.0", "1.4.0"))
        self.assertFalse(rf.is_newer("1.4.0", "1.4.1"))
        self.assertFalse(rf.is_newer("1.9.0", "1.10.0"))
        self.assertFalse(rf.is_newer("0.9.9", "1.0.0"))


    def test_newest_firmware_is_the_highest_published_version(self):
        def rows(*tags):
            return [(tag, False, False) for tag in tags]

        self.assertEqual(rf.newest_firmware(rows("fw-v0.9.0", "fw-v0.10.0", "fw-v0.2.0")), "fw-v0.10.0")
        self.assertEqual(rf.newest_firmware(rows("companion-v9.0.0", "fw-v1.4.0")), "fw-v1.4.0")
        malformed = ("fw-v9", "fw-v9.0", "fw-v09.0.0", "fw-v9.0.0-rc.1", "fw-v9.0.0+x", "v9.0.0", "FW-v9.0.0", "")
        self.assertEqual(rf.newest_firmware(rows(*malformed, "fw-v1.4.0")), "fw-v1.4.0")
        unpublished = [("fw-v3.0.0", True, False), ("fw-v2.0.0", False, True)]
        self.assertEqual(rf.newest_firmware(unpublished + rows("fw-v1.4.0")), "fw-v1.4.0")
        self.assertIsNone(rf.newest_firmware(unpublished + rows("companion-v1.0.0")))
        self.assertIsNone(rf.newest_firmware([]))


# ── The manifest ───────────────────────────────────────────────────────────


class ManifestTests(unittest.TestCase):
    def test_fields(self):
        data = make_image("1.4.0", layout=2, size=716864)
        m = rf.make_manifest(data, "1.4.0", (1, 1), 2, RELEASED)
        self.assertEqual(
            list(m), ["product", "version", "protocol", "layout", "path", "sha256", "size", "released"]
        )
        self.assertEqual(m["product"], "firmware")
        self.assertEqual(m["version"], "1.4.0")
        self.assertEqual(m["protocol"], {"major": 1, "minor": 1})
        self.assertEqual(m["layout"], 2)
        self.assertEqual(m["path"], "fw-v1.4.0/fw.bin")
        self.assertEqual(m["sha256"], hashlib.sha256(data).hexdigest())
        self.assertEqual(m["size"], 716864)
        self.assertEqual(m["released"], "2026-12-06T12:00:00Z")

    def test_urls_are_the_exporters(self):
        # telemetry_exporter/app/update/firmware_manifest.h: kDefaultUpdateBaseUrl, ManifestUrl(), FirmwareUrl().
        self.assertEqual(rf.RELEASES_URL, "https://github.com/emaforlin/deltasim/releases/")
        self.assertEqual(
            rf.manifest_url("1.4.0"), "https://github.com/emaforlin/deltasim/releases/download/fw-v1.4.0/stable.json"
        )
        self.assertEqual(
            rf.download_url(rf.firmware_key("1.4.0")),
            "https://github.com/emaforlin/deltasim/releases/download/fw-v1.4.0/fw.bin",
        )

    def test_released_is_utc(self):
        local = datetime.datetime(2026, 12, 6, 9, 0, 0, tzinfo=datetime.timezone(datetime.timedelta(hours=-3)))
        self.assertEqual(rf.make_manifest(b"", "1.4.0", (1, 1), 2, local)["released"], "2026-12-06T12:00:00Z")

    def test_protocol_comes_from_the_header(self):
        text = REAL_PROTOCOL_H.read_text()
        major, minor = rf.read_protocol(text)
        self.assertIn(f"#define TELEM_PROTOCOL_MAJOR {major} ", text)
        self.assertIn(f"#define TELEM_PROTOCOL_MINOR {minor} ", text)
        self.assertEqual(rf.read_protocol("#define TELEM_PROTOCOL_MAJOR 3\n#define TELEM_PROTOCOL_MINOR 7\n"), (3, 7))
        with self.assertRaises(rf.ReleaseError):
            rf.read_protocol("#define TELEM_PROTOCOL_MAJOR 3\n")

    def test_layout_and_version_come_from_the_image(self):
        self.assertEqual(rf.image_info(make_image("1.4.0", layout=2)), ("1.4.0", 2))
        self.assertEqual(rf.image_info(make_image("2.0.1", layout=7)), ("2.0.1", 7))
        no_desc = bytearray(make_image("1.4.0"))
        no_desc[rf.IMAGE_DESC_OFFSET] ^= 0xFF
        with self.assertRaises(rf.ReleaseError):
            rf.image_info(bytes(no_desc))
        with self.assertRaises(rf.ReleaseError):
            rf.image_info(b"\x00" * 4096)


# ── build ──────────────────────────────────────────────────────────────────


class BuildTests(RepoTestCase):
    def test_writes_fw_bin_and_its_manifest(self):
        self.build()
        data = self.p.fw_bin.read_bytes()
        m = json.loads(self.p.manifest.read_text())
        self.assertEqual(m["version"], "1.4.0")
        self.assertEqual(m["sha256"], hashlib.sha256(data).hexdigest())
        self.assertEqual(m["size"], len(data))
        self.assertEqual(m["layout"], 2)
        self.assertEqual(m["protocol"], dict(zip(("major", "minor"), rf.read_protocol(REAL_PROTOCOL_H.read_text()))))
        self.assertEqual(m["released"], "2026-12-06T12:00:00Z")

    def test_builds_from_scratch_with_its_own_sdkconfig(self):
        self.p.out.mkdir(parents=True)
        (self.p.out / "stale.o").write_text("from an earlier build")
        (self.tmp / "fw" / "sdkconfig").write_text("CONFIG_PARTITION_TABLE_OFFSET=0x8000\n")
        self.build()
        self.assertFalse((self.p.out / "stale.o").exists())
        (idf,) = self.env.ran("idf.py")
        defines = [idf[i + 1] for i, a in enumerate(idf) if a == "-D"]
        self.assertEqual(idf[idf.index("-B") + 1], str(self.p.out))
        self.assertIn(f"SDKCONFIG={self.p.out / 'sdkconfig'}", defines)
        self.assertEqual(self.p.release_defaults, self.tmp / "fw" / "sdkconfig.release")
        self.assertIn(f"SDKCONFIG_DEFAULTS={self.p.defaults};{self.p.release_defaults};{self.p.overlay}", defines)
        paths = {Path(x) for arg in idf for part in arg.split("=", 1)[-1:] for x in part.split(";")}
        self.assertNotIn(self.tmp / "fw" / "build", paths)
        self.assertNotIn(self.tmp / "fw" / "sdkconfig", paths)
        self.assertFalse(any(self.tmp / "fw" / "build" in q.parents for q in paths))

    def test_signs_with_the_release_key(self):
        self.build()
        self.assertEqual(self.p.overlay.read_text(), f'CONFIG_SECURE_BOOT_SIGNING_KEY="{self.key.resolve()}"\n')
        self.env.vars[rf.KEY_ENV] = str(self.key)
        rf.build(self.env)  # from the environment too

    def test_checks_the_signature_against_the_committed_public_key(self):
        self.build()
        (verify,) = self.env.ran("espsecure.py", "verify_signature")
        self.assertEqual(verify[2:], ["--version", "2", "--keyfile", str(self.p.pubkey), str(self.p.fw_bin)])

    def test_refuses_a_dirty_tree(self):
        self.env.dirty = " M fw/main/main.c\n?? notes.txt\n"
        self.assertRefused(self.build, "uncommitted changes", "fw/main/main.c", "notes.txt")
        self.assertFalse(self.env.ran("idf.py"))

    def test_refuses_a_head_without_a_release_tag(self):
        self.env.tags = []
        self.assertRefused(self.build, "HEAD has no release tag")
        self.env.tags = ["fw-v1.4", "some-other-tag"]
        self.assertRefused(self.build, "HEAD has no release tag", "fw-v1.4 is not")
        self.assertFalse(self.env.ran("idf.py"))

    def test_refuses_two_release_tags(self):
        self.env.tags = ["fw-v1.4.0", "fw-v1.4.1"]
        self.assertRefused(self.build, "2 release tags", "git tag -d")

    def test_refuses_a_head_outside_origin_main(self):
        self.env.on_main = False
        self.assertRefused(self.build, "not on origin/main")
        self.assertTrue(self.env.ran("git", "fetch"))
        self.assertFalse(self.env.ran("idf.py"))

    def test_refuses_an_image_not_signed_with_the_release_key(self):
        self.env.signed = False
        msg = self.assertRefused(self.build, "not signed with the release key", "fw/release_key.pub.pem")
        self.assertIn("Signature is not valid", msg)
        self.assertFalse(self.p.manifest.exists())

    def test_refuses_an_image_with_another_version(self):
        self.env.built_version = "0.0.0-9339e5f-dirty"
        self.assertRefused(self.build, "0.0.0-9339e5f-dirty", "fw-v1.4.0")
        self.assertFalse(self.p.manifest.exists())

    def test_refuses_without_a_key_or_public_key_or_idf(self):
        self.assertRefused(lambda: rf.build(self.env), "no release key", rf.KEY_ENV)
        self.assertRefused(lambda: rf.build(self.env, key=str(self.tmp / "missing.pem")), "does not exist")
        self.env.tools = set()
        self.assertRefused(self.build, "export.sh")
        self.env.tools = {"idf.py", "espsecure.py"}
        self.p.pubkey.unlink()
        self.assertRefused(self.build, "release_key.pub.pem is missing", "extract_public_key")


# ── publish ────────────────────────────────────────────────────────────────


class PublishTests(RepoTestCase):
    def setUp(self):
        super().setUp()
        self.build()
        self.env.commands.clear()
        self.env.output.clear()
        self.gh = self.env.gh

    def publish(self, **kw):
        return rf.publish(self.env, **kw)

    def assertNothingPublished(self):
        self.assertEqual(self.gh.created, [])
        self.assertFalse(self.env.ran("git", "push"))

    def test_creates_a_release_with_fw_bin_and_stable_json(self):
        self.gh.add("1.3.2")
        self.publish()
        self.assertEqual(self.gh.created, [("fw-v1.4.0", ["fw.bin", "stable.json"], False)])
        files = self.gh.releases["fw-v1.4.0"]["files"]
        self.assertEqual(files["fw.bin"], self.p.fw_bin.read_bytes())
        self.assertEqual(files["stable.json"], self.p.manifest.read_bytes())
        self.assertEqual(self.gh.newest_firmware_tag(), "fw-v1.4.0")

    def test_the_manifest_names_the_releases_own_fw_bin(self):
        self.publish()
        m = json.loads(self.gh.releases["fw-v1.4.0"]["files"]["stable.json"])
        self.assertEqual(m["path"], "fw-v1.4.0/fw.bin")

    def test_pushes_the_tag_before_creating_the_release(self):
        pushed_before = []
        create = self.gh.create

        def create_and_note(*a, **kw):
            pushed_before.append(bool(self.env.ran("git", "push")))
            create(*a, **kw)

        self.gh.create = create_and_note
        self.publish()
        self.assertEqual(self.env.ran("git", "push"), [["git", "push", "origin", "refs/tags/fw-v1.4.0"]])
        self.assertEqual(pushed_before, [True])

    def test_reads_both_files_back_where_the_exporter_does(self):
        self.publish()
        self.assertEqual(
            self.env.gets,
            [
                rf.RELEASES_URL + "download/fw-v1.4.0/fw.bin",
                rf.RELEASES_URL + "download/fw-v1.4.0/stable.json",
            ],
        )

    def test_first_release_has_nothing_published(self):
        self.publish()
        self.assertIn("newest     none", self.env.shown)

    def test_shows_both_versions_before_asking(self):
        self.gh.add("1.3.2")
        self.publish()
        self.assertIn("newest     1.3.2", self.env.shown)
        self.assertIn("new        1.4.0", self.env.shown)
        self.assertIn("becomes the newest firmware", self.env.shown)

    def test_publishes_nothing_without_a_typed_yes(self):
        for answer in ("", "y", "YES", "no", "yes please"):
            self.env.answer = answer
            self.assertRefused(self.publish, "nothing published")
            self.assertNothingPublished()

    def test_refuses_a_private_repo(self):
        self.gh.private = True
        self.assertRefused(self.publish, "is private", "Make it public first")
        self.assertFalse(self.env.asked)
        self.assertNothingPublished()

    def test_refuses_a_draft_left_by_a_publish_that_stopped(self):
        self.gh.add("1.4.0", draft=True)
        self.assertRefused(self.publish, "fw-v1.4.0 is a draft release", "delete it on GitHub")
        self.assertFalse(self.env.asked)
        self.assertNothingPublished()

    def test_a_preview_uses_its_version(self):
        self.gh.add("1.4.0", prerelease=True)
        self.assertRefused(self.publish, "already a pre-release", "git tag -d fw-v1.4.0", "next version")
        self.assertFalse(self.env.asked)
        self.assertNothingPublished()

    def test_a_release_cannot_become_a_preview(self):
        self.gh.add("1.4.0")
        self.assertRefused(lambda: self.publish(preview=True), "already a release", "cannot become a preview")
        self.assertNothingPublished()

    def test_publishing_again_repeats_only_the_read_back(self):
        self.publish()
        self.gh.created.clear()
        self.env.commands.clear()
        self.env.gets.clear()
        self.env.asked = False
        self.publish()
        self.assertNothingPublished()
        self.assertFalse(self.env.asked)
        self.assertEqual(len(self.env.gets), 2)
        self.assertIn("nothing is published", "\n".join(self.env.output))

    def test_publishing_again_succeeds_once_a_higher_release_is_out(self):
        self.publish()
        self.gh.add("1.5.0")
        self.env.output.clear()
        self.publish()
        self.assertIn("both files read back equal", "\n".join(self.env.output))

    def test_publishing_again_refuses_a_release_with_other_files(self):
        self.gh.add("1.4.0")
        self.gh.releases["fw-v1.4.0"]["files"]["fw.bin"] = make_image("1.4.0", size=4096)  # another image
        self.assertRefused(self.publish, "fw-v1.4.0 is published, but", "other files", "higher version")
        self.assertNothingPublished()

    def test_refuses_a_version_not_higher_than_the_newest_firmware_release(self):
        for newest in ("1.4.1", "1.10.0", "2.0.0"):
            self.gh.add(newest)
            self.assertRefused(self.publish, f"not higher than the newest firmware release {newest}")
            self.assertFalse(self.env.asked)
            self.assertNothingPublished()

    def test_a_higher_pre_release_does_not_block_a_release(self):
        self.gh.add("1.3.2")
        self.gh.add("1.5.0", prerelease=True)
        self.publish()
        self.assertEqual(self.gh.newest_firmware_tag(), "fw-v1.4.0")

    def test_a_companion_release_does_not_block_a_firmware_release(self):
        self.gh.add("1.3.2")
        self.gh.add_tag("companion-v2.0.0")
        self.publish()
        self.assertIn("newest     1.3.2", self.env.shown)
        self.assertEqual(self.gh.created, [("fw-v1.4.0", ["fw.bin", "stable.json"], False)])

    def test_fails_when_the_list_does_not_show_the_new_release(self):
        self.gh.add("1.3.2")
        for listed in ("fw-v1.3.2", None):
            self.gh.releases.pop("fw-v1.4.0", None)
            self.gh.newest_firmware_tag = lambda: listed
            self.assertRefused(
                self.publish, "fw-v1.4.0 is published, but", f"GitHub lists is {listed or 'none'}", "publish again"
            )

    def test_fails_when_the_releases_cannot_be_listed_after_the_release_is_created(self):
        listing = self.gh.newest_firmware_tag

        def fail_once_created():
            if self.gh.created:
                raise rf.ReleaseError("cannot list the releases of emaforlin/deltasim: HTTP 502")
            return listing()

        self.gh.newest_firmware_tag = fail_once_created
        self.assertRefused(self.publish, "fw-v1.4.0 is published, but", "cannot list", "publish again")

    def test_a_previews_read_back_does_not_list_the_releases(self):
        listing = self.gh.newest_firmware_tag

        def only_before_creating():
            self.assertEqual(self.gh.created, [])
            return listing()

        self.gh.newest_firmware_tag = only_before_creating
        self.publish(preview=True)

    def test_refuses_a_fw_bin_that_does_not_match_stable_json(self):
        data = bytearray(self.p.fw_bin.read_bytes())
        data[-1] ^= 0xFF
        self.p.fw_bin.write_bytes(bytes(data))
        self.assertRefused(self.publish, "does not match stable.json", "sha256")
        self.assertNothingPublished()

    def test_refuses_a_fw_bin_of_another_size_or_version(self):
        self.p.fw_bin.write_bytes(make_image("1.4.0", size=4096))
        self.assertRefused(self.publish, "does not match stable.json", "size 4096")
        m = json.loads(self.p.manifest.read_text())
        self.p.fw_bin.write_bytes(make_image("1.4.1"))
        m.update(sha256=hashlib.sha256(self.p.fw_bin.read_bytes()).hexdigest())
        self.p.manifest.write_text(json.dumps(m))
        self.assertRefused(self.publish, "does not match stable.json", "version 1.4.1")
        self.assertNothingPublished()

    def test_refuses_a_manifest_with_the_old_bucket_path(self):
        m = json.loads(self.p.manifest.read_text())
        m["path"] = "firmware/1.4.0/fw.bin"
        self.p.manifest.write_text(json.dumps(m))
        self.assertRefused(self.publish, "'firmware/1.4.0/fw.bin'", "'fw-v1.4.0/fw.bin'")
        self.assertNothingPublished()

    def test_checks_the_signature_again(self):
        self.env.signed = False
        self.assertRefused(self.publish, "not signed with the release key")
        self.assertNothingPublished()

    def test_refuses_without_a_build(self):
        self.p.manifest.unlink()
        self.assertRefused(self.publish, "run tools/release_fw.py build first")
        self.assertNothingPublished()

    def test_refuses_without_the_local_tag(self):
        self.env.local_tags = set()
        self.assertRefused(self.publish, "no local tag fw-v1.4.0")
        self.assertNothingPublished()

    def test_refuses_without_gh(self):
        self.env.tools = {"idf.py", "espsecure.py"}
        self.assertRefused(self.publish, "gh not found", "gh auth login")
        self.assertNothingPublished()

    def test_fails_when_a_file_reads_back_different(self):
        for name in ("fw.bin", "stable.json"):
            self.gh.releases.clear()
            self.gh.mangle = name
            self.assertRefused(self.publish, "fw-v1.4.0 is published, but", f"fw-v1.4.0/{name}", "differs from the local file")

    def test_fails_when_a_file_is_not_served_to_anyone(self):
        get = self.gh.anonymous_get
        self.gh.anonymous_get = lambda url: (404, b"") if url.endswith("fw.bin") else get(url)
        self.assertRefused(
            self.publish, "fw-v1.4.0 is published, but", "download/fw-v1.4.0/fw.bin", "got 404, not 200", "run publish again"
        )

    def test_a_download_cut_after_the_release_can_be_checked_again(self):
        get = self.gh.anonymous_get

        def cut(url):
            raise rf.ReleaseError(f"cannot read {url}: IncompleteRead(100 bytes read, 8092 more expected)")

        self.gh.anonymous_get = cut
        self.assertRefused(self.publish, "fw-v1.4.0 is published, but", "IncompleteRead", "publish again")
        self.assertEqual(self.gh.newest_firmware_tag(), "fw-v1.4.0")
        # The second run publishes nothing and only reads back.
        self.gh.anonymous_get = get
        self.gh.created.clear()
        self.env.commands.clear()
        self.publish()
        self.assertNothingPublished()

    def test_preview_is_a_pre_release_that_is_never_the_newest_firmware(self):
        self.gh.add("1.3.2")
        self.publish(preview=True)
        self.assertEqual(self.gh.created, [("fw-v1.4.0", ["fw.bin", "stable.json"], True)])
        self.assertEqual(self.gh.newest_firmware_tag(), "fw-v1.3.2")
        self.assertIn("a pre-release: exporters keep offering 1.3.2", self.env.shown)
        # A pre-release needs its tag on GitHub too.
        self.assertEqual(self.env.ran("git", "push"), [["git", "push", "origin", "refs/tags/fw-v1.4.0"]])

    def test_a_first_preview_leaves_exporters_with_nothing(self):
        self.publish(preview=True)
        self.assertIn("a pre-release: exporters offer nothing", self.env.shown)

    def test_main_exits_1_on_a_refusal(self):
        self.env.answer = "no"
        with redirect_stderr(io.StringIO()) as err:
            self.assertEqual(rf.main(["publish"], env=self.env), 1)
        self.assertIn("release_fw.py publish: not confirmed", err.getvalue())
        self.env.answer = "yes"
        self.assertEqual(rf.main(["publish"], env=self.env), 0)

    def test_main_has_no_aws_options(self):
        for argv in (["publish", "--bucket", "b"], ["publish", "--profile", "p"]):
            with redirect_stderr(io.StringIO()), self.assertRaises(SystemExit):
                rf.main(argv, env=self.env)


# ── The anonymous read-back ────────────────────────────────────────────────


class AnonymousGetTests(unittest.TestCase):
    URL = rf.RELEASES_URL + "download/fw-v1.4.0/fw.bin"

    def get_with(self, read):
        class Response:
            status = 200

            def __enter__(self):
                return self

            def __exit__(self, *exc):
                return False

            def read(self):
                return read()

        real = rf.urllib.request.urlopen
        rf.urllib.request.urlopen = lambda *a, **kw: Response()
        try:
            return rf.Env().anonymous_get(self.URL)
        finally:
            rf.urllib.request.urlopen = real

    def test_returns_the_body(self):
        self.assertEqual(self.get_with(lambda: b"abc"), (200, b"abc"))

    def test_a_cut_download_is_a_refusal_not_a_traceback(self):
        def incomplete():
            raise http.client.IncompleteRead(b"x" * 100, 8092)

        def reset():
            raise ConnectionResetError(104, "Connection reset by peer")

        def timeout():
            raise TimeoutError("timed out")

        for read, fragment in ((incomplete, "IncompleteRead"), (reset, "Connection reset"), (timeout, "timed out")):
            with self.assertRaises(rf.ReleaseError) as cm:
                self.get_with(read)
            self.assertIn(self.URL, str(cm.exception))
            self.assertIn(fragment, str(cm.exception))


# ── GitHub's CLI ───────────────────────────────────────────────────────────


class GitHubReleasesTests(unittest.TestCase):
    def releases(self, rc=0, stdout="", stderr=""):
        self.calls = []

        def run(cmd, stream=False):
            self.calls.append(cmd)
            return subprocess.CompletedProcess(cmd, rc, stdout, stderr)

        return rf.GitHubReleases("emaforlin/deltasim", run)

    def create(self, prerelease):
        self.releases().create("fw-v1.4.0", ["fw/build-release/fw.bin", "fw/build-release/stable.json"], prerelease)
        (cmd,) = self.calls
        return cmd

    def test_create_attaches_both_files_to_the_pushed_tag(self):
        cmd = self.create(prerelease=False)
        self.assertEqual(
            cmd[:6], ["gh", "release", "create", "fw-v1.4.0", "fw/build-release/fw.bin", "fw/build-release/stable.json"]
        )
        self.assertEqual(cmd[cmd.index("--repo") + 1], "emaforlin/deltasim")
        self.assertIn("--verify-tag", cmd)  # gh never makes the tag from the default branch
        self.assertEqual(cmd[cmd.index("--title") + 1], "Firmware 1.4.0")

    def test_the_notes_link_the_source_and_the_licence_files_at_the_tag(self):
        for prerelease in (False, True):
            cmd = self.create(prerelease)
            notes = cmd[cmd.index("--notes") + 1]
            self.assertIn("Firmware 1.4.0", notes)
            self.assertIn("https://github.com/emaforlin/deltasim/tree/fw-v1.4.0", notes)
            for name in ("LICENSE", "LICENSING.md", "THIRD_PARTY_NOTICES.md"):
                self.assertIn(f"(https://github.com/emaforlin/deltasim/blob/fw-v1.4.0/{name})", notes)
                self.assertTrue((rf.REPO / name).is_file(), name)

    def test_create_a_release_without_prerelease(self):
        cmd = self.create(prerelease=False)
        self.assertNotIn("--prerelease", cmd)
        self.assertIn("--latest", cmd)

    def test_create_a_preview_with_prerelease(self):
        cmd = self.create(prerelease=True)
        self.assertIn("--prerelease", cmd)
        self.assertNotIn("--latest", cmd)
        self.assertEqual(cmd[cmd.index("--title") + 1], "Firmware 1.4.0 (preview)")

    def test_a_failed_create_is_a_refusal(self):
        b = self.releases(1, stderr="HTTP 422: Validation Failed")
        with self.assertRaises(rf.ReleaseError) as cm:
            b.create("fw-v1.4.0", ["fw.bin"], False)
        self.assertIn("422", str(cm.exception))
        self.assertIn("draft", str(cm.exception))

    def test_private(self):
        self.assertTrue(self.releases(stdout="true\n").is_private())
        self.assertFalse(self.releases(stdout="false\n").is_private())
        self.assertEqual(self.calls[0], ["gh", "api", "repos/emaforlin/deltasim", "--jq", ".private"])
        with self.assertRaises(rf.ReleaseError):
            self.releases(1, stderr="gh: Not Found (HTTP 404)").is_private()

    def test_release(self):
        found = self.releases(stdout='{"tagName": "fw-v1.4.0", "isDraft": false, "isPrerelease": true}')
        self.assertEqual(found.release("fw-v1.4.0")["isPrerelease"], True)
        self.assertIsNone(self.releases(1, stderr="release not found").release("fw-v1.4.0"))
        with self.assertRaises(rf.ReleaseError):
            self.releases(1, stderr="HTTP 401: Bad credentials").release("fw-v1.4.0")

    def test_newest_firmware_tag(self):
        rows = [
            "companion-v9.0.0\tfalse\tfalse",
            "fw-v2.0.0\ttrue\tfalse",
            "fw-v1.5.0\tfalse\ttrue",
            "fw-v1.3.2\tfalse\tfalse",
        ]
        self.assertEqual(self.releases(stdout="\n".join(rows) + "\n").newest_firmware_tag(), "fw-v1.3.2")
        command = [
            "gh", "api", "--paginate", "repos/emaforlin/deltasim/releases?per_page=100",
            "--jq", ".[] | [.tag_name, .draft, .prerelease] | @tsv",
        ]
        self.assertEqual(self.calls, [command])
        self.assertIsNone(self.releases(stdout="").newest_firmware_tag())
        with self.assertRaises(rf.ReleaseError):
            self.releases(stdout="fw-v1.3.2\n").newest_firmware_tag()
        with self.assertRaises(rf.ReleaseError) as cm:
            self.releases(1, stderr="HTTP 401: Bad credentials").newest_firmware_tag()
        self.assertIn("401", str(cm.exception))

    def test_no_aws(self):
        text = (rf.REPO / "tools" / "release_fw.py").read_text()
        self.assertNotIn('"aws"', text)
        self.assertNotIn("s3api", text)


class ProfileTests(unittest.TestCase):
    """The real config files (#211): only the release profile signs."""

    def setUp(self):
        self.p = rf.Paths(rf.REPO)

    def test_the_default_profile_sets_no_security_option(self):
        lines = self.p.defaults.read_text().splitlines()
        self.assertEqual([x for x in lines if x.startswith("CONFIG_SECURE_")], [])

    def test_the_release_profile_signs_updates_without_secure_boot(self):
        lines = self.p.release_defaults.read_text().splitlines()
        self.assertEqual(
            [x for x in lines if x.startswith("CONFIG_")],
            [
                "CONFIG_SECURE_SIGNED_APPS_NO_SECURE_BOOT=y",
                "CONFIG_SECURE_SIGNED_APPS_RSA_SCHEME=y",
                "CONFIG_SECURE_SIGNED_ON_UPDATE_NO_SECURE_BOOT=y",
            ],
        )


if __name__ == "__main__":
    unittest.main()
