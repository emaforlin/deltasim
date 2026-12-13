#!/usr/bin/env python3
"""Send a signed firmware image (#124) or a device certificate (#165) to the dash
over the XFER bulk transfer.

    tools/xfer_send.py --port /dev/ttyUSB0 [--baud 921600] [--kind firmware|certificate]
                       [--corrupt-at OFFSET] [--stall-at OFFSET] file

The bench and Linux sender for update mode; the exporter's is #125. It speaks
the protocol in libs/protocol/telemetry_protocol.h, as
docs/architecture/firmware-update.md describes it:

  GET_INFO -> DEVICE_INFO, whose partition layout must be the image's (#157)
  -> ENTER_UPDATE(baud) -> RESULT READY at 115200 -> both sides switch to the baud
  -> BEGIN -> ACK(0) -> DATA, at most two 4 KB blocks unacknowledged -> END
  -> RESULT OK, and the dash reboots into the new slot.

DATA chunks are 60 bytes, cut at every block boundary, so a block ends on a chunk
and a resend from a block boundary starts on one. Every ACK is checked against
the CRC-32 of the block it closes. A missing ACK, or a CRC-32 that does not
match, resends from the last acknowledged offset; five resends without progress
send ABORT. An ACK that repeats an offset (the dash saw a gap) resends from that
offset straight away.

--corrupt-at flips one byte after the SHA-256 is taken, and the expected CRC-32s
follow the corrupted bytes: the dash, not this script, has to catch it.

After RESULT OK the script waits up to 30 s for the new image's verdict: it asks
for DEVICE_INFO until one comes without PENDING_VERIFY, which the self-test clears
10 s after boot. Exits 0 only on XFER_OK and then an image that passed its
self-test; a rollback (`rolled back to <version>`) or no verdict within 30 s exits 1.

--kind certificate sends the 108-byte device certificate instead. The dash checks
it, stores it and reboots. Neither the image check nor the partition layout
applies. GET_INFO must answer with a 1.2 DEVICE_INFO: the dash's MAC and licence
state are printed, with a warning when the certificate is for another MAC (it is
still sent). BEGIN's version is that MAC in hex. After RESULT OK the script waits
up to 30 s for the rebooted dash's DEVICE_INFO and exits 0 only if its licence
is `valid`.

--stall-at sends the bytes below OFFSET and then nothing, like a pulled cable. It
exits 0 only if the dash answers XFER_ERR_TIMEOUT within 5 s.

Exit codes: 0 success as above; 1 the transfer or its verdict failed; 2 the file
or an argument was refused before the port was opened.

The port opens with RTS and DTR low, RTS first, like the exporter's
Serial::open(): the board's auto-reset circuit holds the chip in reset while RTS
is asserted alone.
"""

import argparse
import hashlib
import random
import struct
import sys
import time
import zlib

try:
    import serial  # pyserial
except ImportError:  # pragma: no cover - reported to the user
    sys.exit("xfer_send.py needs pyserial: pip install pyserial")

# ── libs/protocol/telemetry_protocol.h ────────────────────────────────────
START_1, START_2 = 0xAA, 0x55
MAX_PAYLOAD = 64
PKT_SYSTEM = 0x10
PKT_XFER_BEGIN, PKT_XFER_DATA, PKT_XFER_END, PKT_XFER_ABORT = 0x11, 0x12, 0x13, 0x14
DASH_TO_HOST_MIN = 0x20
PKT_DEVICE_INFO, PKT_XFER_ACK, PKT_XFER_RESULT = 0x20, 0x21, 0x22
SYS_CMD_GET_INFO, SYS_CMD_ENTER_UPDATE = 0x07, 0x08
XFER_KIND_FIRMWARE = 1
XFER_KIND_CERTIFICATE = 2
XFER_CERT_SIZE = 108
XFER_BLOCK_SIZE = 4096
XFER_WINDOW_BLOCKS = 2
XFER_DATA_MAX = 60
XFER_VERSION_LEN = 16
DEVINFO_LAYOUT_AB_OTA = 1   # what an image without an image descriptor was built for
DEVINFO_FLAG_ROLLED_BACK, DEVINFO_FLAG_PENDING_VERIFY = 0x01, 0x02
DEVINFO_SIZE = 38           # telemetry_device_info_t
DEVINFO_IDENTITY_SIZE = 45  # with license_state @38 and mac @39..44: protocol 1.2
DEVINFO_LICENSE_OFFSET = 38
LICENSE_VALID = 1
LICENSE_NAMES = ("unknown", "valid", "missing", "bad_length", "unknown_version", "unknown_key", "bad_signature",
                 "wrong_device", "verify_error", "storage_error")
