/**
 * @file test_fw_update.c
 * @brief The bulk-transfer state machine (#124) against a RAM fake sink.
 *
 * The fake stands where the firmware's esp_ota_* sink stands: it records every
 * call, keeps what is written in a buffer the size of its capacity, and fails
 * any op on request. Every frame fw_update sends is captured, so each test
 * checks the wire as the host would see it. Time is passed in, never read.
 */

#include "fw_update.h"
#include "telemetry_protocol.h"
#include "unity.h"
#include "xfer_sha256.h"
#include <string.h>

#define CAPACITY (64u * 1024u)
#define MAX_SENT 64

/* ── Fake sink ────────────────────────────────────────────────────────── */

static struct {
	uint8_t slot[CAPACITY];
	uint32_t written;
	uint32_t begin_size;
	int begin_calls, write_calls, end_calls, abort_calls, set_boot_calls;
	esp_err_t begin_err, write_err, end_err, set_boot_err;
} s_sink;

static int s_user; /* only its address matters */

static esp_err_t fake_begin(void *user, uint32_t size) {
	TEST_ASSERT_EQUAL_PTR(&s_user, user);
	s_sink.begin_calls++;
	s_sink.begin_size = size;
	return s_sink.begin_err;
}

static esp_err_t fake_write(void *user, const uint8_t *data, size_t len) {
	TEST_ASSERT_EQUAL_PTR(&s_user, user);
	s_sink.write_calls++;
	if (s_sink.write_err != ESP_OK) {
		return s_sink.write_err;
	}
	TEST_ASSERT_TRUE_MESSAGE(s_sink.written + len <= CAPACITY, "write past the fake slot");
	memcpy(&s_sink.slot[s_sink.written], data, len);
	s_sink.written += (uint32_t)len;
	return ESP_OK;
}

static esp_err_t fake_end(void *user) {
	TEST_ASSERT_EQUAL_PTR(&s_user, user);
	s_sink.end_calls++;
	return s_sink.end_err;
}

static void fake_abort(void *user) {
	TEST_ASSERT_EQUAL_PTR(&s_user, user);
	s_sink.abort_calls++;
}

static esp_err_t fake_set_boot(void *user) {
	TEST_ASSERT_EQUAL_PTR(&s_user, user);
	s_sink.set_boot_calls++;
	return s_sink.set_boot_err;
}

/* ── Captured frames ──────────────────────────────────────────────────── */

typedef struct {
	uint8_t type;
	uint8_t len;
	uint8_t payload[TELEMETRY_MAX_PAYLOAD];
} sent_t;

static sent_t s_sent[MAX_SENT];
static int s_sent_count;
static int s_send_user;

static void fake_send(void *user, uint8_t type, const void *payload, uint8_t len) {
	TEST_ASSERT_EQUAL_PTR(&s_send_user, user);
	TEST_ASSERT_TRUE_MESSAGE(s_sent_count < MAX_SENT, "too many frames sent");
	TEST_ASSERT_TRUE(len <= TELEMETRY_MAX_PAYLOAD);
	s_sent[s_sent_count].type = type;
	s_sent[s_sent_count].len = len;
	memcpy(s_sent[s_sent_count].payload, payload, len);
	s_sent_count++;
}

static telemetry_xfer_ack_t sent_ack(int i) {
	TEST_ASSERT_TRUE(i < s_sent_count);
	TEST_ASSERT_EQUAL_HEX8(TELEM_PKT_XFER_ACK, s_sent[i].type);
	TEST_ASSERT_EQUAL_UINT8(sizeof(telemetry_xfer_ack_t), s_sent[i].len);
	telemetry_xfer_ack_t ack;
	memcpy(&ack, s_sent[i].payload, sizeof ack);
	return ack;
}

static telemetry_xfer_result_t sent_result(int i) {
	TEST_ASSERT_TRUE(i < s_sent_count);
	TEST_ASSERT_EQUAL_HEX8(TELEM_PKT_XFER_RESULT, s_sent[i].type);
	TEST_ASSERT_EQUAL_UINT8(sizeof(telemetry_xfer_result_t), s_sent[i].len);
	telemetry_xfer_result_t r;
	memcpy(&r, s_sent[i].payload, sizeof r);
	return r;
}

/* ── The machine under test, and the host's side of the wire ──────────── */

