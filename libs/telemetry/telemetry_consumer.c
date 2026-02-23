/**
 * @file telemetry_consumer.c
 * @brief Byte-level state-machine parser for serial telemetry packets.
 */

#include "telemetry_consumer.h"
#include <string.h>

/* ── Parser states ────────────────────────────────────────────────────── */

typedef enum
{
  STATE_WAIT_START_1,
  STATE_WAIT_START_2,
  STATE_WAIT_TYPE,
  STATE_WAIT_LENGTH,
  STATE_READING_PAYLOAD,
  STATE_WAIT_CRC,
} parser_state_t;

/* ── Internal context ─────────────────────────────────────────────────── */

typedef struct
{
  /* State machine */
  parser_state_t state;
  telemetry_raw_packet_t pkt;
  uint8_t payload_idx;

  /* Decoded data */
  telemetry_snapshot_t snapshot;

  /* "New data" flags — set when data arrives, cleared on read */
  bool new_dashboard;
  bool new_timing;
} consumer_ctx_t;

static consumer_ctx_t ctx;

/* ── Forward declarations (private) ──────────────────────────────────── */

static telemetry_status_t process_packet(const telemetry_raw_packet_t *pkt);

/* ── Public API ───────────────────────────────────────────────────────── */

void telemetry_consumer_init(void)
{
  memset(&ctx, 0, sizeof(ctx));
  ctx.state = STATE_WAIT_START_1;
}

telemetry_status_t telemetry_consumer_feed_byte(uint8_t byte)
{
  switch (ctx.state)
  {

  /* ── Sync word ───────────────────────────────────────────────────── */
  case STATE_WAIT_START_1:
    if (byte == TELEMETRY_START_BYTE_1)
    {
      ctx.state = STATE_WAIT_START_2;
    }
    return TELEM_OK;

  case STATE_WAIT_START_2:
    if (byte == TELEMETRY_START_BYTE_2)
    {
      ctx.state = STATE_WAIT_TYPE;
    }
    else if (byte == TELEMETRY_START_BYTE_1)
    {
      /* Stay in START_2 — handles consecutive 0xAA bytes */
    }
    else
    {
      ctx.state = STATE_WAIT_START_1;
    }
    return TELEM_OK;

  /* ── Header fields ───────────────────────────────────────────────── */
  case STATE_WAIT_TYPE:
    ctx.pkt.type = byte;
    ctx.state = STATE_WAIT_LENGTH;
    return TELEM_OK;

  case STATE_WAIT_LENGTH:
    if (byte > TELEMETRY_MAX_PAYLOAD)
    {
      ctx.state = STATE_WAIT_START_1;
      ctx.snapshot.packets_errors++;
      return TELEM_ERR_OVERFLOW;
    }
    ctx.pkt.length = byte;
    ctx.payload_idx = 0;

    if (byte == 0)
    {
      /* Zero-length payload (e.g. heartbeat) → go straight to CRC */
      ctx.state = STATE_WAIT_CRC;
    }
    else
    {
      ctx.state = STATE_READING_PAYLOAD;
    }
    return TELEM_OK;

  /* ── Payload accumulation ────────────────────────────────────────── */
  case STATE_READING_PAYLOAD:
    ctx.pkt.payload[ctx.payload_idx++] = byte;
    if (ctx.payload_idx >= ctx.pkt.length)
    {
      ctx.state = STATE_WAIT_CRC;
    }
    return TELEM_OK;

  /* ── CRC validation & dispatch ───────────────────────────────────── */
  case STATE_WAIT_CRC:
  {
    ctx.pkt.crc = byte;
    ctx.state = STATE_WAIT_START_1; /* Always reset after CRC */

    /* Build the buffer that was CRC'd: TYPE + LENGTH + PAYLOAD */
    uint8_t crc_buf[2 + TELEMETRY_MAX_PAYLOAD];
    crc_buf[0] = ctx.pkt.type;
    crc_buf[1] = ctx.pkt.length;
    if (ctx.pkt.length > 0)
    {
      memcpy(&crc_buf[2], ctx.pkt.payload, ctx.pkt.length);
    }

    uint8_t expected_crc = telemetry_crc8(crc_buf, 2 + ctx.pkt.length);
    if (expected_crc != ctx.pkt.crc)
    {
      ctx.snapshot.packets_errors++;
      return TELEM_ERR_CRC;
    }

    return process_packet(&ctx.pkt);
  }

  default:
    ctx.state = STATE_WAIT_START_1;
    return TELEM_OK;
  }
}

/* ── "New data" checks ────────────────────────────────────────────────── */

bool telemetry_consumer_has_new_dashboard(void)
{
  if (ctx.new_dashboard)
  {
    ctx.new_dashboard = false;
    return true;
  }
  return false;
}

bool telemetry_consumer_has_new_timing(void)
{
  if (ctx.new_timing)
  {
    ctx.new_timing = false;
    return true;
  }
  return false;
}

/* ── Getters ──────────────────────────────────────────────────────────── */

const telemetry_snapshot_t *telemetry_consumer_get_snapshot(void)
{
  return &ctx.snapshot;
}

bool telemetry_consumer_get_dashboard(telemetry_dashboard_t *out)
{
  if (!ctx.snapshot.dashboard_valid || out == NULL)
  {
    return false;
  }
  memcpy(out, &ctx.snapshot.dashboard, sizeof(telemetry_dashboard_t));
  return true;
}

bool telemetry_consumer_get_timing(telemetry_timing_t *out)
{
  if (!ctx.snapshot.timing_valid || out == NULL)
  {
    return false;
  }
  memcpy(out, &ctx.snapshot.timing, sizeof(telemetry_timing_t));
  return true;
}

/* ── Private: dispatch a validated packet to the correct handler ──────── */

static telemetry_status_t process_packet(const telemetry_raw_packet_t *pkt)
{
  ctx.snapshot.packets_received++;

  switch ((telemetry_packet_type_t)pkt->type)
  {

  case TELEM_PKT_DASHBOARD:
    if (pkt->length >= sizeof(telemetry_dashboard_t))
    {
      memcpy(&ctx.snapshot.dashboard, pkt->payload,
             sizeof(telemetry_dashboard_t));
      ctx.snapshot.dashboard_valid = true;
      ctx.snapshot.dashboard_update_count++;
      ctx.new_dashboard = true;
    }
    return TELEM_PACKET_READY;

  case TELEM_PKT_TIMING:
    if (pkt->length >= sizeof(telemetry_timing_t))
    {
      memcpy(&ctx.snapshot.timing, pkt->payload, sizeof(telemetry_timing_t));
      ctx.snapshot.timing_valid = true;
      ctx.snapshot.timing_update_count++;
      ctx.new_timing = true;
    }
    return TELEM_PACKET_READY;

  case TELEM_PKT_HEARTBEAT:
    /* Heartbeat — no payload to decode, just count it */
    return TELEM_PACKET_READY;

  default:
    ctx.snapshot.packets_errors++;
    return TELEM_ERR_UNKNOWN_TYPE;
  }
}