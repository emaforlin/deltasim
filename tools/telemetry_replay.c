/**
 * @file telemetry_replay.c
 * @brief Replays a .trec telemetry recording (captured by the telemetry
 *        exporter's `--record <path>` flag) onto a serial device, byte
 *        for byte, preserving the original packet timing by default.
 *
 * Intended target is a socat pty pair, mirroring how
 * simulation/src/telemetry_injector.c already reads `--serial <pty>`:
 *
 *   socat -d -d pty,raw,echo=0 pty,raw,echo=0
 *   ./build/bin/telemetry_replay session.trec /dev/pts/4 &
 *   make sim SERIAL=/dev/pts/3
 *
 * See docs/e2e-test-plan.md (L2/L3) for the full workflow. This tool does
 * not configure termios on the target device, same as telemetry_injector.c
 * — point it at a pty, or a hardware tty you've already put in raw mode
 * (e.g. `stty -F /dev/ttyUSB0 raw 115200`).
 *
 * Recording format (all integers little-endian):
 *   header: "TREC" (4B) + version (1B) + reserved (3B)
 *   entry*: timestamp_ms (u32, relative to first entry) + length (u16)
 *           + raw framed packet bytes (length)
 */

#define _POSIX_C_SOURCE 199309L

#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <time.h>

#define MAX_PACKET 512

static void sleep_ms(uint32_t ms) {
	struct timespec ts;
	ts.tv_sec = ms / 1000;
	ts.tv_nsec = (long)(ms % 1000) * 1000000L;
	nanosleep(&ts, NULL);
}

static int replay_once(const char *rec_path, FILE *out, int fast) {
	FILE *in = fopen(rec_path, "rb");
	if (!in) {
		perror("open recording");
		return -1;
	}

	uint8_t header[8];
	if (fread(header, 1, sizeof(header), in) != sizeof(header) ||
	    memcmp(header, "TREC", 4) != 0) {
		fprintf(stderr, "not a valid .trec recording: %s\n", rec_path);
		fclose(in);
		return -1;
	}

	uint32_t prev_ts = 0;
	size_t packet_count = 0;
	uint8_t entry_header[6];
	uint8_t buf[MAX_PACKET];

	while (fread(entry_header, 1, sizeof(entry_header), in) == sizeof(entry_header)) {
		uint32_t ts_ms;
		uint16_t len;
		memcpy(&ts_ms, &entry_header[0], sizeof(ts_ms));
		memcpy(&len, &entry_header[4], sizeof(len));

		if (len > sizeof(buf) || fread(buf, 1, len, in) != len) {
			fprintf(stderr, "truncated recording at packet %zu\n", packet_count);
			break;
		}

		if (!fast && ts_ms > prev_ts) {
			sleep_ms(ts_ms - prev_ts);
		}
		prev_ts = ts_ms;

		fwrite(buf, 1, len, out);
		fflush(out);
		packet_count++;
	}

	fprintf(stderr, "replayed %zu packets from %s\n", packet_count, rec_path);
	fclose(in);
	return 0;
}

int main(int argc, char **argv) {
	if (argc < 3) {
		fprintf(stderr, "usage: %s <recording.trec> <serial_device> [--fast] [--loop]\n", argv[0]);
		return 1;
	}

	const char *rec_path = argv[1];
	const char *dev_path = argv[2];
	int fast = 0, loop = 0;
	for (int i = 3; i < argc; i++) {
		if (strcmp(argv[i], "--fast") == 0) fast = 1;
		if (strcmp(argv[i], "--loop") == 0) loop = 1;
	}

	FILE *out = fopen(dev_path, "wb");
	if (!out) {
		perror("open serial device");
		return 1;
	}
	setvbuf(out, NULL, _IONBF, 0);

	int rc = 0;
	do {
		rc = replay_once(rec_path, out, fast);
	} while (loop && rc == 0);

	fclose(out);
	return rc == 0 ? 0 : 1;
}