static fw_update_t s_u;
static uint8_t s_image[CAPACITY];

static const fw_update_sink_t SINKS[] = {
	{
		.kind = TELEM_XFER_KIND_FIRMWARE,
		.capacity = CAPACITY,
		.ops = {.begin = fake_begin,
				.write = fake_write,
				.end = fake_end,
				.abort = fake_abort,
				.set_boot = fake_set_boot,
				.user = &s_user},
	},
};

void setUp(void) {
	memset(&s_sink, 0, sizeof s_sink);
	memset(s_sent, 0, sizeof s_sent);
	s_sent_count = 0;
	for (uint32_t i = 0; i < CAPACITY; i++) {
		s_image[i] = (uint8_t)(i * 31u + (i >> 8));
	}
	const fw_update_config_t cfg = {
		.sinks = SINKS,
		.sink_count = sizeof SINKS / sizeof SINKS[0],
		.send = fake_send,
		.send_user = &s_send_user,
	};
	fw_update_init(&s_u, &cfg);
}
void tearDown(void) {}

static void sha_of(const uint8_t *data, uint32_t size, uint8_t out[32]) {
	xfer_sha256_t ctx;
	xfer_sha256_init(&ctx);
	xfer_sha256_update(&ctx, data, size);
	xfer_sha256_final(&ctx, out);
}

static void send_begin(uint8_t kind, uint32_t size, uint32_t now) {
	telemetry_xfer_begin_t b;
	memset(&b, 0, sizeof b);
	b.kind = kind;
	b.size = size;
	sha_of(s_image, size <= CAPACITY ? size : CAPACITY, b.sha256);
	strcpy(b.version, "fw-v1.2.3");
	fw_update_on_frame(&s_u, TELEM_PKT_XFER_BEGIN, (const uint8_t *)&b, sizeof b, now);
}

static void send_data(uint32_t offset, uint32_t n, uint32_t now) {
	telemetry_xfer_data_t d;
	d.offset = offset;
	memcpy(d.data, &s_image[offset], n);
	fw_update_on_frame(&s_u, TELEM_PKT_XFER_DATA, (const uint8_t *)&d, (uint8_t)(TELEM_XFER_DATA_HEADER + n), now);
}

/* Every chunk from @p from up to @p to, TELEM_XFER_DATA_MAX at a time. */
static void send_range(uint32_t from, uint32_t to, uint32_t now) {
	for (uint32_t off = from; off < to; off += TELEM_XFER_DATA_MAX) {
		uint32_t n = to - off < TELEM_XFER_DATA_MAX ? to - off : TELEM_XFER_DATA_MAX;
		send_data(off, n, now);
	}
}

static void send_end(uint32_t now) { fw_update_on_frame(&s_u, TELEM_PKT_XFER_END, NULL, 0, now); }

/* ── Happy path ───────────────────────────────────────────────────────── */

void test_init_is_idle_and_sends_nothing(void) {
	TEST_ASSERT_EQUAL(FW_UPDATE_IDLE, fw_update_state(&s_u));
	TEST_ASSERT_EQUAL_INT(0, s_sent_count);
}

void test_frames_before_start_are_ignored(void) {
	send_begin(TELEM_XFER_KIND_FIRMWARE, 100, 0);
	send_data(0, 10, 0);
	send_end(0);
	fw_update_tick(&s_u, 10000);
	TEST_ASSERT_EQUAL(FW_UPDATE_IDLE, fw_update_state(&s_u));
	TEST_ASSERT_EQUAL_INT(0, s_sink.begin_calls);
	TEST_ASSERT_EQUAL_INT(0, s_sent_count);
}

void test_start_sends_ready(void) {
	fw_update_start(&s_u, 0);
	TEST_ASSERT_EQUAL(FW_UPDATE_PREPARE, fw_update_state(&s_u));
	TEST_ASSERT_EQUAL_INT(1, s_sent_count);
	telemetry_xfer_result_t r = sent_result(0);
	TEST_ASSERT_EQUAL_UINT8(XFER_READY, r.status);
	TEST_ASSERT_EQUAL_INT32(0, r.err);
}

