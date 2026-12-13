#!/usr/bin/env python3
"""Tests for tools/dash_query.py: the DEVICE_INFO parse, the certificate
assembly and the query (#164).

    python3 -m unittest discover -s tools -p 'test_*.py' -v

No board and no pyserial: the port is a fake that answers each command.
"""

import io
import struct
import sys
import types
import unittest
import zlib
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

MAC = bytes.fromhex("dcb4d9269078")
CERT = bytes(range(108))


def info_payload(size):
    full = struct.pack("<6B32sB6s", 1, 2, 1, 2, 1, 0x01, b"1.4.0", 2, MAC)
    return full[:size]


def cert_payload(part, parts, data=b""):
    return bytes([part, parts]) + data


class ParseDeviceInfoTest(unittest.TestCase):
    def test_reads_a_1_2_payload(self):
        info = dq.parse_device_info(info_payload(45))
        self.assertEqual((info["version"], info["major"], info["minor"], info["layout"], info["slot"], info["flags"]),
                         ("1.4.0", 1, 2, 2, 1, 1))
        self.assertEqual((info["license"], info["mac"]), (2, MAC))
        self.assertIn("license missing, mac dc:b4:d9:26:90:78", dq.format_info(info))

    def test_a_shorter_payload_has_no_identity(self):
        for size in (38, 44):
            info = dq.parse_device_info(info_payload(size))
            self.assertEqual((info["version"], info["license"], info["mac"]), ("1.4.0", 0, None))
            self.assertIn("license unknown, mac none", dq.format_info(info))

    def test_under_38_bytes_is_rejected(self):
        self.assertIsNone(dq.parse_device_info(info_payload(37)))

    def test_license_names(self):
        self.assertEqual([dq.license_name(v) for v in (0, 1, 4, 9, 10, 255)],
                         ["unknown", "valid", "unknown_version", "storage_error", "unknown", "unknown"])


class CertAssemblerTest(unittest.TestCase):
    def test_two_parts_in_order(self):
        assembler = dq.CertAssembler()
        self.assertIsNone(assembler.feed(cert_payload(0, 2, CERT[:62])))
        self.assertEqual(assembler.feed(cert_payload(1, 2, CERT[62:])), CERT)

    def test_the_empty_answer(self):
        self.assertEqual(dq.CertAssembler().feed(cert_payload(0, 0)), b"")

    def test_a_repeated_part(self):
        assembler = dq.CertAssembler()
        assembler.feed(cert_payload(0, 2, CERT[:62]))
        with self.assertRaisesRegex(ValueError, "repeated"):
            assembler.feed(cert_payload(0, 2, CERT[:62]))

    def test_a_part_out_of_range(self):
        for payload in (cert_payload(2, 2, b"x"), cert_payload(1, 0)):
            with self.assertRaises(ValueError):
                dq.CertAssembler().feed(payload)

    def test_parts_changing(self):
        for parts in (3, 0):
            assembler = dq.CertAssembler()
            assembler.feed(cert_payload(0, 2, CERT[:62]))
            with self.assertRaisesRegex(ValueError, "changed"):
                assembler.feed(cert_payload(0, parts))

    def test_a_short_part_that_is_not_the_last(self):
        with self.assertRaisesRegex(ValueError, "short"):
            dq.CertAssembler().feed(cert_payload(0, 2, CERT[:61]))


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
    INFO = xs.frame(dq.PKT_DEVICE_INFO, info_payload(45))
    CERT_FRAMES = (xs.frame(dq.PKT_DEVICE_CERT, cert_payload(0, 2, CERT[:62])) + b"I (1) MAIN: a log line\n"
                   + xs.frame(dq.PKT_DEVICE_CERT, cert_payload(1, 2, CERT[62:])))

    def run_query(self, answers, show_hex=False):
        clock, out, err = FakeClock(), io.StringIO(), io.StringIO()
        with mock.patch.object(dq.time, "monotonic", clock.monotonic), \
                mock.patch.object(dq.time, "sleep", clock.sleep), redirect_stdout(out), redirect_stderr(err):
            code = dq.query(FakeDash(answers), show_hex)
        return code, out.getvalue(), err.getvalue()

    def test_both_answers(self):
        code, out, _ = self.run_query({xs.SYS_CMD_GET_INFO: self.INFO, dq.SYS_CMD_GET_CERT: self.CERT_FRAMES}, True)
        self.assertEqual(code, 0)
        self.assertIn(f"certificate: 108 bytes, crc32 {zlib.crc32(CERT):08x}\n{CERT.hex()}\n", out)

    def test_no_certificate(self):
        empty = xs.frame(dq.PKT_DEVICE_CERT, cert_payload(0, 0))
        code, out, _ = self.run_query({xs.SYS_CMD_GET_INFO: self.INFO, dq.SYS_CMD_GET_CERT: empty})
        self.assertEqual(code, 0)
        self.assertIn("certificate: none", out)

    def test_a_missing_answer_fails_and_is_named(self):
        code, _, err = self.run_query({xs.SYS_CMD_GET_INFO: self.INFO})
        self.assertEqual(code, 1)
        self.assertIn("DEVICE_CERT", err)
        code, out, err = self.run_query({dq.SYS_CMD_GET_CERT: self.CERT_FRAMES})
        self.assertEqual(code, 1)
        self.assertIn("no DEVICE_INFO", err)
        self.assertIn("certificate: 108 bytes", out)


if __name__ == "__main__":
    unittest.main()
