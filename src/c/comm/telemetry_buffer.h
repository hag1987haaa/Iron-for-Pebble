#pragma once

#include <pebble.h>

#define TELEMETRY_BATCH_VERSION 1
#define TELEMETRY_BATCH_HEADER_SIZE 8
#define TELEMETRY_MAX_SAMPLES_PER_PACKET 100

#define TELEMETRY_FLAG_HAS_MORE     (1 << 0)
#define TELEMETRY_FLAG_LIVE         (1 << 1)
#define TELEMETRY_FLAG_FROM_PERSIST (1 << 2)

typedef struct __attribute__((__packed__)) {
    uint8_t hr;          // 0 = unavailable/invalid, 30..250 = bpm
    uint8_t step_delta;  // Steps in this slot's interval (clamped 0..255)
} TelemetrySlot;

void telemetry_buffer_init(void);
void telemetry_buffer_deinit(void);

// Push a 1Hz sample into the unified transmit/offline ring buffer.
// Automatically applies 2:1 adaptive downsampling when full.
void telemetry_buffer_push(uint32_t timestamp, uint8_t hr, uint8_t step_delta);

// Returns total buffered slots currently waiting to be sent.
uint16_t telemetry_buffer_count(void);

// Returns current sampling interval in seconds (1, 2, 4, ..., 64).
uint8_t telemetry_buffer_get_interval(void);

// Returns the exclusive end timestamp (s_base_ts + count * interval), or 0 if empty.
uint32_t telemetry_buffer_get_end_ts(void);

// Builds a wire-format batch packet from the head of the buffer into out_buf.
// Returns total packet length in bytes (0 if buffer is empty), and writes the
// number of slots included to *out_slot_count.
size_t telemetry_buffer_peek_packet(
    uint8_t *out_buf,
    size_t max_buf_size,
    uint8_t latest_hr,
    uint16_t *out_slot_count
);

// Consumes slot_count slots from the head after AppMessage ACK.
void telemetry_buffer_consume(uint16_t slot_count);

// Clears all buffered data (and persisted backup if any).
void telemetry_buffer_clear(void);

// Saves/loads unsent buffered data to/from Persistent Storage (with adaptive downsampling if needed).
void telemetry_buffer_save_to_persist(void);
void telemetry_buffer_load_from_persist(void);