void test_begin_opens_the_sink_and_acks_offset_zero(void) {
	fw_update_start(&s_u, 0);
	send_begin(TELEM_XFER_KIND_FIRMWARE, 5000, 10);

	TEST_ASSERT_EQUAL(FW_UPDATE_RECEIVING, fw_update_state(&s_u));
	TEST_ASSERT_EQUAL_INT(1, s_sink.begin_calls);
	TEST_ASSERT_EQUAL_UINT32(5000, s_sink.begin_size);
	TEST_ASSERT_EQUAL_INT(2, s_sent_count);
	telemetry_xfer_ack_t ack = sent_ack(1);
	TEST_ASSERT_EQUAL_UINT32(0, ack.next_offset);
	TEST_ASSERT_EQUAL_HEX32(0, ack.block_crc32);
}

void test_in_order_image_lands_byte_equal_with_an_ack_per_block(void) {
	const uint32_t size = 3 * TELEM_XFER_BLOCK_SIZE + 123;
	fw_update_start(&s_u, 0);
	send_begin(TELEM_XFER_KIND_FIRMWARE, size, 0);
	s_sent_count = 0; /* READY and ACK(0) checked above */

	send_range(0, size, 100);

	/* One write and one ACK per block; the last block is the 123-byte tail. */
	TEST_ASSERT_EQUAL_INT(4, s_sink.write_calls);
	TEST_ASSERT_EQUAL_INT(4, s_sent_count);
	const uint32_t ends[] = {4096, 8192, 12288, size};
	uint32_t start = 0;
	for (int i = 0; i < 4; i++) {
		telemetry_xfer_ack_t ack = sent_ack(i);
		TEST_ASSERT_EQUAL_UINT32(ends[i], ack.next_offset);
		TEST_ASSERT_EQUAL_HEX32(telemetry_crc32(&s_image[start], ends[i] - start), ack.block_crc32);
		start = ends[i];
	}
	TEST_ASSERT_EQUAL_UINT32(size, s_sink.written);
	TEST_ASSERT_EQUAL_HEX8_ARRAY(s_image, s_sink.slot, size);
	TEST_ASSERT_EQUAL_INT(0, s_sink.end_calls); /* not before END */

	send_end(200);
	TEST_ASSERT_EQUAL_INT(1, s_sink.end_calls);
	TEST_ASSERT_EQUAL_INT(1, s_sink.set_boot_calls);
	TEST_ASSERT_EQUAL_INT(0, s_sink.abort_calls);
	TEST_ASSERT_EQUAL_INT(5, s_sent_count);
	TEST_ASSERT_EQUAL_UINT8(XFER_OK, sent_result(4).status);
	TEST_ASSERT_EQUAL(FW_UPDATE_DONE, fw_update_state(&s_u));
	TEST_ASSERT_EQUAL(XFER_OK, fw_update_status(&s_u));
}

void test_image_of_exactly_one_block(void) {
	fw_update_start(&s_u, 0);
	send_begin(TELEM_XFER_KIND_FIRMWARE, TELEM_XFER_BLOCK_SIZE, 0);
	send_range(0, TELEM_XFER_BLOCK_SIZE, 0);
	send_end(0);
	TEST_ASSERT_EQUAL_INT(1, s_sink.write_calls);
	TEST_ASSERT_EQUAL(FW_UPDATE_DONE, fw_update_state(&s_u));
}

void test_repeated_chunk_changes_nothing(void) {
	const uint32_t size = 2 * TELEM_XFER_BLOCK_SIZE;
	fw_update_start(&s_u, 0);
	send_begin(TELEM_XFER_KIND_FIRMWARE, size, 0);
	send_range(0, TELEM_XFER_BLOCK_SIZE + 120, 0);
	const int sent = s_sent_count;
	const int writes = s_sink.write_calls;

	/* Inside the open block, and inside the block already written. */
	send_data(TELEM_XFER_BLOCK_SIZE + 60, 60, 0);
	send_data(0, 60, 0);
	send_data(60, 60, 0);

	TEST_ASSERT_EQUAL_INT(sent, s_sent_count);
	TEST_ASSERT_EQUAL_INT(writes, s_sink.write_calls);
	TEST_ASSERT_EQUAL(FW_UPDATE_RECEIVING, fw_update_state(&s_u));

	send_range(TELEM_XFER_BLOCK_SIZE + 120, size, 0);
	send_end(0);
	TEST_ASSERT_EQUAL_HEX8_ARRAY(s_image, s_sink.slot, size);
	TEST_ASSERT_EQUAL(FW_UPDATE_DONE, fw_update_state(&s_u));
}

