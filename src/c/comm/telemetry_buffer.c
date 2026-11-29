#include "telemetry_buffer.h"
#include "../app_state.h"
#include <string.h>

#if !IRON_OFFLINE_BUFFER_ENABLED
#define TELEMETRY_BUFFER_ENABLED 0
#else
#define TELEMETRY_BUFFER_ENABLED 1
// emery / gabbro / flint: 3,600 slots * 2 bytes = 7,200 bytes (60 min @ 1s, 120 min @ 2s, 240 min @ 4s...)
#define TELEMETRY_MAX_SLOTS 3600
#endif

#if TELEMETRY_BUFFER_ENABLED

#define TELEMETRY_PERSIST_MAGIC 0x49525442u // "IRTB"
#define TELEMETRY_PERSIST_MAX_CHUNKS 8
#define TELEMETRY_PERSIST_SLOTS_PER_CHUNK 128 // 128 * 2B = 256B (Pebble persist key max)
#define TELEMETRY_PERSIST_MAX_SLOTS (TELEMETRY_PERSIST_MAX_CHUNKS * TELEMETRY_PERSIST_SLOTS_PER_CHUNK) // 1024 slots

typedef struct __attribute__((__packed__)) {
    uint32_t magic;
    uint32_t base_ts;
    uint16_t count;
    uint8_t interval_sec;
    uint8_t chunk_count;
} TelemetryPersistMeta;

static TelemetrySlot s_slots[TELEMETRY_MAX_SLOTS];
static uint32_t s_base_ts = 0;
static uint16_t s_count = 0;
static uint8_t s_interval_sec = 1;
static bool s_from_persist = false;

// Sub-interval accumulator used when s_interval_sec > 1
static uint8_t s_accum_ticks = 0;
static uint16_t s_accum_hr_sum = 0;
static uint8_t s_accum_hr_cnt = 0;
static uint16_t s_accum_steps = 0;
static uint32_t s_accum_start_ts = 0;

static void reset_accumulator(void) {
    s_accum_ticks = 0;
    s_accum_hr_sum = 0;
    s_accum_hr_cnt = 0;
    s_accum_steps = 0;
    s_accum_start_ts = 0;
}

static void delete_persist_data(void) {
    if (persist_exists(PK_TELEMETRY_META)) {
        persist_delete(PK_TELEMETRY_META);
    }
    for (int i = 0; i < TELEMETRY_PERSIST_MAX_CHUNKS; i++) {
        uint32_t key = PK_TELEMETRY_DATA_BASE + (uint32_t)i;
        if (persist_exists(key)) {
            persist_delete(key);
        }
    }
}

// In-place 2:1 downsampling: halves s_count and doubles s_interval_sec.
static bool compact_halve(void) {
    if (s_interval_sec >= 64 || s_count < 2) {
        return false;
    }
    uint16_t pairs = s_count / 2;
    for (uint16_t i = 0; i < pairs; i++) {
        TelemetrySlot a = s_slots[i * 2];
        TelemetrySlot b = s_slots[i * 2 + 1];
        uint8_t merged_hr;
        if (a.hr > 0 && b.hr > 0) {
            merged_hr = (uint8_t)(((uint16_t)a.hr + (uint16_t)b.hr) / 2);
        } else {
            merged_hr = (a.hr > 0) ? a.hr : b.hr;
        }
        uint16_t merged_steps = (uint16_t)a.step_delta + (uint16_t)b.step_delta;
        s_slots[i].hr = merged_hr;
        s_slots[i].step_delta = (merged_steps > 255) ? 255 : (uint8_t)merged_steps;
    }
    // Preserve trailing odd sample if any
    if (s_count & 1) {
        s_slots[pairs] = s_slots[s_count - 1];
        pairs++;
    }
    s_count = pairs;
    s_interval_sec = (uint8_t)(s_interval_sec * 2);
    return true;
}

static void append_slot(uint32_t slot_ts, uint8_t hr, uint8_t step_delta) {
    if (s_count == 0) {
        s_base_ts = slot_ts;
        s_interval_sec = 1;
        s_from_persist = false;
    }

    if (s_count >= TELEMETRY_MAX_SLOTS) {
        if (!compact_halve()) {
            // Already at max interval (64s -> >64h). Drop oldest slot.
            memmove(&s_slots[0], &s_slots[1], (TELEMETRY_MAX_SLOTS - 1) * sizeof(TelemetrySlot));
            s_count = TELEMETRY_MAX_SLOTS - 1;
            s_base_ts += s_interval_sec;
        }
    }

    s_slots[s_count].hr = hr;
    s_slots[s_count].step_delta = step_delta;
    s_count++;
}

static void flush_accumulator_to_slot(void) {
    if (s_accum_ticks == 0) return;
    uint8_t avg_hr = (s_accum_hr_cnt > 0) ? (uint8_t)(s_accum_hr_sum / s_accum_hr_cnt) : 0;
    uint8_t steps = (s_accum_steps > 255) ? 255 : (uint8_t)s_accum_steps;
    uint32_t ts = s_accum_start_ts;
    reset_accumulator();
    append_slot(ts, avg_hr, steps);
}

