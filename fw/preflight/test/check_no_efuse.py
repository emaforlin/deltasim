#!/usr/bin/env python3
"""The preflight image must link no eFuse writer (#166).

Usage: check_no_efuse.py <build dir>   (needs ESP-IDF's environment: xtensa-esp32s3-elf-nm)

For preflight.elf and bootloader/bootloader.elf: fails if a defined function matches an
eFuse-burning name. The ROM routines ets_efuse_program and ets_efuse_write_key are
listed as absolute symbols in every image, used or not, so the matching .bin is searched
for their address instead. An ELF with no functions at all, or a missing file, fails too:
a check that finds nothing must not pass.
"""
import os
import re
import shutil
import struct
import subprocess
import sys

NM = "xtensa-esp32s3-elf-nm"
WRITERS = re.compile(
    r"^(efuse_hal_program"
    r"|esp_efuse_(utility_burn|utility_write|batch_write|write_|destroy_"
    r"|set_(key|read|write|digest)|set_keypurpose|set_rom_log|disable_rom|enable_rom|update_secure_version)\w*"
    r"|esp_secure_boot_enable_secure_features"
    r"|esp_flash_encrypt_(enable|init))"
)
ROM_WRITERS = ("ets_efuse_program", "ets_efuse_write_key")
IMAGES = (("preflight.elf", "preflight.bin"), ("bootloader/bootloader.elf", "bootloader/bootloader.bin"))


def symbols(elf):
    out = subprocess.run([NM, elf], check=True, capture_output=True, text=True).stdout
    for line in out.splitlines():
        parts = line.split()
        if len(parts) == 3:
            yield int(parts[0], 16), parts[1], parts[2]


def check(build, elf_rel, bin_rel):
    elf = os.path.join(build, elf_rel)
    binary = os.path.join(build, bin_rel)
    problems = []
    for path in (elf, binary):
        if not os.path.isfile(path):
            return ["%s is missing" % path]
    syms = list(symbols(elf))
    functions = [s for s in syms if s[1] in "TtWwVv"]
    if not functions:
        return ["%s has no functions: nm gave nothing to check" % elf_rel]
    for _, kind, name in functions:
        if WRITERS.match(name):
            problems.append("%s defines %s" % (elf_rel, name))
    with open(binary, "rb") as f:
        data = f.read()
    for addr, kind, name in syms:
        if name in ROM_WRITERS:
            if kind not in "Aa":
                problems.append("%s: %s is not a ROM symbol any more (%s): update the check" % (elf_rel, name, kind))
            elif struct.pack("<I", addr) in data:
                problems.append("%s contains the address of ROM's %s" % (bin_rel, name))
    return problems


def main():
    if len(sys.argv) != 2:
        print(__doc__, file=sys.stderr)
        return 2
    if shutil.which(NM) is None:
        print("%s is not on PATH: load ESP-IDF's export.sh" % NM, file=sys.stderr)
        return 2
    build = sys.argv[1]
    failed = False
    for elf_rel, bin_rel in IMAGES:
        try:
            problems = check(build, elf_rel, bin_rel)
        except subprocess.CalledProcessError as e:
            problems = ["nm failed on %s: %s" % (elf_rel, e.stderr.strip())]
        for p in problems:
            print("FAIL " + p)
        if not problems:
            print("ok   %s links no eFuse writer" % elf_rel)
        failed = failed or bool(problems)
    return 1 if failed else 0


if __name__ == "__main__":
    sys.exit(main())
