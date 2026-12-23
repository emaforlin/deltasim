#!/usr/bin/env python3
"""Tests for the verdict tools/xfer_send.py waits for after RESULT OK (#126).

    python3 -m unittest discover -s tools -p 'test_*.py' -v

No board and no pyserial: the port is a fake that plays back DEVICE_INFO frames
on a fake clock.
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
except ImportError:  # the sender only needs the module and its exception here
    stub = types.ModuleType("serial")
    stub.SerialException = type("SerialException", (OSError,), {})
    sys.modules["serial"] = stub
import xfer_send as xs  # noqa: E402

PENDING = xs.DEVINFO_FLAG_PENDING_VERIFY
ROLLED_BACK = xs.DEVINFO_FLAG_ROLLED_BACK


def device_info(version, slot, flags, layout=2):
    payload = struct.pack("<6B32s", 1, 1, 1, layout, slot, flags, version.encode())
    assert len(payload) == xs.DEVINFO_SIZE
    return xs.frame(xs.PKT_DEVICE_INFO, payload)


class FakeClock:
    def __init__(self):
        self.t = 0.0

    def monotonic(self):
        return self.t

    def sleep(self, s):
        self.t += s


class FakePort:
    """Delivers each (time, bytes) once the clock reaches its time."""

    def __init__(self, clock, script):
        self.clock = clock
        self.script = sorted(script, key=lambda item: item[0])
        self.written = bytearray()
        self.baudrate = xs.BASE_BAUD

    def _due(self):
        due = bytearray()
        while self.script and self.script[0][0] <= self.clock.t:
            due += self.script.pop(0)[1]
        self._buf = getattr(self, "_buf", bytearray()) + due
        return self._buf

    @property
    def in_waiting(self):
        return len(self._due())

    def read(self, n):
        buf = self._due()
        out, self._buf = bytes(buf[:n]), buf[n:]
        return out

    def write(self, data):
        self.written += data


class AwaitVerdictTests(unittest.TestCase):
    def verdict(self, script):
        """await_device_info() over `script`; returns (result, stdout, stderr, seconds waited)."""
        clock = FakeClock()
        port = FakePort(clock, script)
        sender = xs.Sender(port, 921600, b"\xe9" * 4096, b"\xe9" * 4096, "1.4.0")
        out, err = io.StringIO(), io.StringIO()
        with mock.patch.object(xs, "time", clock), redirect_stdout(out), redirect_stderr(err):
            result = sender.await_device_info()
        self.port = port
        return result, out.getvalue(), err.getvalue(), clock.t

    def test_pending_verify_is_not_a_verdict(self):
        ok, out, _, waited = self.verdict(
            [(1.0, device_info("1.4.0", 1, PENDING)), (12.0, device_info("1.4.0", 1, 0))]
        )
        self.assertTrue(ok)
        self.assertGreaterEqual(waited, 12.0)
        self.assertIn("waiting for its self-test", out)
        self.assertIn("installed 1.4.0 on ota_1", out)

    def test_a_rollback_after_pending_fails(self):
        ok, out, _, _ = self.verdict(
            [(1.0, device_info("1.4.0", 1, PENDING)), (14.0, device_info("1.3.0", 0, ROLLED_BACK))]
        )
        self.assertFalse(ok)
        self.assertIn("rolled back to 1.3.0", out)
        self.assertNotIn("installed", out)

    def test_still_pending_after_30_s_fails(self):
        ok, out, err, waited = self.verdict([(1.0, device_info("1.4.0", 1, PENDING))])
        self.assertFalse(ok)
        self.assertGreaterEqual(waited, xs.DEVICE_INFO_TIMEOUT_S)
        self.assertIn("still PENDING_VERIFY", err)
        self.assertNotIn("installed", out)

    def test_silence_fails(self):
        ok, _, err, _ = self.verdict([])
        self.assertFalse(ok)
        self.assertIn("no DEVICE_INFO within 30 s", err)

    def test_a_validated_image_passes(self):
        ok, out, _, _ = self.verdict([(2.0, device_info("1.4.0", 1, 0))])
        self.assertTrue(ok)
        self.assertIn("installed 1.4.0 on ota_1", out)

    def test_keeps_asking_while_pending(self):
        self.verdict([(1.0, device_info("1.4.0", 1, PENDING)), (12.0, device_info("1.4.0", 1, 0))])
        # [AA 55][SYSTEM][LEN 2][GET_INFO][seq]...: one every 2 s, three times each, until 12 s.
        asks = self.port.written.count(bytes([xs.START_1, xs.START_2, xs.PKT_SYSTEM, 2, xs.SYS_CMD_GET_INFO]))
        self.assertGreaterEqual(asks, 5 * xs.COMMAND_REPEATS)


def result_frame(status, err):
    return xs.frame(xs.PKT_XFER_RESULT, struct.pack("<Bi", status, err))


def sent_frames(written):
    """(type, payload) of every frame in what the sender wrote."""
    out = []
    i = 0
    while i < len(written):
        length = written[i + 3]
        out.append((written[i + 2], bytes(written[i + 4 : i + 4 + length])))
        i += 5 + length
    return out


class StallTests(unittest.TestCase):
    IMAGE = bytes(range(200))

    def stall(self, script):
        """stall() at byte 60 over `script`: (result, stdout)."""
        clock = FakeClock()
        self.port = FakePort(clock, script)
        sender = xs.Sender(self.port, 921600, self.IMAGE, self.IMAGE, "1.4.0", stall_at=60)
        out = io.StringIO()
        with mock.patch.object(xs, "time", clock), redirect_stdout(out):
            result = sender.stall()
        return result, out.getvalue()

    def test_passes_on_the_dash_timeout(self):
        ok, out = self.stall([(3.0, result_frame(7, 0))])
        self.assertTrue(ok)
        [(ptype, payload)] = sent_frames(self.port.written)
        self.assertEqual(ptype, xs.PKT_XFER_DATA)
        self.assertEqual(struct.unpack_from("<I", payload)[0], 0)
        self.assertEqual(payload[4:], self.IMAGE[:60])
        self.assertIn("left update mode by itself", out)

    def test_fails_on_another_result(self):
        with self.assertRaises(xs.TransferError):
            self.stall([(3.0, result_frame(10, 0))])

    def test_an_offset_past_the_image_exits_2_without_opening_the_port(self):
        with mock.patch("builtins.open", mock.mock_open(read_data=self.IMAGE)), mock.patch.object(
            xs, "check_image", return_value="v"
        ), mock.patch.object(xs, "open_port") as open_port, redirect_stderr(io.StringIO()):
            self.assertEqual(xs.main(["--port", "unused", "--stall-at", "200", "fw.bin"]), 2)
        open_port.assert_not_called()


if __name__ == "__main__":
    unittest.main()