void telemetry_buffer_init(void) {
    s_base_ts = 0;
    s_count = 0;
    s_interval_sec = 1;
    s_from_persist = false;
    reset_accumulator();
    telemetry_buffer_load_from_persist();
}

void telemetry_buffer_deinit(void) {
    telemetry_buffer_save_to_persist();
}

void telemetry_buffer_push(uint32_t timestamp, uint8_t hr, uint8_t step_delta) {
    if (s_interval_sec <= 1) {
        append_slot(timestamp, hr, step_delta);
        return;
    }

    if (s_accum_ticks == 0) {
        s_accum_start_ts = timestamp;
    }
    s_accum_ticks++;
    if (hr > 0) {
        s_accum_hr_sum += hr;
        s_accum_hr_cnt++;
    }
    s_accum_steps += step_delta;

    if (s_accum_ticks >= s_interval_sec) {
        flush_accumulator_to_slot();
    }
}

uint16_t telemetry_buffer_count(void) {
    return s_count;
}

uint8_t telemetry_buffer_get_interval(void) {
    return s_interval_sec;
}

uint32_t telemetry_buffer_get_end_ts(void) {
    if (s_count == 0) return 0;
    return s_base_ts + (uint32_t)s_count * (uint32_t)s_interval_sec;
}

size_t telemetry_buffer_peek_packet(
    uint8_t *out_buf,
    size_t max_buf_size,
    uint8_t latest_hr,
    uint16_t *out_slot_count
) {
    if (!out_buf || max_buf_size < TELEMETRY_BATCH_HEADER_SIZE + sizeof(TelemetrySlot) || s_count == 0) {
        if (out_slot_count) *out_slot_count = 0;
        return 0;
    }

    size_t max_slots_by_buf = (max_buf_size - TELEMETRY_BATCH_HEADER_SIZE) / sizeof(TelemetrySlot);
    uint16_t count = s_count;
    if (count > TELEMETRY_MAX_SAMPLES_PER_PACKET) {
        count = TELEMETRY_MAX_SAMPLES_PER_PACKET;
    }
    if (count > (uint16_t)max_slots_by_buf) {
        count = (uint16_t)max_slots_by_buf;
    }
    if (count == 0) {
        if (out_slot_count) *out_slot_count = 0;
        return 0;
    }

    uint8_t flags = 0;
    if (count < s_count) {
        flags |= TELEMETRY_FLAG_HAS_MORE;
    }
    if (count == 1 && s_count == 1 && !s_from_persist) {
        flags |= TELEMETRY_FLAG_LIVE;
    }
    if (s_from_persist) {
        flags |= TELEMETRY_FLAG_FROM_PERSIST;
    }

    // Little-endian header (8 bytes)
    out_buf[0] = TELEMETRY_BATCH_VERSION;
    out_buf[1] = flags;
    out_buf[2] = (uint8_t)(s_base_ts & 0xFF);
    out_buf[3] = (uint8_t)((s_base_ts >> 8) & 0xFF);
    out_buf[4] = (uint8_t)((s_base_ts >> 16) & 0xFF);
    out_buf[5] = (uint8_t)((s_base_ts >> 24) & 0xFF);
    out_buf[6] = s_interval_sec;
    out_buf[7] = latest_hr;

    memcpy(&out_buf[TELEMETRY_BATCH_HEADER_SIZE], &s_slots[0], (size_t)count * sizeof(TelemetrySlot));

    if (out_slot_count) *out_slot_count = count;
    return TELEMETRY_BATCH_HEADER_SIZE + (size_t)count * sizeof(TelemetrySlot);
}

void telemetry_buffer_consume(uint16_t slot_count) {
    if (slot_count == 0 || s_count == 0) return;

    if (slot_count >= s_count) {
        s_count = 0;
        s_base_ts = 0;
        s_interval_sec = 1;
        s_from_persist = false;
        reset_accumulator();
        delete_persist_data();
        return;
    }

    uint16_t remaining = (uint16_t)(s_count - slot_count);
    memmove(&s_slots[0], &s_slots[slot_count], (size_t)remaining * sizeof(TelemetrySlot));
    s_count = remaining;
    s_base_ts += (uint32_t)slot_count * (uint32_t)s_interval_sec;
}

void telemetry_buffer_clear(void) {
    s_base_ts = 0;
    s_count = 0;
    s_interval_sec = 1;
    s_from_persist = false;
    reset_accumulator();
    delete_persist_data();
}