void test_out_of_order_chunk_is_dropped_and_acks_the_expected_offset_once(void) {
	const uint32_t size = 2 * TELEM_XFER_BLOCK_SIZE;
	fw_update_start(&s_u, 0);
	send_begin(TELEM_XFER_KIND_FIRMWARE, size, 0);
	send_range(0, TELEM_XFER_BLOCK_SIZE, 0); /* block 0 written and acked */
	const uint32_t block0_crc = telemetry_crc32(s_image, TELEM_XFER_BLOCK_SIZE);
	send_data(TELEM_XFER_BLOCK_SIZE, 60, 0);
	s_sent_count = 0;

	/* The chunk at +60 is lost: the next two arrive past the gap. */
	send_data(TELEM_XFER_BLOCK_SIZE + 120, 60, 0);
	TEST_ASSERT_EQUAL_INT(1, s_sent_count);
	telemetry_xfer_ack_t ack = sent_ack(0);
	TEST_ASSERT_EQUAL_UINT32(TELEM_XFER_BLOCK_SIZE + 60, ack.next_offset);
	TEST_ASSERT_EQUAL_HEX32(block0_crc, ack.block_crc32);

	send_data(TELEM_XFER_BLOCK_SIZE + 180, 60, 0);
	TEST_ASSERT_EQUAL_INT(1, s_sent_count); /* once per gap */

	/* The host resends from the expected offset. */
	send_range(TELEM_XFER_BLOCK_SIZE + 60, size, 0);
	TEST_ASSERT_EQUAL_INT(2, s_sent_count);
	TEST_ASSERT_EQUAL_UINT32(size, sent_ack(1).next_offset);

	send_end(0);
	TEST_ASSERT_EQUAL_HEX8_ARRAY(s_image, s_sink.slot, size);
	TEST_ASSERT_EQUAL(FW_UPDATE_DONE, fw_update_state(&s_u));
}

void test_a_second_gap_acks_again(void) {
	fw_update_start(&s_u, 0);
	send_begin(TELEM_XFER_KIND_FIRMWARE, TELEM_XFER_BLOCK_SIZE, 0);
	s_sent_count = 0;
	send_data(120, 60, 0); /* gap at 0 */
	send_data(0, 60, 0);   /* gap closed */
	send_data(180, 60, 0); /* new gap at 60 */
	TEST_ASSERT_EQUAL_INT(2, s_sent_count);
	TEST_ASSERT_EQUAL_UINT32(0, sent_ack(0).next_offset);
	TEST_ASSERT_EQUAL_UINT32(60, sent_ack(1).next_offset);
}

void test_frames_after_done_are_ignored(void) {
	fw_update_start(&s_u, 0);
	send_begin(TELEM_XFER_KIND_FIRMWARE, 100, 0);
	send_range(0, 100, 0);
	send_end(0);
	const int sent = s_sent_count;
	send_begin(TELEM_XFER_KIND_FIRMWARE, 100, 0);
	fw_update_tick(&s_u, 100000);
	TEST_ASSERT_EQUAL_INT(sent, s_sent_count);
	TEST_ASSERT_EQUAL_INT(1, s_sink.begin_calls);
	TEST_ASSERT_EQUAL(FW_UPDATE_DONE, fw_update_state(&s_u));
}

int main(void) {
	UNITY_BEGIN();
	RUN_TEST(test_init_is_idle_and_sends_nothing);
	RUN_TEST(test_frames_before_start_are_ignored);
	RUN_TEST(test_start_sends_ready);
	RUN_TEST(test_begin_opens_the_sink_and_acks_offset_zero);
	RUN_TEST(test_in_order_image_lands_byte_equal_with_an_ack_per_block);
	RUN_TEST(test_image_of_exactly_one_block);
	RUN_TEST(test_repeated_chunk_changes_nothing);
	RUN_TEST(test_out_of_order_chunk_is_dropped_and_acks_the_expected_offset_once);
	RUN_TEST(test_a_second_gap_acks_again);
	RUN_TEST(test_frames_after_done_are_ignored);
	return UNITY_END();
}
