#!/usr/bin/env python3
"""Two unsupported boards in QEMU: the preflight must name the missing parts, repeat its
line, boot once and leave a blank eFuse file blank (#166).

Usage: qemu_test.py <build dir>   (ESP-IDF's environment loaded, qemu-system-xtensa on PATH)

QEMU has no GT911, IO expander or RGB panel, so it can never show a PASS: the PASS path
and the panel are only proved on the board. Exit 2 when QEMU is missing: never skipped
silently. Run only through `idf.py qemu`.
"""
import os
import re
import select
import shutil
import signal
import subprocess
import sys
import time

PROJECT = os.path.abspath(os.path.join(os.path.dirname(__file__), ".."))
TIMEOUT_S = 40
LINES_WANTED = 3
EFUSE_SIZE = 1024

LINE_RE = re.compile(
    r"^PREFLIGHT v=1 result=(PASS|FAIL) fail=(none|[a-z]+(?:,[a-z]+)*) flash=(\d+) psram=(\d+) "
    r"touch=(GT911|-) expander=(OK|OTHER|-) panel=(\d+x\d+|-) code=(\d{4}|-)$"
)

CASES = [
    (
        "octal PSRAM, 2 MB flash, no I2C devices",
        None,
        "PREFLIGHT v=1 result=FAIL fail=flash,expander,touch flash=2 psram=32 touch=- expander=- panel=- code=-",
    ),
    (
        "no octal PSRAM",
        "-global driver=ssi_psram,property=is_octal,value=false",
        "PREFLIGHT v=1 result=FAIL fail=flash,psram,expander,touch flash=2 psram=0 touch=- expander=- panel=- code=-",
    ),
]


def run_case(build, name, extra, expected):
    efuse = os.path.join(build, "test_efuse.bin")
    with open(efuse, "wb") as f:
        f.write(bytes(EFUSE_SIZE))
    cmd = ["idf.py", "-B", build, "qemu", "--efuse-file", efuse]
    if extra:
        cmd += ["--qemu-extra-args", extra]
    proc = subprocess.Popen(cmd, cwd=PROJECT, stdin=subprocess.DEVNULL, stdout=subprocess.PIPE,
                            stderr=subprocess.STDOUT, start_new_session=True)
    raw = b""
    deadline = time.monotonic() + TIMEOUT_S

    def lines():
        text = raw.decode("utf-8", errors="replace").replace("\r", "")
        return [l for l in text.split("\n") if LINE_RE.match(l)]

    try:
        while time.monotonic() < deadline and len(lines()) < LINES_WANTED:
            ready, _, _ = select.select([proc.stdout], [], [], 0.5)
            if ready:
                chunk = os.read(proc.stdout.fileno(), 4096)
                if not chunk:
                    break
                raw += chunk
    finally:
        try:
            os.killpg(proc.pid, signal.SIGKILL)
        except ProcessLookupError:
            pass
        proc.wait()

    got = lines()
    problems = []
    if len(got) < LINES_WANTED:
        problems.append("only %d result line(s) in %d s" % (len(got), TIMEOUT_S))
    for l in got[:LINES_WANTED]:
        if l != expected:
            problems.append("line differs:\n    got      %s\n    expected %s" % (l, expected))
            break
    boots = raw.count(b"rst:")
    if boots != 1:
        problems.append("%d 'rst:' banners, expected exactly 1 (the board rebooted)" % boots)
    with open(efuse, "rb") as f:
        if f.read() != bytes(EFUSE_SIZE):
            problems.append("the eFuse file is not blank any more")
    os.remove(efuse)
    if problems:
        print("FAIL %s" % name)
        for p in problems:
            print("  " + p)
        print(raw.decode("utf-8", errors="replace")[-3000:])
        return False
    print("ok   %s" % name)
    return True


def main():
    if len(sys.argv) != 2:
        print(__doc__, file=sys.stderr)
        return 2
    if shutil.which("qemu-system-xtensa") is None:
        print("qemu-system-xtensa is not on PATH: this test cannot run, and is not skipped", file=sys.stderr)
        return 2
    build = os.path.abspath(sys.argv[1])
    if not os.path.isdir(build):
        print("%s is not a build directory" % build, file=sys.stderr)
        return 2
    results = [run_case(build, *c) for c in CASES]
    return 0 if all(results) else 1


if __name__ == "__main__":
    sys.exit(main())
