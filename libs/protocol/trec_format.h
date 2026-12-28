/* SPDX-License-Identifier: MIT */
/**
 * @file trec_format.h
 * @brief The .trec telemetry recording format: the one definition the
 *        exporter's Recorder (writer) and tools/telemetry_replay (reader)
 *        both build against.
 *
 * A recording is the framed packets exactly as they went out over serial,
 * each tagged with when it was sent. All integers are little-endian.
 *
 * ┌──────────┬─────────┬─────────────┐
 * │ "TREC"   │ VERSION │ RESERVED(3) │   file header, 8B
 * └──────────┴─────────┴─────────────┘
 * ┌──────────────┬────────┬─────────────────────┐
 * │ TIMESTAMP_MS │ LENGTH │ PACKET(LENGTH)      │   entry, repeated to EOF
 * │ u32          │ u16    │ raw framed bytes    │
 * └──────────────┴────────┴─────────────────────┘
 *
 * - TIMESTAMP_MS: milliseconds since the recording started.
 * - LENGTH:       1..TREC_MAX_ENTRY_LEN.
 * - RESERVED:     written as zero, ignored on read.
 *
 * The encode/decode helpers work on buffers; the read helpers wrap them
 * around a FILE*.
 */

#ifndef TREC_FORMAT_H
#define TREC_FORMAT_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#ifdef __cplusplus
extern "C" {
#endif

/* ── Layout ───────────────────────────────────────────────────────────── */

#define TREC_MAGIC "TREC"
#define TREC_MAGIC_SIZE 4
#define TREC_FORMAT_VERSION 1
#define TREC_FILE_HEADER_SIZE 8	 /* MAGIC(4) + VERSION(1) + RESERVED(3)    */
#define TREC_ENTRY_HEADER_SIZE 6 /* TIMESTAMP_MS(4) + LENGTH(2)            */
#define TREC_MAX_ENTRY_LEN 0xFFFF

/* ── Encode / decode ──────────────────────────────────────────────────── */

static inline void trec_encode_file_header(uint8_t out[TREC_FILE_HEADER_SIZE]) {
	memset(out, 0, TREC_FILE_HEADER_SIZE);
	memcpy(out, TREC_MAGIC, TREC_MAGIC_SIZE);
	out[TREC_MAGIC_SIZE] = TREC_FORMAT_VERSION;
}

/** True when the magic matches and the version is one this build reads. */
static inline bool trec_check_file_header(const uint8_t in[TREC_FILE_HEADER_SIZE]) {
	return memcmp(in, TREC_MAGIC, TREC_MAGIC_SIZE) == 0 &&
	       in[TREC_MAGIC_SIZE] == TREC_FORMAT_VERSION;
}

static inline void trec_encode_entry_header(uint8_t out[TREC_ENTRY_HEADER_SIZE],
					    uint32_t ts_ms, uint16_t len) {
	out[0] = (uint8_t)(ts_ms);
	out[1] = (uint8_t)(ts_ms >> 8);
	out[2] = (uint8_t)(ts_ms >> 16);
	out[3] = (uint8_t)(ts_ms >> 24);
	out[4] = (uint8_t)(len);
	out[5] = (uint8_t)(len >> 8);
}

static inline void trec_decode_entry_header(const uint8_t in[TREC_ENTRY_HEADER_SIZE],
					    uint32_t *ts_ms, uint16_t *len) {
	*ts_ms = (uint32_t)in[0] | ((uint32_t)in[1] << 8) |
		 ((uint32_t)in[2] << 16) | ((uint32_t)in[3] << 24);
	*len = (uint16_t)(in[4] | (in[5] << 8));
}

/* ── Reading a file ───────────────────────────────────────────────────── */

typedef enum {
	TREC_READ_OK,	     /**< One entry read into the caller's buffer      */
	TREC_READ_END,	     /**< Clean end of file, between entries           */
	TREC_READ_CORRUPT,   /**< File ends inside an entry, or LENGTH is 0    */
	TREC_READ_TOO_LONG,  /**< LENGTH exceeds the caller's buffer           */
} trec_read_result_t;

/** Read and check the file header. False on a short read or a bad header. */
static inline bool trec_read_file_header(FILE *in) {
	uint8_t header[TREC_FILE_HEADER_SIZE];
	return fread(header, 1, sizeof(header), in) == sizeof(header) &&
	       trec_check_file_header(header);
}

/**
 * Read the next entry: its timestamp, and its packet into buf (cap bytes).
 * *len is set whenever the entry header was read, so the caller can report
 * the size that did not fit on TREC_READ_TOO_LONG.
 */
static inline trec_read_result_t trec_read_entry(FILE *in, uint32_t *ts_ms, uint8_t *buf,
						 size_t cap, uint16_t *len) {
	uint8_t header[TREC_ENTRY_HEADER_SIZE];
	size_t got = fread(header, 1, sizeof(header), in);
	if (got == 0) {
		return TREC_READ_END;
	}
	if (got != sizeof(header)) {
		return TREC_READ_CORRUPT;
	}
	trec_decode_entry_header(header, ts_ms, len);
	if (*len == 0) {
		return TREC_READ_CORRUPT;
	}
	if (*len > cap) {
		return TREC_READ_TOO_LONG;
	}
	if (fread(buf, 1, *len, in) != *len) {
		return TREC_READ_CORRUPT;
	}
	return TREC_READ_OK;
}

#ifdef __cplusplus
}
#endif

#endif /* TREC_FORMAT_H */
