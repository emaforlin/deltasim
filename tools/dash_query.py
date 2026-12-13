#!/usr/bin/env python3
"""Ask the dash who it is: DEVICE_INFO and its device certificate (#164).

    tools/dash_query.py --port <dev> [--hex]

Sends GET_INFO, then GET_CERT, and prints the decoded answers: the firmware and
protocol versions, the partition layout, the slot, the flags, the licence state,
the factory MAC, and the certificate's length and CRC-32 (the same number as the
boot log's `cert: ok`). --hex also prints the certificate. Exits 0 when both
answers came, 1 otherwise. Nothing else may hold the port.
"""

import argparse
import random
import struct
import sys
import time
import zlib
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
from xfer_send import (BASE_BAUD, COMMAND_REPEATS, SYS_CMD_GET_INFO, DashStream, open_port, serial,  # noqa: E402
                       system_command)

# ── libs/protocol/telemetry_protocol.h ────────────────────────────────────
PKT_DEVICE_INFO, PKT_DEVICE_CERT = 0x20, 0x23
SYS_CMD_GET_CERT = 0x09
DEVINFO_MIN_SIZE = 38  # up to fw_version: protocol 1.0 and 1.1
DEVINFO_SIZE = 45      # with license_state and mac: 1.2
DEVCERT_HEADER_SIZE = 2
DEVCERT_DATA_MAX = 62
LICENSE_NAMES = ("unknown", "valid", "missing", "bad_length", "unknown_version", "unknown_key", "bad_signature",
                 "wrong_device", "verify_error", "storage_error")

ANSWER_TIMEOUT_S = 2.0


def license_name(value):
    return LICENSE_NAMES[value] if 0 <= value < len(LICENSE_NAMES) else "unknown"


def parse_device_info(payload):
    """The fields of a DEVICE_INFO payload, or None if it is too short. From one
    that predates them, `license` is 0 (unknown) and `mac` is None."""
    if len(payload) < DEVINFO_MIN_SIZE:
        return None
    major, minor, schema, layout, slot, flags = struct.unpack_from("<6B", payload)
    info = {
        "major": major,
        "minor": minor,
        "schema": schema,
        "layout": layout,
        "slot": slot,
        "flags": flags,
        "version": payload[6:DEVINFO_MIN_SIZE].split(b"\0", 1)[0].decode("ascii", "replace"),
        "license": 0,
        "mac": None,
    }
    if len(payload) >= DEVINFO_SIZE:
        info["license"] = payload[38]
        info["mac"] = bytes(payload[39:45])
    return info


class CertAssembler:
    """Joins the DEVICE_CERT frames of one answer."""

    def __init__(self):
        self.parts = None
        self.data = {}

    def feed(self, payload):
        """The certificate once every part is in (b"" for "no certificate"),
        else None. ValueError on a frame that does not fit the ones before."""
        if len(payload) < DEVCERT_HEADER_SIZE:
            raise ValueError(f"DEVICE_CERT of {len(payload)} bytes")
        part, parts = payload[0], payload[1]
        data = bytes(payload[DEVCERT_HEADER_SIZE:])
        if self.parts is not None and parts != self.parts:
            raise ValueError(f"DEVICE_CERT parts changed from {self.parts} to {parts}")
        if parts == 0:
            if part != 0 or data:
                raise ValueError(f"empty DEVICE_CERT with part {part} and {len(data)} data bytes")
            return b""
        if part >= parts:
            raise ValueError(f"DEVICE_CERT part {part} of {parts}")
        if part in self.data:
            raise ValueError(f"DEVICE_CERT part {part} repeated")
        if part < parts - 1 and len(data) < DEVCERT_DATA_MAX:
            raise ValueError(f"DEVICE_CERT part {part} is short: {len(data)} bytes")
        self.parts = parts
        self.data[part] = data
        if len(self.data) < parts:
            return None
        return b"".join(self.data[i] for i in range(parts))


def format_info(info):
    mac = ":".join(f"{b:02x}" for b in info["mac"]) if info["mac"] is not None else "none"
    return (f"fw {info['version']}, protocol {info['major']}.{info['minor']}, layout {info['layout']}, "
            f"slot {info['slot']}, flags 0x{info['flags']:02X}, license {license_name(info['license'])}, mac {mac}")


def ask(port, stream, command, answer_type, handle):
    """Send `command` and pass each `answer_type` payload to `handle` until it
    returns something, or for 2 s. Log lines are ignored."""
    seq = random.randrange(256)
    for _ in range(COMMAND_REPEATS):
        port.write(system_command(command, seq))
    deadline = time.monotonic() + ANSWER_TIMEOUT_S
    while time.monotonic() < deadline:
        waiting = port.in_waiting
        data = port.read(waiting) if waiting else b""
        for kind, *rest in stream.feed(data):
            if kind == "frame" and rest[0] == answer_type:
                result = handle(rest[1])
                if result is not None:
                    return result
        time.sleep(0.001)
    return None


def query(port, show_hex=False):
    """Print both answers; 0 when both came, else 1."""
    stream = DashStream()
    port.reset_input_buffer()

    info = ask(port, stream, SYS_CMD_GET_INFO, PKT_DEVICE_INFO, parse_device_info)
    if info is None:
        print(f"no DEVICE_INFO within {ANSWER_TIMEOUT_S:.0f} s", file=sys.stderr)
    else:
        print(format_info(info))

    try:
        cert = ask(port, stream, SYS_CMD_GET_CERT, PKT_DEVICE_CERT, CertAssembler().feed)
    except ValueError as e:
        print(f"bad certificate answer: {e}", file=sys.stderr)
        return 1
    if cert is None:
        print(f"no complete DEVICE_CERT within {ANSWER_TIMEOUT_S:.0f} s (protocol 1.2 or later answers)",
              file=sys.stderr)
        return 1
    if not cert:
        print("certificate: none")
    else:
        print(f"certificate: {len(cert)} bytes, crc32 {zlib.crc32(cert):08x}")
        if show_hex:
            print(cert.hex())
    return 0 if info is not None else 1


def main(argv=None):
    parser = argparse.ArgumentParser(description=__doc__.split("\n\n", 1)[0])
    parser.add_argument("--port", required=True, help="the dash's serial port")
    parser.add_argument("--hex", action="store_true", help="also print the certificate in hex")
    args = parser.parse_args(argv)

    try:
        port = open_port(args.port)
    except (serial.SerialException, OSError) as e:
        print(f"cannot open {args.port} at {BASE_BAUD} baud: {e}", file=sys.stderr)
        return 1
    try:
        return query(port, args.hex)
    except (serial.SerialException, OSError) as e:
        print(f"serial port lost: {e}", file=sys.stderr)
        return 1
    finally:
        try:
            port.close()
        except (serial.SerialException, OSError):
            pass


if __name__ == "__main__":
    sys.exit(main())