IMAGE_DESC_OFFSET = 288     # telemetry_image_desc_t in fw.bin: u32 magic, u8 layout
IMAGE_DESC_MAGIC = 0x48534144

XFER_STATUS = {
    0: "XFER_OK",
    1: "XFER_READY",
    2: "XFER_ERR_SHA256",
    3: "XFER_ERR_SHORT",
    4: "XFER_ERR_TOO_LARGE",
    5: "XFER_ERR_RESTARTED",
    6: "XFER_ERR_ABORTED",
    7: "XFER_ERR_TIMEOUT",
    8: "XFER_ERR_FLASH",
    9: "XFER_ERR_IMAGE",
    10: "XFER_ERR_PROTOCOL",
}
XFER_OK, XFER_READY = 0, 1
XFER_ERR_TIMEOUT, XFER_ERR_IMAGE, XFER_ERR_PROTOCOL = 7, 9, 10
ESP_ERR_OTA_ROLLBACK_INVALID_STATE = 0x1506  # esp_ota_ops.h: the running image is not yet confirmed

# ── This sender ───────────────────────────────────────────────────────────
BASE_BAUD = 115200          # fw/main/host_link.h HOST_LINK_BAUD
SLOT_SIZE = 4 * 1024 * 1024  # fw/partitions.csv: ota_0 and ota_1
COMMAND_REPEATS = 3         # one seq, the dash drops the repeats
LAYOUT_TIMEOUT_S = 3.0      # for the DEVICE_INFO before the transfer
READY_TIMEOUT_S = 3.0
BAUD_SETTLE_S = 0.1         # the dash reinstalls UART0 after READY has left
BEGIN_ACK_TIMEOUT_S = 3.0
ACK_TIMEOUT_S = 1.0         # well inside the dash's 3 s without a frame
MAX_RESENDS = 5
RESULT_TIMEOUT_S = 10.0     # esp_ota_end() checks the image and its signature
STALL_RESULT_TIMEOUT_S = 5.0  # the dash gives up after 3 s without a frame
DEVICE_INFO_TIMEOUT_S = 30.0
GET_INFO_EVERY_S = 2.0

ESP_IMAGE_MAGIC = 0xE9
APP_DESC_MAGIC = 0xABCD5432
APP_DESC_OFFSET = 32        # image header (24) + first segment header (8)
APP_DESC_VERSION_OFFSET = APP_DESC_OFFSET + 16


class TransferError(Exception):
    """The transfer failed; the message says why."""


def license_name(value):
    return LICENSE_NAMES[value] if 0 <= value < len(LICENSE_NAMES) else "unknown"


def format_mac(mac):
    return ":".join(f"{b:02x}" for b in mac)


def crc8(data):
    """CRC-8 over TYPE + LENGTH + PAYLOAD, as telemetry_crc8() computes it."""
    crc = 0
    for b in data:
        crc ^= b
        for _ in range(8):
            crc = ((crc << 1) ^ 0x31) & 0xFF if crc & 0x80 else (crc << 1) & 0xFF
    return crc


def frame(ptype, payload=b""):
    """telemetry_frame_build(): [0xAA 0x55][TYPE][LEN][PAYLOAD][CRC8]."""
    assert len(payload) <= MAX_PAYLOAD
    body = bytes([ptype, len(payload)]) + payload
    return bytes([START_1, START_2]) + body + bytes([crc8(body)])


def system_command(cmd, seq, args=b""):
    return frame(PKT_SYSTEM, bytes([cmd, seq]) + args)


