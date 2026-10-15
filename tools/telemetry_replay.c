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
 * See docs/guides/e2e-test-plan.md (L2/L3) for the full workflow. This tool does
 * not configure termios on the target device, same as telemetry_injector.c
 * — point it at a pty, or a hardware tty you've already put in raw mode
 * (e.g. `stty -F /dev/ttyUSB0 raw 115200`).
 *
 * The recording format, and the reader used here, are in
 * libs/protocol/trec_format.h.
 */

#define _POSIX_C_SOURCE 199309L

#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <time.h>

#include "telemetry_protocol.h"
#include "trec_format.h"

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

	if (!trec_read_file_header(in)) {
		fprintf(stderr, "not a valid .trec recording (or not version %d): %s\n",
			TREC_FORMAT_VERSION, rec_path);
		fclose(in);
		return -1;
	}

	uint32_t prev_ts = 0;
	size_t packet_count = 0;
	uint8_t buf[TELEMETRY_MAX_FRAME_SIZE]; /* what the exporter records */
	uint32_t ts_ms;
	uint16_t len;
	trec_read_result_t res;

	while ((res = trec_read_entry(in, &ts_ms, buf, sizeof(buf), &len)) == TREC_READ_OK) {
		if (!fast && ts_ms > prev_ts) {
			sleep_ms(ts_ms - prev_ts);
		}
		prev_ts = ts_ms;

		fwrite(buf, 1, len, out);
		fflush(out);
		packet_count++;
	}

	if (res == TREC_READ_CORRUPT) {
		fprintf(stderr, "corrupt ortruncated recording at packet %zu\n", packet_count);
	} else if (res == TREC_READ_TOO_LONG) {
		fprintf(stderr, "packet %zu is %u bytes, larger than any telemetry packet (%d)\n",
			packet_count, (unsigned)len, TELEMETRY_MAX_FRAME_SIZE);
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
