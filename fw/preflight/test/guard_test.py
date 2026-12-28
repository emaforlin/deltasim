#!/usr/bin/env python3
"""The preflight image must refuse to configure with a security option (#166).

Each case configures the project (`idf.py reconfigure`) with one fragment added to
sdkconfig.defaults. The baseline must configure; every other case must fail, name its
option and leave no build.ninja, so not even the bootloader has a target. Nothing is built.
Needs ESP-IDF's environment loaded. Standard library only.
"""
import os
import re
import shutil
import subprocess
import sys
import tempfile

PROJECT = os.path.abspath(os.path.join(os.path.dirname(__file__), ".."))
WORK = os.path.join(PROJECT, "build-guard")

# (name, fragment, option that must be named; None = must configure)
CASES = [
    ("baseline", "", None),
    ("secure_boot", "CONFIG_SECURE_BOOT=y\n", "CONFIG_SECURE_BOOT"),
    ("flash_encryption", "CONFIG_SECURE_FLASH_ENC_ENABLED=y\n", "CONFIG_SECURE_FLASH_ENC_ENABLED"),
    (
        "anti_rollback",
        "CONFIG_BOOTLOADER_APP_ROLLBACK_ENABLE=y\nCONFIG_BOOTLOADER_APP_ANTI_ROLLBACK=y\n",
        "CONFIG_BOOTLOADER_APP_ANTI_ROLLBACK",
    ),
    ("rom_log", "CONFIG_BOOT_ROM_LOG_ALWAYS_OFF=y\n", "CONFIG_BOOT_ROM_LOG_ALWAYS_OFF"),
    (
        "signed_app",
        "CONFIG_SECURE_SIGNED_APPS_NO_SECURE_BOOT=y\n",
        "CONFIG_SECURE_SIGNED_APPS_NO_SECURE_BOOT",
    ),
]


def run_case(name, fragment, expected, tmp):
    build = os.path.join(WORK, name)
    sdkconfig = os.path.join(WORK, name + ".sdkconfig")
    shutil.rmtree(build, ignore_errors=True)
    if os.path.exists(sdkconfig):
        os.remove(sdkconfig)
    frag = os.path.join(tmp, name + ".defaults")
    with open(frag, "w") as f:
        f.write(fragment)
    cmd = [
        "idf.py", "-B", build, "-DSDKCONFIG=" + sdkconfig,
        "-DSDKCONFIG_DEFAULTS=sdkconfig.defaults;" + frag, "reconfigure",
    ]
    proc = subprocess.run(cmd, cwd=PROJECT, stdin=subprocess.DEVNULL,
                          stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True)
    out = " ".join(proc.stdout.split())  # CMake wraps long messages
    ninja = os.path.exists(os.path.join(build, "build.ninja"))
    problems = []
    if expected is None:
        if proc.returncode != 0:
            problems.append("did not configure (exit %d)" % proc.returncode)
    else:
        if proc.returncode == 0:
            problems.append("configured, and must not")
        if "refusing to build with security options" not in out:
            problems.append("no 'refusing to build with security options' message")
        if not re.search(r"(?<![A-Z0-9_])%s(?![A-Z0-9_])" % re.escape(expected), out.split("refusing", 1)[-1]):
            problems.append("%s is not named" % expected)
        if ninja:
            problems.append("build.ninja exists: a target was generated")
    if problems:
        print("FAIL %s: %s" % (name, "; ".join(problems)))
        print(proc.stdout[-2000:])
        return False
    print("ok   %s" % name)
    return True


def main():
    if not os.environ.get("IDF_PATH"):
        print("IDF_PATH is not set: load ESP-IDF's export.sh first", file=sys.stderr)
        return 2
    os.makedirs(WORK, exist_ok=True)
    with tempfile.TemporaryDirectory() as tmp:
        results = [run_case(n, f, e, tmp) for n, f, e in CASES]
    shutil.rmtree(WORK, ignore_errors=True)
    return 0 if all(results) else 1


if __name__ == "__main__":
    sys.exit(main())