class DashStream:
    """Splits what the dash sends into frames and log lines, like the exporter's
    DashStreamReader: a frame only starts at a line boundary, and a candidate
    whose TYPE is below 0x20 or whose LENGTH is over 64 is text after all."""

    LINE_MAX = 512

    def __init__(self):
        self.buf = bytearray()

    def feed(self, data):
        self.buf += data
        out = []
        while self.buf:
            if self.buf[0] == START_1:
                if len(self.buf) < 4:
                    break
                if self.buf[1] == START_2 and self.buf[2] >= DASH_TO_HOST_MIN and self.buf[3] <= MAX_PAYLOAD:
                    n = 4 + self.buf[3] + 1
                    if len(self.buf) < n:
                        break
                    raw = bytes(self.buf[:n])
                    del self.buf[:n]
                    if crc8(raw[2:-1]) == raw[-1]:
                        out.append(("frame", raw[2], raw[4:-1]))
                    continue  # a bad CRC is dropped whole; still at a boundary
            nl = self.buf.find(b"\n")
            if nl < 0:
                if len(self.buf) >= self.LINE_MAX:
                    out.append(("line", self.buf[: self.LINE_MAX].decode("utf-8", "replace")))
                    del self.buf[: self.LINE_MAX]
                    continue
                break
            text = self.buf[:nl].rstrip(b"\r").decode("utf-8", "replace")
            del self.buf[: nl + 1]
            if text.strip():
                out.append(("line", text))
        return out


def check_image(image):
    """The few checks a bench tool needs; the dash checks the rest."""
    if not image:
        raise TransferError("the file is empty")
    if image[0] != ESP_IMAGE_MAGIC:
        raise TransferError(f"not an ESP image: byte 0 is 0x{image[0]:02X}, not 0x{ESP_IMAGE_MAGIC:02X}")
    if len(image) > SLOT_SIZE:
        raise TransferError(f"{len(image)} bytes do not fit a {SLOT_SIZE // (1024 * 1024)} MB slot")
    if len(image) >= APP_DESC_VERSION_OFFSET + 32:
        (magic,) = struct.unpack_from("<I", image, APP_DESC_OFFSET)
        if magic == APP_DESC_MAGIC:
            raw = image[APP_DESC_VERSION_OFFSET : APP_DESC_VERSION_OFFSET + 32]
            return raw.split(b"\0", 1)[0].decode("ascii", "replace")
    return "unknown"


def check_certificate(cert):
    """The size is all this tool checks. Returns the certificate's MAC in hex,
    which goes to the dash's log as BEGIN's version."""
    if len(cert) != XFER_CERT_SIZE:
        raise TransferError(f"a certificate is {XFER_CERT_SIZE} bytes, this file is {len(cert)}")
    return bytes(cert[2:8]).hex()


def image_layout(image):
    """The partition layout the image boots on (telemetry_image_desc_t)."""
    if len(image) >= IMAGE_DESC_OFFSET + 8:
        magic, layout = struct.unpack_from("<IB", image, IMAGE_DESC_OFFSET)
        if magic == IMAGE_DESC_MAGIC:
            return layout
    return DEVINFO_LAYOUT_AB_OTA