void telemetry_buffer_save_to_persist(void) {
    flush_accumulator_to_slot();

    if (s_count == 0) {
        delete_persist_data();
        return;
    }

    // Adaptively downsample until the entire timeline fits inside the Persist budget (1024 slots = 2KB)
    while (s_count > TELEMETRY_PERSIST_MAX_SLOTS) {
        if (!compact_halve()) {
            // Fallback: keep the most recent TELEMETRY_PERSIST_MAX_SLOTS
            uint16_t drop = (uint16_t)(s_count - TELEMETRY_PERSIST_MAX_SLOTS);
            memmove(&s_slots[0], &s_slots[drop], TELEMETRY_PERSIST_MAX_SLOTS * sizeof(TelemetrySlot));
            s_base_ts += (uint32_t)drop * (uint32_t)s_interval_sec;
            s_count = TELEMETRY_PERSIST_MAX_SLOTS;
            break;
        }
    }

    uint8_t chunk_count = (uint8_t)((s_count + TELEMETRY_PERSIST_SLOTS_PER_CHUNK - 1) / TELEMETRY_PERSIST_SLOTS_PER_CHUNK);
    if (chunk_count > TELEMETRY_PERSIST_MAX_CHUNKS) {
        chunk_count = TELEMETRY_PERSIST_MAX_CHUNKS;
    }

    bool write_ok = true;
    for (uint8_t c = 0; c < chunk_count; c++) {
        uint16_t offset = (uint16_t)c * TELEMETRY_PERSIST_SLOTS_PER_CHUNK;
        uint16_t n = (uint16_t)(s_count - offset);
        if (n > TELEMETRY_PERSIST_SLOTS_PER_CHUNK) {
            n = TELEMETRY_PERSIST_SLOTS_PER_CHUNK;
        }
        int written = persist_write_data(
            PK_TELEMETRY_DATA_BASE + c,
            &s_slots[offset],
            (size_t)n * sizeof(TelemetrySlot)
        );
        if (written < (int)(n * sizeof(TelemetrySlot))) {
            write_ok = false;
            break;
        }
    }

    // Delete unused trailing chunk keys
    for (uint8_t c = chunk_count; c < TELEMETRY_PERSIST_MAX_CHUNKS; c++) {
        uint32_t key = PK_TELEMETRY_DATA_BASE + c;
        if (persist_exists(key)) {
            persist_delete(key);
        }
    }

    if (write_ok) {
        TelemetryPersistMeta meta = {
            .magic = TELEMETRY_PERSIST_MAGIC,
            .base_ts = s_base_ts,
            .count = s_count,
            .interval_sec = s_interval_sec,
            .chunk_count = chunk_count
        };
        persist_write_data(PK_TELEMETRY_META, &meta, sizeof(meta));
    } else {
        delete_persist_data();
    }
}

void telemetry_buffer_load_from_persist(void) {
    if (!persist_exists(PK_TELEMETRY_META)) return;

    TelemetryPersistMeta meta;
    if (persist_read_data(PK_TELEMETRY_META, &meta, sizeof(meta)) != (int)sizeof(meta)) {
        delete_persist_data();
        return;
    }

    if (meta.magic != TELEMETRY_PERSIST_MAGIC ||
        meta.count == 0 ||
        meta.count > TELEMETRY_MAX_SLOTS ||
        meta.interval_sec == 0 ||
        meta.chunk_count == 0 ||
        meta.chunk_count > TELEMETRY_PERSIST_MAX_CHUNKS) {
        delete_persist_data();
        return;
    }

    uint16_t loaded = 0;
    for (uint8_t c = 0; c < meta.chunk_count && loaded < meta.count; c++) {
        uint32_t key = PK_TELEMETRY_DATA_BASE + c;
        if (!persist_exists(key)) {
            delete_persist_data();
            return;
        }
        uint16_t expected = (uint16_t)(meta.count - loaded);
        if (expected > TELEMETRY_PERSIST_SLOTS_PER_CHUNK) {
            expected = TELEMETRY_PERSIST_SLOTS_PER_CHUNK;
        }
        int read_bytes = persist_read_data(key, &s_slots[loaded], (size_t)expected * sizeof(TelemetrySlot));
        if (read_bytes != (int)(expected * sizeof(TelemetrySlot))) {
            delete_persist_data();
            return;
        }
        loaded += expected;
    }

    s_base_ts = meta.base_ts;
    s_count = loaded;
    s_interval_sec = meta.interval_sec;
    s_from_persist = true;
    reset_accumulator();
}

#else

void telemetry_buffer_init(void) {}
void telemetry_buffer_deinit(void) {}
void telemetry_buffer_push(uint32_t timestamp, uint8_t hr, uint8_t step_delta) {
    (void)timestamp; (void)hr; (void)step_delta;
}
uint16_t telemetry_buffer_count(void) { return 0; }
uint8_t telemetry_buffer_get_interval(void) { return 1; }
uint32_t telemetry_buffer_get_end_ts(void) { return 0; }
size_t telemetry_buffer_peek_packet(uint8_t *out_buf, size_t max_buf_size, uint8_t latest_hr, uint16_t *out_slot_count) {
    (void)out_buf; (void)max_buf_size; (void)latest_hr;
    if (out_slot_count) *out_slot_count = 0;
    return 0;
}
void telemetry_buffer_consume(uint16_t slot_count) { (void)slot_count; }
void telemetry_buffer_clear(void) {}
void telemetry_buffer_save_to_persist(void) {}
void telemetry_buffer_load_from_persist(void) {}

#endif
