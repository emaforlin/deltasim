#!/usr/bin/env python3
"""Ask the dash who it is: DEVICE_INFO (#122).

    tools/dash_query.py --port <dev>

Sends GET_INFO and prints the decoded answer on one line: the firmware and
protocol versions, the partition layout, the slot and the flags. Exits 0 when the
answer came, 1 otherwise. Nothing else may hold the port.
"""

import argparse
import random
import struct
import sys
import time
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
from xfer_send import (BASE_BAUD, COMMAND_REPEATS, SYS_CMD_GET_INFO, DashStream,  # noqa: E402
                       open_port, serial, system_command)

# ── libs/protocol/telemetry_protocol.h ────────────────────────────────────
PKT_DEVICE_INFO = 0x20
DEVINFO_MIN_SIZE = 38  # up to fw_version

ANSWER_TIMEOUT_S = 2.0


def parse_device_info(payload):
    """The fields of a DEVICE_INFO payload, or None if it is too short. Bytes a
    newer minor appends are ignored."""
    if len(payload) < DEVINFO_MIN_SIZE:
        return None
    major, minor, schema, layout, slot, flags = struct.unpack_from("<6B", payload)
    return {
        "major": major,
        "minor": minor,
        "schema": schema,
        "layout": layout,
        "slot": slot,
        "flags": flags,
        "version": payload[6:DEVINFO_MIN_SIZE].split(b"\0", 1)[0].decode("ascii", "replace"),
    }


def format_info(info):
    return (f"fw {info['version']}, protocol {info['major']}.{info['minor']}, layout {info['layout']}, "
            f"slot {info['slot']}, flags 0x{info['flags']:02X}")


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


def query(port):
    """Print the answer; 0 when it came, else 1."""
    port.reset_input_buffer()
    info = ask(port, DashStream(), SYS_CMD_GET_INFO, PKT_DEVICE_INFO, parse_device_info)
    if info is None:
        print(f"no DEVICE_INFO within {ANSWER_TIMEOUT_S:.0f} s", file=sys.stderr)
        return 1
    print(format_info(info))
    return 0


def main(argv=None):
    parser = argparse.ArgumentParser(description=__doc__.split("\n\n", 1)[0])
    parser.add_argument("--port", required=True, help="the dash's serial port")
    args = parser.parse_args(argv)

    try:
        port = open_port(args.port)
    except (serial.SerialException, OSError) as e:
        print(f"cannot open {args.port} at {BASE_BAUD} baud: {e}", file=sys.stderr)
        return 1
    try:
        return query(port)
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
