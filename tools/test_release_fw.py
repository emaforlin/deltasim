#!/usr/bin/env python3
"""Tests for tools/release_fw.py (#126): no network, no AWS, no ESP-IDF.

    python3 -m unittest discover -s tools -p 'test_*.py' -v

git, idf.py, espsecure.py and the bucket are fakes; the repository is a
temporary directory with the real telemetry_protocol.h.
"""

import datetime
import hashlib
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


class FakeBucket:
    def __init__(self, name="deltasim-production-releases-123456789012"):
        self.name = name
        self.objects = {}
        self.puts = []  # keys, in upload order
        self.mangle = None  # a key whose stored bytes differ from what was sent

    def get(self, key):
        return self.objects.get(key)

    def exists(self, key):
        return key in self.objects

    def put(self, key, path, content_type, create_only=False):
        if create_only and key in self.objects:
            raise rf.ReleaseError(f"{key} already exists")
        data = Path(path).read_bytes()
        self.objects[key] = data + b"x" if key == self.mangle else data
        self.puts.append(key)

    def anonymous_url(self, key):
        return f"https://{self.name}.s3.us-east-1.amazonaws.com/{key}"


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
        self.tools = {"idf.py", "espsecure.py"}
        self.buckets = {False: FakeBucket(), True: FakeBucket("deltasim-preview-releases-123456789012")}
        self.anon_status = 403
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

    def bucket(self, preview, profile, name):
        return self.buckets[preview]

    def anonymous_status(self, url):
        return self.anon_status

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
        self.assertEqual(m["path"], "firmware/1.4.0/fw.bin")
        self.assertEqual(m["sha256"], hashlib.sha256(data).hexdigest())
        self.assertEqual(m["size"], 716864)
        self.assertEqual(m["released"], "2026-12-06T12:00:00Z")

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
        self.assertRefused(self.build, "2 release tags")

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
        self.prod = self.env.buckets[False]

    def publish(self, **kw):
        return rf.publish(self.env, **kw)

    def publish_manifest(self, bucket, version):
        bucket.objects[rf.MANIFEST_KEY] = json.dumps({"product": "firmware", "version": version}).encode()
        bucket.objects[rf.firmware_key(version)] = make_image(version)

    def assertNothingUploaded(self):
        self.assertEqual(self.prod.puts, [])
        self.assertEqual(self.env.buckets[True].puts, [])
        self.assertFalse(self.env.ran("git", "push"))

    def test_uploads_fw_bin_before_stable_json(self):
        self.publish_manifest(self.prod, "1.3.2")
        self.publish()
        self.assertEqual(self.prod.puts, ["firmware/1.4.0/fw.bin", "firmware/stable.json"])
        self.assertEqual(self.prod.objects["firmware/1.4.0/fw.bin"], self.p.fw_bin.read_bytes())
        self.assertEqual(self.prod.objects["firmware/stable.json"], self.p.manifest.read_bytes())

    def test_pushes_the_tag_before_uploading(self):
        pushed_before = []
        put = self.prod.put

        def put_and_note(*a, **kw):
            pushed_before.append(bool(self.env.ran("git", "push")))
            put(*a, **kw)

        self.prod.put = put_and_note
        self.publish()
        self.assertEqual(self.env.ran("git", "push"), [["git", "push", "origin", "refs/tags/fw-v1.4.0"]])
        self.assertEqual(pushed_before, [True, True])

    def test_first_release_has_nothing_published(self):
        self.publish()
        self.assertIn("published  none", self.env.shown)

    def test_shows_both_versions_before_asking(self):
        self.publish_manifest(self.prod, "1.3.2")
        self.publish()
        self.assertIn("published  1.3.2", self.env.shown)
        self.assertIn("new        1.4.0", self.env.shown)

    def test_uploads_nothing_without_a_typed_yes(self):
        for answer in ("", "y", "YES", "no", "yes please"):
            self.env.answer = answer
            self.assertRefused(self.publish, "nothing uploaded")
            self.assertNothingUploaded()

    def test_refuses_an_already_published_version(self):
        self.publish_manifest(self.prod, "1.4.0")
        self.assertRefused(self.publish, "1.4.0 is already published")
        self.assertFalse(self.env.asked)
        self.assertNothingUploaded()

    def test_refuses_a_version_not_higher_than_the_published_one(self):
        for published in ("1.4.1", "1.10.0", "2.0.0"):
            self.publish_manifest(self.prod, published)
            self.assertRefused(self.publish, f"not higher than the published {published}")
            self.assertFalse(self.env.asked)
            self.assertNothingUploaded()

    def test_refuses_a_fw_bin_that_does_not_match_stable_json(self):
        data = bytearray(self.p.fw_bin.read_bytes())
        data[-1] ^= 0xFF
        self.p.fw_bin.write_bytes(bytes(data))
        self.assertRefused(self.publish, "does not match stable.json", "sha256")
        self.assertNothingUploaded()

    def test_refuses_a_fw_bin_of_another_size_or_version(self):
        self.p.fw_bin.write_bytes(make_image("1.4.0", size=4096))
        self.assertRefused(self.publish, "does not match stable.json", "size 4096")
        m = json.loads(self.p.manifest.read_text())
        self.p.fw_bin.write_bytes(make_image("1.4.1"))
        m.update(sha256=hashlib.sha256(self.p.fw_bin.read_bytes()).hexdigest())
        self.p.manifest.write_text(json.dumps(m))
        self.assertRefused(self.publish, "does not match stable.json", "version 1.4.1")
        self.assertNothingUploaded()

    def test_checks_the_signature_again(self):
        self.env.signed = False
        self.assertRefused(self.publish, "not signed with the release key")
        self.assertNothingUploaded()

    def test_refuses_without_a_build(self):
        self.p.manifest.unlink()
        self.assertRefused(self.publish, "run tools/release_fw.py build first")
        self.assertNothingUploaded()

    def test_refuses_without_the_local_tag(self):
        self.env.local_tags = set()
        self.assertRefused(self.publish, "no local tag fw-v1.4.0")
        self.assertNothingUploaded()

    def test_fw_bin_is_never_overwritten(self):
        # A fw.bin with other bytes at this version, named by no manifest.
        self.prod.objects["firmware/1.4.0/fw.bin"] = make_image("1.4.0", size=4096)
        self.assertRefused(self.publish, "already exists with other bytes")
        self.assertNothingUploaded()

    def test_finishes_a_publish_that_stopped_before_stable_json(self):
        self.publish_manifest(self.prod, "1.3.2")
        self.prod.objects["firmware/1.4.0/fw.bin"] = self.p.fw_bin.read_bytes()
        self.publish()
        self.assertEqual(self.prod.puts, ["firmware/stable.json"])
        self.assertIn("only stable.json goes up", self.env.shown)

    def test_fails_when_a_file_reads_back_different(self):
        for key in ("firmware/1.4.0/fw.bin", "firmware/stable.json"):
            self.prod.objects.clear()
            self.prod.mangle = key
            self.assertRefused(self.publish, key, "differs from the local file")

    def test_fails_when_the_bucket_serves_fw_bin_to_anyone(self):
        self.env.anon_status = 200
        self.assertRefused(self.publish, "got 200, not 403")

    def test_preview_uploads_to_the_preview_bucket_and_pushes_no_tag(self):
        self.publish(preview=True)
        self.assertEqual(self.env.buckets[True].puts, ["firmware/1.4.0/fw.bin", "firmware/stable.json"])
        self.assertEqual(self.prod.puts, [])
        self.assertFalse(self.env.ran("git", "push"))

    def test_main_exits_1_on_a_refusal(self):
        self.env.answer = "no"
        with redirect_stderr(io.StringIO()) as err:
            self.assertEqual(rf.main(["publish"], env=self.env), 1)
        self.assertIn("release_fw.py publish: not confirmed", err.getvalue())
        self.env.answer = "yes"
        self.assertEqual(rf.main(["publish"], env=self.env), 0)


