#!/usr/bin/env python3
"""Tests for tools/dash_query.py: the DEVICE_INFO parse and the query (#122).

    python3 -m unittest discover -s tools -p 'test_*.py' -v

No board and no pyserial: the port is a fake that answers each command.
"""

import io
import struct
import sys
import types
import unittest
from contextlib import redirect_stderr, redirect_stdout
from pathlib import Path
from unittest import mock

sys.path.insert(0, str(Path(__file__).resolve().parent))
try:
    import serial  # noqa: F401
except ImportError:  # the tool only needs the module and its exception here
    stub = types.ModuleType("serial")
    stub.SerialException = type("SerialException", (OSError,), {})
    sys.modules["serial"] = stub
import dash_query as dq  # noqa: E402
import xfer_send as xs  # noqa: E402

def info_payload():
    return struct.pack("<6B32s", 1, 1, 1, 2, 1, 0x01, b"1.4.0")


class ParseDeviceInfoTest(unittest.TestCase):
    def test_reads_a_38_byte_payload(self):
        payload = info_payload()
        self.assertEqual(len(payload), 38)
        self.assertEqual(dq.format_info(dq.parse_device_info(payload)),
                         "fw 1.4.0, protocol 1.1, layout 2, slot 1, flags 0x01")

    def test_appended_bytes_are_ignored(self):
        self.assertEqual(dq.parse_device_info(info_payload() + bytes(range(1, 8))),
                         dq.parse_device_info(info_payload()))

    def test_under_38_bytes_is_rejected(self):
        self.assertIsNone(dq.parse_device_info(info_payload()[:37]))


class FakeClock:
    def __init__(self):
        self.t = 0.0

    def monotonic(self):
        return self.t

    def sleep(self, s):
        self.t += s


class FakeDash:
    """Answers each system command with the frames given for it."""

    def __init__(self, answers):
        self.answers = dict(answers)
        self.pending = bytearray()

    def write(self, data):
        self.pending += self.answers.pop(data[4], b"")  # once: the repeats share a seq

    def reset_input_buffer(self):
        self.pending.clear()

    @property
    def in_waiting(self):
        return len(self.pending)

    def read(self, n):
        out = bytes(self.pending[:n])
        del self.pending[:n]
        return out


class QueryTest(unittest.TestCase):
    def run_query(self, answers):
        clock, out, err = FakeClock(), io.StringIO(), io.StringIO()
        with mock.patch.object(dq.time, "monotonic", clock.monotonic), \
                mock.patch.object(dq.time, "sleep", clock.sleep), redirect_stdout(out), redirect_stderr(err):
            code = dq.query(FakeDash(answers))
        return code, out.getvalue(), err.getvalue()

    def test_an_answer_after_a_log_line(self):
        answer = b"I (1) MAIN: a log line\n" + xs.frame(dq.PKT_DEVICE_INFO, info_payload())
        code, out, _ = self.run_query({xs.SYS_CMD_GET_INFO: answer})
        self.assertEqual(code, 0)
        self.assertEqual(out, "fw 1.4.0, protocol 1.1, layout 2, slot 1, flags 0x01\n")

    def test_no_answer_fails(self):
        code, out, err = self.run_query({})
        self.assertEqual(code, 1)
        self.assertEqual(out, "")
        self.assertIn("no DEVICE_INFO within 2 s", err)


if __name__ == "__main__":
    unittest.main()