def chunks(start, end):
    """60-byte DATA chunks from `start` to `end`, cut at every block boundary."""
    off = start
    while off < end:
        block_end = (off // XFER_BLOCK_SIZE + 1) * XFER_BLOCK_SIZE
        n = min(XFER_DATA_MAX, end - off, block_end - off)
        yield off, n
        off += n


def block_end_at_or_below(offset, size):
    """The block boundary an ACK for `offset` confirms: the end of the last block written."""
    return size if offset == size else offset - offset % XFER_BLOCK_SIZE


class Sender:
    def __init__(self, port, baud, image, sent_bytes, version, kind=XFER_KIND_FIRMWARE, stall_at=None):
        self.port = port
        self.baud = baud
        self.image = image  # what BEGIN's sha256 covers
        self.data = sent_bytes  # what goes on the wire (differs with --corrupt-at)
        self.size = len(image)
        self.version = version
        self.kind = kind
        self.stall_at = stall_at
        self.stream = DashStream()
        self.pending = []  # frames read but not handled yet, oldest first
        self.seq = random.randrange(256)
        self.last_progress = -1

    # ── link ──
    def write(self, data):
        self.port.write(data)

    def poll(self):
        """Read what is waiting; print log lines; return the frames, oldest first."""
        waiting = self.port.in_waiting
        data = self.port.read(waiting) if waiting else b""
        frames, self.pending = self.pending, []
        for kind, *rest in self.stream.feed(data):
            if kind == "line":
                print(f"dash: {rest[0]}", file=sys.stderr)
            else:
                frames.append((rest[0], rest[1]))
        return frames

    def wait_frame(self, types, timeout):
        """The first frame of one of `types`; the frames after it stay pending."""
        deadline = time.monotonic() + timeout
        while time.monotonic() < deadline:
            frames = self.poll()
            for i, (ptype, payload) in enumerate(frames):
                if ptype in types:
                    self.pending = frames[i + 1 :]
                    return ptype, payload
            time.sleep(0.001)
        return None

    def set_baud(self, baud):
        self.port.baudrate = baud

    # ── frames ──
    @staticmethod
    def parse_result(payload):
        if len(payload) < 5:
            raise TransferError(f"RESULT of {len(payload)} bytes")
        status, err = struct.unpack_from("<Bi", payload)
        return status, err

    @staticmethod
    def describe(status, err, kind=XFER_KIND_FIRMWARE):
        name = XFER_STATUS.get(status, f"status {status}")
        if kind == XFER_KIND_CERTIFICATE and status == XFER_ERR_IMAGE:
            return f"{name} ({license_name(err)})"
        return f"{name} (esp_err 0x{err & 0xFFFFFFFF:X})" if err else name

    def expected_crc(self, boundary):
        if boundary == 0:
            return 0
        start = (boundary - 1) - (boundary - 1) % XFER_BLOCK_SIZE
        return zlib.crc32(self.data[start:boundary]) & 0xFFFFFFFF

    def progress(self, acked):
        pct = acked * 100 // self.size
        if pct != self.last_progress:
            self.last_progress = pct
            print(f"\r  {acked} / {self.size} bytes ({pct}%)", end="", flush=True)

    # ── the transfer ──
    def check_layout(self):
        """An image boots only on the partition layout it was built for, and an
        update cannot change the dash's: refuse before ENTER_UPDATE."""
        self.port.reset_input_buffer()
        for _ in range(COMMAND_REPEATS):
            self.write(system_command(SYS_CMD_GET_INFO, self.seq))
        got = self.wait_frame({PKT_DEVICE_INFO}, LAYOUT_TIMEOUT_S)
        if got is None or len(got[1]) < DEVINFO_SIZE:
            raise TransferError(
                f"no DEVICE_INFO within {LAYOUT_TIMEOUT_S:.0f} s: is the dash running a firmware with update mode (#124)?"
            )
        dash, image = got[1][3], image_layout(self.image)
        if dash != image:
            raise TransferError(
                f"the image is for partition layout {image} and the dash has layout {dash}: "
                "an update cannot change it, the dash needs a cable flash (idf.py flash)"
            )

    def check_identity(self):
        """The certificate's counterpart of check_layout(): the dash must speak
        protocol 1.2, and the user sees which board and licence it has."""
        self.port.reset_input_buffer()
        for _ in range(COMMAND_REPEATS):
            self.write(system_command(SYS_CMD_GET_INFO, self.seq))
        got = self.wait_frame({PKT_DEVICE_INFO}, LAYOUT_TIMEOUT_S)
        if got is None:
            raise TransferError(
                f"no DEVICE_INFO within {LAYOUT_TIMEOUT_S:.0f} s: is the dash running a firmware with update mode (#124)?"
            )
        info = got[1]
        if len(info) < DEVINFO_IDENTITY_SIZE:
            raise TransferError("the dash's firmware predates protocol 1.2: it cannot take a certificate")
        mac = info[DEVINFO_LICENSE_OFFSET + 1 : DEVINFO_IDENTITY_SIZE]
        print(f"dash mac {format_mac(mac)}, licence {license_name(info[DEVINFO_LICENSE_OFFSET])}")
        if self.image[2:8] != mac:
            print(
                f"warning: the certificate is for mac {format_mac(self.image[2:8])}: the dash will refuse it (wrong_device)",
                file=sys.stderr,
            )

    def enter_update(self):
        self.port.reset_input_buffer()
        cmd = system_command(SYS_CMD_ENTER_UPDATE, self.seq, struct.pack("<I", self.baud))
        for _ in range(COMMAND_REPEATS):
            self.write(cmd)
        got = self.wait_frame({PKT_XFER_RESULT}, READY_TIMEOUT_S)
        if got is None:
            raise TransferError(
                f"no READY within {READY_TIMEOUT_S:.0f} s: is the dash running a firmware with update mode (#124)?"
            )
        status, err = self.parse_result(got[1])
        if status != XFER_READY:
            hint = ""
            if err == ESP_ERR_OTA_ROLLBACK_INVALID_STATE:
                hint = ": its running image is still PENDING_VERIFY, retry once its self-test passes (10 s after boot)"
            raise TransferError(f"the dash refused ENTER_UPDATE: {self.describe(status, err, self.kind)}{hint}")
        print(f"update mode at {self.baud} baud")
        self.set_baud(self.baud)
        time.sleep(BAUD_SETTLE_S)
        self.port.reset_input_buffer()
        self.stream = DashStream()

    def begin(self):
        version = self.version.encode("ascii", "replace")[:XFER_VERSION_LEN].ljust(XFER_VERSION_LEN, b"\0")
        payload = struct.pack("<BI32s16s", self.kind, self.size, hashlib.sha256(self.image).digest(), version)
        self.write(frame(PKT_XFER_BEGIN, payload))
        deadline = time.monotonic() + BEGIN_ACK_TIMEOUT_S
        while time.monotonic() < deadline:
            for ptype, p in self.poll():
                if ptype == PKT_XFER_RESULT:
                    status, err = self.parse_result(p)
                    hint = ""
                    if self.kind == XFER_KIND_CERTIFICATE and status == XFER_ERR_PROTOCOL:
                        hint = ": the dash's firmware does not take certificates (#165)"
                    raise TransferError(f"BEGIN refused: {self.describe(status, err, self.kind)}{hint}")
                if ptype == PKT_XFER_ACK and len(p) >= 8 and struct.unpack_from("<I", p)[0] == 0:
                    return
            time.sleep(0.001)
        raise TransferError(f"no ACK to BEGIN within {BEGIN_ACK_TIMEOUT_S:.0f} s")

    def send_range(self, start, end):
        out = bytearray()
        for off, n in chunks(start, end):
            out += frame(PKT_XFER_DATA, struct.pack("<I", off) + bytes(self.data[off : off + n]))
        if out:
            self.write(bytes(out))

    def transfer(self):
        window = XFER_WINDOW_BLOCKS * XFER_BLOCK_SIZE
        acked = 0  # every byte below is written and its block's CRC-32 matched
        sent = 0  # the next byte to send
        sent_hi = 0  # the highest byte sent so far
        # After a rewind, what was sent before it is still in flight, and each
        # resent block brings an ACK that looks like a gap. Only a gap past
        # everything sent before the last rewind rewinds again, so one rewind
        # never sets off the next; a second loss inside that range waits for
        # the ACK timeout.
        rewind_guard = -1
        last_ack_offset = 0
        last_ack_time = time.monotonic()
        resends = 0

        def rewind(offset):
            nonlocal sent, rewind_guard
            sent = offset
            rewind_guard = sent_hi

        def resend_from(offset, why):
            nonlocal resends, last_ack_time
            resends += 1
            if resends > MAX_RESENDS:
                self.write(frame(PKT_XFER_ABORT))
                raise TransferError(f"block at {acked}: {MAX_RESENDS} resends without progress ({why})")
            rewind(offset)
            last_ack_time = time.monotonic()

        while acked < self.size:
            limit = min(self.size, acked + window)
            if sent < limit:
                self.send_range(sent, limit)
                sent = limit
                sent_hi = max(sent_hi, sent)

            for ptype, p in self.poll():
                if ptype == PKT_XFER_RESULT:
                    raise TransferError(f"the dash aborted at {acked} bytes: {self.describe(*self.parse_result(p), self.kind)}")
                if ptype != PKT_XFER_ACK or len(p) < 8:
                    continue
                offset, crc = struct.unpack_from("<II", p)
                if offset > self.size:
                    continue
                last_ack_time = time.monotonic()
                boundary = block_end_at_or_below(offset, self.size)
                if crc != self.expected_crc(boundary):
                    resend_from(acked, f"CRC-32 0x{crc:08X} for the block ending at {boundary}")
                    continue
                if boundary > acked:
                    acked = boundary
                    resends = 0
                    self.progress(acked)
                # Not a fresh block ACK: the dash saw a gap, or answers a resend.
                # Resend from where it stands, unless an earlier rewind is still
                # in flight.
                if offset != boundary or offset == last_ack_offset:
                    if offset < sent and offset > rewind_guard:
                        rewind(max(offset, acked))
                last_ack_offset = offset

            if acked < self.size and time.monotonic() - last_ack_time > ACK_TIMEOUT_S:
                resend_from(acked, f"no ACK for {ACK_TIMEOUT_S:.0f} s")
            time.sleep(0.001)
        print()

    def end(self):
        self.write(frame(PKT_XFER_END))
        got = self.wait_frame({PKT_XFER_RESULT}, RESULT_TIMEOUT_S)
        if got is None:
            raise TransferError(f"no RESULT within {RESULT_TIMEOUT_S:.0f} s of END")
        status, err = self.parse_result(got[1])
        if status != XFER_OK:
            what = "certificate" if self.kind == XFER_KIND_CERTIFICATE else "image"
            raise TransferError(f"the dash rejected the {what}: {self.describe(status, err, self.kind)}")

    def stall(self):
        """Stop sending at stall_at, as a pulled cable would: the dash must time
        out and leave update mode by itself."""
        self.send_range(0, self.stall_at)
        print(f"stalled at {self.stall_at} of {self.size} bytes; waiting for the dash to time out")
        got = self.wait_frame({PKT_XFER_RESULT}, STALL_RESULT_TIMEOUT_S)
        if got is None:
            raise TransferError(f"no RESULT within {STALL_RESULT_TIMEOUT_S:.0f} s of the stall")
        status, err = self.parse_result(got[1])
        if status != XFER_ERR_TIMEOUT:
            raise TransferError(f"expected XFER_ERR_TIMEOUT, got {self.describe(status, err, self.kind)}")
        print("RESULT XFER_ERR_TIMEOUT: the dash left update mode by itself")
        return True

    def await_device_info(self):
        """The verdict on the new image. The dash reboots at 115200 and sends
        DEVICE_INFO at boot; ask again every few seconds in case one was missed.
        PENDING_VERIFY is no verdict: the image can still roll back when its
        self-test runs, 10 s after boot, so keep asking until the flag clears."""
        self.set_baud(BASE_BAUD)
        self.stream = DashStream()
        start = time.monotonic()
        next_ask = start + GET_INFO_EVERY_S
        pending_seen = False
        while time.monotonic() - start < DEVICE_INFO_TIMEOUT_S:
            for ptype, p in self.poll():
                if ptype == PKT_DEVICE_INFO and len(p) >= DEVINFO_SIZE:
                    _major, _minor, _schema, _layout, slot, flags = struct.unpack_from("<6B", p)
                    version = p[6:38].split(b"\0", 1)[0].decode("ascii", "replace")
                    if flags & DEVINFO_FLAG_ROLLED_BACK:
                        print(f"rolled back to {version}")
                        return False
                    if flags & DEVINFO_FLAG_PENDING_VERIFY:
                        if not pending_seen:
                            print(f"booted {version} on ota_{slot}, waiting for its self-test")
                            pending_seen = True
                        continue
                    print(f"installed {version} on ota_{slot}")
                    return True
            if time.monotonic() >= next_ask:
                self.seq = (self.seq + 1) & 0xFF
                for _ in range(COMMAND_REPEATS):
                    self.write(system_command(SYS_CMD_GET_INFO, self.seq))
                next_ask += GET_INFO_EVERY_S
            time.sleep(0.01)
        if pending_seen:
            print(f"still PENDING_VERIFY {DEVICE_INFO_TIMEOUT_S:.0f} s after the reboot: no verdict on the image", file=sys.stderr)
        else:
            print(f"no DEVICE_INFO within {DEVICE_INFO_TIMEOUT_S:.0f} s of the reboot", file=sys.stderr)
        return False

    def await_license(self):
        """The verdict on the certificate: the licence state the dash reports
        after rebooting at 115200. It sends DEVICE_INFO at boot; ask again every
        few seconds in case that one was missed."""
        self.set_baud(BASE_BAUD)
        self.stream = DashStream()
        start = time.monotonic()
        next_ask = start + GET_INFO_EVERY_S
        while time.monotonic() - start < DEVICE_INFO_TIMEOUT_S:
            for ptype, p in self.poll():
                if ptype == PKT_DEVICE_INFO and len(p) >= DEVINFO_IDENTITY_SIZE:
                    state = p[DEVINFO_LICENSE_OFFSET]
                    print(f"licence after the reboot: {license_name(state)}")
                    return state == LICENSE_VALID
            if time.monotonic() >= next_ask:
                self.seq = (self.seq + 1) & 0xFF
                for _ in range(COMMAND_REPEATS):
                    self.write(system_command(SYS_CMD_GET_INFO, self.seq))
                next_ask += GET_INFO_EVERY_S
            time.sleep(0.01)
        print(f"no DEVICE_INFO within {DEVICE_INFO_TIMEOUT_S:.0f} s of the reboot", file=sys.stderr)
        return False

    def run(self):
        certificate = self.kind == XFER_KIND_CERTIFICATE
        if certificate:
            self.check_identity()
        else:
            self.check_layout()
        self.enter_update()
        try:
            self.begin()
            if self.stall_at is not None:
                return self.stall()
            print(f"sending {self.size} bytes, version '{self.version}'")
            self.transfer()
            self.end()
        except KeyboardInterrupt:
            self.write(frame(PKT_XFER_ABORT))
            raise TransferError("interrupted; ABORT sent") from None
        finally:
            # After OK the dash reboots at 115200; after a failure it goes back to it.
            # A port that is gone (cable pulled) has no baud to restore.
            try:
                self.set_baud(BASE_BAUD)
            except (serial.SerialException, OSError):
                pass
        if certificate:
            print("RESULT XFER_OK: the dash stored the certificate and reboots")
            return self.await_license()
        print("RESULT XFER_OK: the dash reboots into the new image")
        return self.await_device_info()


def open_port(path):
    port = serial.Serial(path, BASE_BAUD, timeout=0, write_timeout=2)
    port.rts = False  # RTS first: RTS asserted alone holds the chip in reset
    port.dtr = False
    return port


def main(argv=None):
    parser = argparse.ArgumentParser(description=__doc__.split("\n\n", 1)[0])
    parser.add_argument("--port", required=True, help="the dash's serial port, e.g. /dev/ttyUSB0")
    parser.add_argument("--baud", type=int, default=921600, help="baud for the transfer (default 921600; 0 stays at 115200)")
    parser.add_argument("--corrupt-at", type=int, metavar="OFFSET", help="flip the byte at OFFSET after the SHA-256 is taken")
    parser.add_argument("--kind", choices=("firmware", "certificate"), default="firmware", help="what the file is")
    parser.add_argument("--stall-at", type=int, metavar="OFFSET", help="send the bytes below OFFSET, then nothing")
    parser.add_argument("image", help="the signed firmware image (fw/build/fw.bin) or a 108-byte certificate")
    args = parser.parse_args(argv)

    with open(args.image, "rb") as f:
        image = f.read()
    certificate = args.kind == "certificate"
    try:
        version = check_certificate(image) if certificate else check_image(image)
    except TransferError as e:
        print(f"{args.image}: {e}", file=sys.stderr)
        return 2
    if args.stall_at is not None and not 0 <= args.stall_at < len(image):
        print(f"--stall-at {args.stall_at} is outside the {len(image)}-byte file", file=sys.stderr)
        return 2
    sent = bytearray(image)
    if args.corrupt_at is not None:
        if not 0 <= args.corrupt_at < len(image):
            print(f"--corrupt-at {args.corrupt_at} is outside the {len(image)}-byte file", file=sys.stderr)
            return 2
        sent[args.corrupt_at] ^= 0xFF
        print(f"byte {args.corrupt_at} flipped after the SHA-256")

    try:
        port = open_port(args.port)
    except (serial.SerialException, OSError) as e:
        print(f"cannot open {args.port}: {e}", file=sys.stderr)
        return 1
    kind = XFER_KIND_CERTIFICATE if certificate else XFER_KIND_FIRMWARE
    sender = Sender(port, args.baud or BASE_BAUD, image, sent, version, kind=kind, stall_at=args.stall_at)
    try:
        return 0 if sender.run() else 1
    except TransferError as e:
        print(f"\nupdate failed: {e}", file=sys.stderr)
        return 1
    except (serial.SerialException, OSError) as e:
        print(f"\nupdate failed: serial port lost ({e})", file=sys.stderr)
        return 1
    finally:
        try:
            port.close()
        except (serial.SerialException, OSError):
            pass


if __name__ == "__main__":
    sys.exit(main())