# ── The AWS CLI ────────────────────────────────────────────────────────────


class S3BucketTests(unittest.TestCase):
    def bucket(self, rc=0, stderr="", body=b""):
        self.calls = []

        def run(cmd, stream=False):
            self.calls.append(cmd)
            if cmd[2] == "get-object" and rc == 0:
                Path(cmd[cmd.index("--key") + 2]).write_bytes(body)
            return subprocess.CompletedProcess(cmd, rc, "", stderr)

        return rf.S3Bucket("deltasim-production-releases-1", "deltasim", run)

    def test_every_call_names_the_profile_and_region(self):
        b = self.bucket(body=b"{}")
        b.get("firmware/stable.json")
        b.exists("firmware/stable.json")
        b.put("firmware/stable.json", "stable.json", "application/json")
        for cmd in self.calls:
            self.assertEqual(cmd[:2], ["aws", "s3api"])
            self.assertEqual(cmd[-4:], ["--profile", "deltasim", "--region", "us-east-1"])
            self.assertIn("deltasim-production-releases-1", cmd)

    def test_get(self):
        self.assertEqual(self.bucket(body=b"abc").get("k"), b"abc")
        self.assertIsNone(self.bucket(255, "An error occurred (NoSuchKey) when calling the GetObject operation").get("k"))
        with self.assertRaises(rf.ReleaseError):
            self.bucket(255, "An error occurred (AccessDenied) when calling the GetObject operation").get("k")

    def test_exists(self):
        self.assertTrue(self.bucket().exists("k"))
        self.assertFalse(self.bucket(255, "An error occurred (404) when calling the HeadObject operation: Not Found").exists("k"))
        with self.assertRaises(rf.ReleaseError):
            self.bucket(255, "An error occurred (403) when calling the HeadObject operation: Forbidden").exists("k")

    def test_fw_bin_is_a_conditional_write(self):
        b = self.bucket()
        b.put("firmware/1.4.0/fw.bin", "fw.bin", "application/octet-stream", create_only=True)
        self.assertEqual(self.calls[0][self.calls[0].index("--if-none-match") + 1], "*")
        b.put("firmware/stable.json", "stable.json", "application/json")
        self.assertNotIn("--if-none-match", self.calls[1])
        with self.assertRaises(rf.ReleaseError) as cm:
            self.bucket(255, "An error occurred (PreconditionFailed) when calling the PutObject operation").put(
                "k", "f", "application/octet-stream", create_only=True
            )
        self.assertIn("never overwritten", str(cm.exception))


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
