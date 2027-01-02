# Publishing a firmware version

How the owner publishes a firmware version for users, by hand, from the development
machine (#126). A firmware version is a GitHub Release of `emaforlin/deltasim`,
tagged `fw-v<version>`, with `fw.bin` and `stable.json` attached (#213). Not every
release of the repo is firmware: other products have their own tag prefix, and the
exporter reads only `fw-v*` (#227). Nothing runs in CI: the release key never leaves this machine, and the
firmware job's builds are signed with a throwaway key that no dash in the field
accepts. The exporter is not published this way.

## The four commands

From the root of a clone on `main`, with ESP-IDF sourced (`. $HOME/esp/esp-idf/export.sh`):

```bash
git tag fw-v1.4.0
tools/release_fw.py build        # fw/build-release/fw.bin and stable.json
tools/xfer_send.py --port /dev/ttyUSB0 fw/build-release/fw.bin   # try it on your dash
tools/release_fw.py publish      # a GitHub Release with those two files
```

Building and publishing are separate steps, so the bytes tried on a dash are the bytes
users get. `publish` rebuilds nothing.

## One-time setup

### The release key

A dash on a release only takes updates signed with the key of the image it runs
([firmware-update.md](../architecture/firmware-update.md#signed-images-and-keys)). One
release signed with another key is rejected by every user's dash, and a lost key means a
cable flash for each of them.

1. **Generate it once**, outside every clone of the repository:

   ```bash
   espsecure.py generate_signing_key --version 2 --scheme rsa3072 <dir>/release_key.pem
   ```

2. **Back it up off the machine**, for example in a password manager or on an encrypted
   USB drive kept apart from the computer. There is no other copy, and no way to make a
   new one that dashes already in the field accept. The exporters already installed do
   not accept another key either, and they do not update themselves.

3. **Point the script at it.** `build` takes `--key <file>`, or `DELTASIM_RELEASE_KEY`
   from the environment (for example in `~/.profile`).

4. **Commit its public half** as `fw/release_key.pub.pem`, through a pull request.
   `build` and `publish` check every image against it, and refuse to run without it:

   ```bash
   espsecure.py extract_public_key --version 2 --keyfile <dir>/release_key.pem fw/release_key.pub.pem
   ```

### Your dash

A dash on an ordinary build takes the release over XFER, but does not check its
signature. To try what users will get, the dash must already run a release. Move it once
by cable, from a release build:

```bash
idf.py -C fw -B fw/build-release -p /dev/ttyUSB0 flash
```

From then on it only takes updates signed with the release key, so `fw/build/fw.bin`
from an ordinary build no longer goes over XFER. A cable flash of an ordinary build
moves it back. The bench board stays on an unsigned build: the agents update it over XFER.

### GitHub's CLI

`publish` creates the release with [GitHub's CLI](https://cli.github.com/), signed in as
an account that can push to `emaforlin/deltasim`:

```bash
gh auth login
```

The repository must be public: the exporter downloads with no login, and a private
repo's release files need one, so `publish` refuses a private repo before it pushes
anything.

## `build`

```bash
tools/release_fw.py build [--key <release key>]
```

It refuses, each with its own message:

- a tree with uncommitted or untracked changes;
- a HEAD without exactly one `fw-v<major>.<minor>.<patch>` tag (no leading zeros, no
  suffix);
- a HEAD that is not on `origin/main`, after a `git fetch origin main`;
- no release key, or no `fw/release_key.pub.pem`;
- an image whose `esp_app_desc_t` version is not the tag's;
- an image that `espsecure.py verify_signature --version 2` rejects with
  `fw/release_key.pub.pem`.

It deletes `fw/build-release` and builds from scratch there, with its own `sdkconfig`
(`fw/build-release/sdkconfig`) made from `fw/sdkconfig.defaults`,
`fw/sdkconfig.release` and one line that points `CONFIG_SECURE_BOOT_SIGNING_KEY` at the
release key. It reads neither
`fw/sdkconfig` nor `fw/build`: those keep the bench's options, and the version of the
last configure (`fw/CMakeLists.txt` takes the version from the tag at configure time).

At the end it writes `fw/build-release/stable.json` and prints the version, size and
sha256.

## Trying it

`tools/xfer_send.py` exits 0 only when the dash reports the new image without
`PENDING_VERIFY`, after its self-test (10 s after boot). A rollback prints
`rolled back to <version>` and exits 1, and so does no verdict within 30 s. Only publish
a build that got `installed <version> on ota_<n>`.

## `publish`

```bash
tools/release_fw.py publish [--preview]
```

1. It checks that `fw.bin` is the file `stable.json` describes (sha256, size, version
   and partition layout) and that its signature is the release key's, and that the tag
   `fw-v<version>` exists in this clone.
2. It refuses a private repo, a draft release of that version, and a version not
   higher than the newest firmware release: the highest `fw-v*` that is neither a
   draft nor a pre-release (numeric order: 1.10.0 is higher than 1.9.0). A version
   that already has a release of the same kind goes straight to step 5 (below).
3. It shows the repo, the newest firmware version and the new one, and asks for `yes`.
   Anything else publishes nothing.
4. It pushes the tag to `origin`, then runs
   `gh release create fw-v<version> fw.bin stable.json --verify-tag --latest`, so the
   release is made from that tag and never from the tip of `main`.
   Its notes link the source and the licence files at that tag. `--latest` stays for
   the exporters built before #227, which read `latest/download/stable.json`.
5. It downloads `download/fw-v<version>/fw.bin` and `download/fw-v<version>/stable.json`
   back with no login, from the addresses the exporter uses, and fails if either is not
   served or differs from the local file. Then, unless it is a preview, it checks that
   the newest firmware release in GitHub's list is this version or a higher one.

If `gh release create` stops halfway it may leave a draft release: delete it on GitHub
and run `publish` again. The pushed tag stays.

If step 5 fails, the release is already live: the message says so. Check the release on
GitHub and run `publish` again. For a version that is already released the same way
(both release or both `--preview`), it publishes nothing and repeats only step 5.
A release whose files differ from `fw/build-release` is refused: publish a higher
version instead.

**`--preview`** makes the release a pre-release (`--prerelease`), which is never the
newest firmware release, so no exporter offers it. Try it with the GUI's `--update-url` against a test
server, which needs the release key's signature too. A pre-release uses its version: publish the fix as the next one. To release a
preview that was good, delete its local tag (`git tag -d fw-v1.4.0`; the pre-release and
its tag on GitHub stay), tag the same commit with the next version (`git tag fw-v1.4.1`)
and run `build` and `publish` again: `build` refuses a commit with two release tags.

## The manifest

`stable.json`, attached to the release next to `fw.bin`. The exporter reads the list of
releases from GitHub's API
(`https://api.github.com/repos/emaforlin/deltasim/releases`), takes the highest `fw-v*`
that is neither a draft nor a pre-release, reads
`https://github.com/emaforlin/deltasim/releases/download/fw-v<version>/stable.json` and
downloads `releases/download/` + `path`:

```json
{
  "product": "firmware",
  "version": "1.4.0",
  "protocol": { "major": 1, "minor": 1 },
  "layout": 2,
  "path": "fw-v1.4.0/fw.bin",
  "sha256": "<hex>",
  "size": 716864,
  "released": "2026-12-06T12:00:00Z"
}
```

| Field            | From                                                                                                |
| ---------------- | --------------------------------------------------------------------------------------------------- |
| `version`        | the tag, checked against the image's `esp_app_desc_t`                                               |
| `protocol`       | `TELEM_PROTOCOL_MAJOR` and `TELEM_PROTOCOL_MINOR` in `libs/protocol/telemetry_protocol.h`           |
| `layout`         | the image's `telemetry_image_desc_t`: the partition layout it boots on, the one DEVICE_INFO reports |
| `path`           | `fw-v<version>/fw.bin`: the release and the file, under `releases/download/`                        |
| `sha256`, `size` | `fw.bin`, signature included                                                                        |
| `released`       | the time of `build`, in UTC                                                                         |

There is one channel, `stable`, and the manifest itself is not signed. The image is: the
exporter checks a download's RSA signature with `fw/release_key.pub.pem`, compiled into
it, before it sends anything to the dash. So replacing `fw.bin` and `stable.json` together
cannot install foreign code from the GUI, whatever build the dash runs. A dash on a release
checks the signature again; a dash on a default build does not.

## A bad release

Publish a higher version with the fix (`fw-v1.4.1`). Never delete or replace a
published release or its files: `publish` refuses a version that has a release, and
the exporter offers the fix, because it is higher. A dash that installed the bad one takes the next like any other
update. An image that fails its self-test rolls back on its own, and never becomes the
version a dash reports.

## Tests

```bash
python3 -m unittest discover -s tools -p 'test_*.py' -v
```

`tools/test_release_fw.py` covers the version order, the manifest's fields, the refusals
of `build` and `publish`, the `gh release create` call and the read-back, with fakes for
git, `idf.py`, `espsecure.py` and GitHub: no network, no GitHub and no ESP-IDF.
`tools/test_xfer_send.py` covers the sender's wait for the self-test.
