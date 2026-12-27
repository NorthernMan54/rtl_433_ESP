/** @file
    Vivint security sensors (345 MHz).

    Copyright (C) 2026 Benjamin Larsson <banan@ludd.ltu.se>
    Copyright (C) 2026 Stephen Farnsworth

    This program is free software; you can redistribute it and/or modify
    it under the terms of the GNU General Public License as published by
    the Free Software Foundation; either version 2 of the License, or
    (at your option) any later version.
*/

/*
rtl_433_ESP: why this copy of the decoder is in contrib

This is upstream's src/devices/vivint.c from rtl_433 commit cb596cbd (2026-12-27)
plus build options that only exist in rtl_433_ESP:

    '-DVIVINT_SEEDS="0019-0507610=05c9,0019-0507743=dda9"'
    '-DOUTPUT_VIVINT_DECODE=0'
    '-DVIVINT_MAX_SENSORS=32'
    '-DVIVINT_CACHED_COUNTERS=8'
    '-DVIVINT_SEED_DATA_REQUIRED=6'

- VIVINT_SEEDS: upstream takes known seeds from the command line (-R 342:...).
  The ESP32 has no command line, so they have to be set at build time. Without
  them each sensor needs 6 or more messages after every restart before its
  events can be decrypted, as found seeds are not stored.
- OUTPUT_VIVINT_DECODE: upstream only logs a found seed with -vv. Here it is
  added to the output, so the user can copy it to VIVINT_SEEDS, together with
  the progress of the seed search. 0 omits these fields and `decode_status`.
- The others set the memory use and the confidence of the seed search.

The options were first added to src/rtl_433/devices/vivint.c (v0.6.0) and were
lost in v0.7.0, because tools/update_rtl_433_devices.sh replaces that directory
with the upstream files. Files in contrib are copied over the upstream ones, so
they survive. Do not edit the copy in src/rtl_433/devices.

Merging a newer upstream version. This copy hides upstream changes, so check on
every refresh, from the top directory:

    git -C rtl_433 log cb596cbd..HEAD -- src/devices/vivint.c

If there are any:
1. List the local changes, each is marked with "rtl_433_ESP":
       git -C rtl_433 show cb596cbd:src/devices/vivint.c | diff -u - contrib/vivint.c
2. Copy the new upstream file here and apply the local changes again.
3. Update the commit in this comment (3 places) and run
   tools/update_rtl_433_devices.sh again.

This file can be removed once upstream reports the seed in its output and
VIVINT_SEEDS is passed to the decoder in another way.
*/

#include "decoder.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/**
Vivint security sensors (345.0 MHz).

Tested with the V-DW21R-345 and V-DW11-345 door/window sensors, the V-PIR2-345
motion, V-GB2-345 glass break and VS-FLD001-345 flood sensors. Only the power-on
message of the VS-SKEY2-345 keyfob is decoded.

OOK Manchester (zerobit), 0xFFFE preamble, 96 bit (12 byte) packet. Decoded
payload (80 data bits, 10 bytes) after the preamble:

    Encrypted event 0x74, 0x79, 0x7a:  TT CC CC FF II II II II AR RR
    Unencrypted event 0x71:            TT E? ?? FF II II II II ?R RR
    Seed 0x73:                         TT SS SS 02 II II II II ?R RR
    Power-on 0xd0:                     TT BB NN B? II II II II RR RR

- T: 8 bit message type: 0x71 = unencrypted event, 0x72 = battery values,
     0x73 = seed, 0x74 = motion, 0x76 = manufacturing, 0x77 = flood,
     0x79 = glass break, 0x7a = door/window, 0xd0 = power-on
- C: 16 bit counter, starts at 24 on power-on, increments with every new
     message, and wraps to 0 after 0xfff7
- F: 8 bit event flags, encrypted if bit 1 is clear, see below:
     loop 1, tamper, loop 2, loop 3, battery low, heartbeat, unencrypted, 0
- E: 4 bit event, same as the low nibble of T of the encrypted messages
- N: 8 bit device type: 0x0a = V-PIR2, 0x0b = VS-SKEY2, 0x0c = VS-FLD001,
     0x0f = V-DW21R, 0x14 = V-GB2/V-GB3, 0x18 = V-DW11/V-DW12
- B: 12 bit battery value, low byte first. Falls with rising voltage, for a
     V-DW21R the voltage is about 2880 / B
- I: 32 bit device identifier
- S: 16 bit seed, from the firmware, not seen on air
- A: 4 bit authentication, see below
- R: CRC

The V-DW21R contact is loop 1. The V-DW11 external contact is loop 1 and its
reed switch loop 2. Motion of the V-PIR2 is loop 1.

I is the sensor's printed TXID: split into a 12 bit and a 20 bit decimal
number, e.g. 0x0137beda -> 19, 507610 -> "0019-0507610" (label
"0019-050-7610"). Exposed as the `id` field. Same scheme as Honeywell/2GIG
(issue #1261).

0x7X messages use a packed 12-bit CRC:
  - CRC-16 poly 0x8050 over b[0..7] + top_nibble(b[8])  (9 bytes)
  - check12 = crc16 >> 4; stored12 = (low_nibble(b[8]) << 8) | b[9]
  - valid when check12 == stored12

0xd0 messages use standard CRC-16 poly 0x8050 over b[0..7].

Encryption: each sensor has a 16 bit seed that keys a Rabbit stream cipher
(RFC 4503). The key is modified every 12 messages, which use one 48 byte
keystream, 4 bytes each. The first byte is XORed into the flags, the high
nibble of the third byte XOR 0x10 is sent as authentication.

The seed is found by trying all values on the authentication nibbles of 6
messages with different counters, or up to 8 if the result is not unique.
Until then only the raw message is reported in `data`. A seed that no longer
fits is dropped. Found seeds are logged with -vv, and can be supplied to
decode events right from the start:

    rtl_433 -R 342:0019-0507610=05c9,0019-0507743=dda9

`decode_status` is one of:
- decoded: the event flags are valid
- unencrypted: the message was not encrypted
- collecting_seed: more messages are needed to find the seed
- auth_failed: the message does not fit the seed

See https://github.com/merbanan/rtl_433/issues/1504
*/

#define VIVINT_MSG_BIT_LEN   80

// rtl_433_ESP: build options, upstream has fixed values for these
#ifndef OUTPUT_VIVINT_DECODE
#define OUTPUT_VIVINT_DECODE 1
#endif
#ifndef VIVINT_MAX_SENSORS
#define VIVINT_MAX_SENSORS 32
#endif
#ifndef VIVINT_SEED_DATA_REQUIRED
#define VIVINT_SEED_DATA_REQUIRED 6
#endif
#ifndef VIVINT_CACHED_COUNTERS
#define VIVINT_CACHED_COUNTERS 8
#endif
#if VIVINT_SEED_DATA_REQUIRED > VIVINT_CACHED_COUNTERS
#error "VIVINT_SEED_DATA_REQUIRED must not exceed VIVINT_CACHED_COUNTERS"
#endif

#define VIVINT_MIN_SAMPLES   VIVINT_SEED_DATA_REQUIRED
#define VIVINT_MAX_SAMPLES   VIVINT_CACHED_COUNTERS
#define VIVINT_MAX_AUTH_FAIL 4
#define VIVINT_FIRST_COUNTER 24
#define VIVINT_LAST_COUNTER  0xfff7

#define VIVINT_FLAG_UNENCRYPTED 0x02

/* Rabbit stream cipher (RFC 4503) state */
typedef struct {
    uint32_t x[8];
    uint32_t c[8];
    uint32_t carry;
} vivint_rabbit_t;

/* Change of the seed-expanded key at a counter, the same for all seeds */
typedef struct {
    uint16_t add[7];
    uint16_t xor7;
} vivint_schedule_t;

typedef struct {
    uint32_t id;
    uint16_t seed;
    int has_seed;
    int configured;     // seed supplied by the user, never dropped
    int auth_failed;    // messages in a row that did not fit the seed
    unsigned last_used; // for replacing the least recently used sensor
    unsigned num_samples;
    int seed_matches;   // rtl_433_ESP: possible seeds in the last search, -1 if there was none
    uint16_t counters[VIVINT_MAX_SAMPLES];
    uint8_t auth[VIVINT_MAX_SAMPLES];
} vivint_sensor_t;

typedef struct {
    unsigned count;
    unsigned tick;
    vivint_sensor_t sensors[VIVINT_MAX_SENSORS];
} vivint_ctx_t;

static uint32_t vivint_rotl32(uint32_t x, unsigned n)
{
    return (x << n) | (x >> (32 - n));
}

/* Counter system (RFC 4503 SS2.5) and next-state function (SS2.6) */
static void vivint_rabbit_next_state(vivint_rabbit_t *r)
{
    static uint32_t const a[8] = {
            0x4D34D34D, 0xD34D34D3, 0x34D34D34, 0x4D34D34D,
            0xD34D34D3, 0x34D34D34, 0x4D34D34D, 0xD34D34D3,
    };
    uint32_t g[8];

    for (int j = 0; j < 8; ++j) {
        uint64_t sum = (uint64_t)r->c[j] + a[j] + r->carry;
        r->c[j]      = (uint32_t)sum;
        r->carry     = (uint32_t)(sum >> 32);

        uint32_t uv = r->x[j] + r->c[j];
        uint64_t sq = (uint64_t)uv * uv;
        g[j]        = (uint32_t)sq ^ (uint32_t)(sq >> 32);
    }

    for (int j = 0; j < 8; j += 2) {
        r->x[j]     = g[j] + vivint_rotl32(g[(j + 7) % 8], 16) + vivint_rotl32(g[(j + 6) % 8], 16);
        r->x[j + 1] = g[j + 1] + vivint_rotl32(g[j], 8) + g[(j + 7) % 8];
    }
}

/* The sensor changes its key every 12 messages. The counter needs to be at most VIVINT_LAST_COUNTER. */
static void vivint_key_schedule(vivint_schedule_t *ks, uint16_t counter)
{
    memset(ks, 0, sizeof(*ks));
    // Counters below the first one are only used after a wrap
    unsigned end = counter < VIVINT_FIRST_COUNTER ? VIVINT_LAST_COUNTER : counter;
    for (unsigned i = VIVINT_FIRST_COUNTER; i <= end; i += 12) {
        ks->add[i % 7] += (uint16_t)(i + i % 7);
        ks->xor7 ^= i % 7;
    }
    if (counter < VIVINT_FIRST_COUNTER) {
        for (unsigned i = 0; i <= counter; i += 12) {
            ks->add[i % 7] += (uint16_t)(i + i % 7);
            ks->xor7 ^= i % 7;
        }
    }
}

/* Generates the two keystream bytes used by a message: flags key and authentication */
static void vivint_keystream(vivint_schedule_t const *ks, uint16_t seed, uint16_t counter, uint8_t *flags_key, uint8_t *auth)
{
    uint16_t base = seed ^ 0x0008;
    uint16_t k[8] = {
            base,
            (uint16_t)(base + 0x25),
            (uint16_t)(base - 0x04),
            (uint16_t)(base + 0x2c),
            (uint16_t)(base - 0x09),
            (uint16_t)(base - 0x1d),
            base ^ 0x00f9,
            base ^ 0x0022,
    };
    for (int i = 0; i < 7; ++i) {
        k[i] += ks->add[i];
    }
    k[7] ^= ks->xor7;

    // Key setup (RFC 4503 SS2.3)
    vivint_rabbit_t r = {{0}, {0}, 0};
    for (int j = 0; j < 8; ++j) {
        uint32_t k0 = ((uint32_t)k[(j + 1) % 8] << 16) | k[j];
        uint32_t k4 = ((uint32_t)k[(j + 5) % 8] << 16) | k[(j + 4) % 8];
        if (j % 2 == 0) {
            r.x[j] = k0;
            r.c[j] = vivint_rotl32(k4, 16);
        } else {
            r.x[j] = k4;
            r.c[j] = vivint_rotl32(k0, 16);
        }
    }
    for (int i = 0; i < 4; ++i) {
        vivint_rabbit_next_state(&r);
    }
    for (int j = 0; j < 8; ++j) {
        r.c[j] ^= r.x[(j + 4) % 8];
    }

    // Each 16 byte block is used by 4 messages, only extract the needed part (RFC 4503 SS2.7)
    for (int i = 0; i <= counter % 12 / 4; ++i) {
        vivint_rabbit_next_state(&r);
    }
    int j      = counter % 4 * 2;
    *flags_key = (uint8_t)(r.x[j] ^ (r.x[(j + 5) % 8] >> 16));
    *auth      = (uint8_t)((r.x[j] >> 16) ^ r.x[(j + 3) % 8]) >> 4 ^ 1;
}

/* Tries all seeds on the collected samples, returns the number of seeds that fit */
static int vivint_find_seed(vivint_sensor_t *s)
{
    vivint_schedule_t ks[VIVINT_MAX_SAMPLES];
    for (unsigned i = 0; i < s->num_samples; ++i) {
        vivint_key_schedule(&ks[i], s->counters[i]);
    }

    int matches = 0;
    for (unsigned seed = 0; seed <= 0xffff; ++seed) {
        unsigned i;
        for (i = 0; i < s->num_samples; ++i) {
            uint8_t flags_key, auth;
            vivint_keystream(&ks[i], (uint16_t)seed, s->counters[i], &flags_key, &auth);
            if (auth != s->auth[i]) {
                break;
            }
        }
        if (i == s->num_samples) {
            s->seed = (uint16_t)seed;
            matches++;
        }
    }
    return matches;
}

/* Finds the sensor, or adds it in place of the least recently used one, NULL if all have a configured seed */
static vivint_sensor_t *vivint_get_sensor(vivint_ctx_t *ctx, uint32_t id)
{
    vivint_sensor_t *s = NULL;
    for (unsigned i = 0; i < ctx->count; ++i) {
        vivint_sensor_t *p = &ctx->sensors[i];
        if (p->id == id) {
            p->last_used = ++ctx->tick;
            return p;
        }
        if (!p->configured && (!s || p->last_used < s->last_used)) {
            s = p;
        }
    }
    if (ctx->count < VIVINT_MAX_SENSORS) {
        s = &ctx->sensors[ctx->count++];
    }
    if (s) {
        memset(s, 0, sizeof(*s));
        s->id           = id;
        s->seed_matches = -1; // rtl_433_ESP
        s->last_used    = ++ctx->tick;
    }
    return s;
}

/* Collects a message for the seed search, runs the search if there are enough */
static void vivint_collect(r_device *decoder, vivint_sensor_t *s, char const *id_str, uint16_t counter, uint8_t auth)
{
    for (unsigned i = 0; i < s->num_samples; ++i) {
        if (s->counters[i] == counter) {
            return; // repeated message
        }
    }
    s->counters[s->num_samples] = counter;
    s->auth[s->num_samples]     = auth;
    s->num_samples++;
    if (s->num_samples < VIVINT_MIN_SAMPLES) {
        return;
    }

    int matches     = vivint_find_seed(s);
    s->seed_matches = matches; // rtl_433_ESP
    decoder_logf(decoder, 1, __func__, "%s: %d possible seeds with %u messages", id_str, matches, s->num_samples);
    if (matches == 1) {
        s->has_seed    = 1;
        s->auth_failed = 0;
        decoder_logf(decoder, 1, __func__, "Found seed: %s=%04x", id_str, s->seed);
    }
    // Start over if the messages do not fit together
    if (matches <= 1 || s->num_samples == VIVINT_MAX_SAMPLES) {
        s->num_samples = 0;
    }
}

/* Decrypts the flags, returns the decode status
   rtl_433_ESP: also returns the sensor, to output its seed or the search progress */
static char const *vivint_decrypt(r_device *decoder, uint32_t id, char const *id_str, uint16_t counter, uint8_t auth, int *flags, vivint_sensor_t **sensor)
{
    vivint_sensor_t *s = vivint_get_sensor(decoder_user_data(decoder), id);
    *sensor            = s;
    if (!s) {
        return "collecting_seed";
    }

    if (!s->has_seed) {
        vivint_collect(decoder, s, id_str, counter, auth);
    }
    if (!s->has_seed) {
        return "collecting_seed";
    }

    vivint_schedule_t ks;
    uint8_t flags_key, expected;
    vivint_key_schedule(&ks, counter);
    vivint_keystream(&ks, s->seed, counter, &flags_key, &expected);
    if (auth != expected) {
        decoder_log(decoder, 2, __func__, "Authentication failed");
        if (++s->auth_failed >= VIVINT_MAX_AUTH_FAIL && !s->configured) {
            s->has_seed = 0;
        }
        return "auth_failed";
    }
    s->auth_failed = 0;
    *flags         = (*flags ^ flags_key) & 0xfc; // the low 2 bits are not encrypted
    return "decoded";
}

extern r_device const vivint;

static char *vivint_strtok(char *str, char const *delim, char **saveptr)
{
#ifdef _MSC_VER
    return strtok_s(str, delim, saveptr);
#else
    return strtok_r(str, delim, saveptr);
#endif
}

/* Parses a comma separated "NNNN-NNNNNNN=hexseed" list (the same TXID
   format this decoder prints), e.g. -R N:0019-0507610=05c9,0019-0507743=dda9 */
static r_device *vivint_create(char const *args)
{
    r_device *dev = decoder_create(&vivint, sizeof(vivint_ctx_t));
    if (!dev) {
        return NULL;
    }

    vivint_ctx_t *ctx = decoder_user_data(dev);
#ifdef VIVINT_SEEDS
    // rtl_433_ESP: there is no command line, use the compile-time list if there is no argument
    if (!args || !*args) {
        args = VIVINT_SEEDS;
    }
#endif
    if (!args || !*args) {
        return dev;
    }

    char *work = strdup(args);
    if (!work) {
        return dev;
    }

    char *saveptr = NULL;
    char *tok     = vivint_strtok(work, ",", &saveptr);
    while (tok) {
        unsigned p1;
        unsigned p2;
        unsigned seed;
        if (sscanf(tok, "%u-%u=%x", &p1, &p2, &seed) == 3) {
            vivint_sensor_t *s = vivint_get_sensor(ctx, ((p1 & 0xfff) << 20) | (p2 & 0xfffff));
            if (s) {
                s->seed       = (uint16_t)seed;
                s->has_seed   = 1;
                s->configured = 1;
            }
        }
        tok = vivint_strtok(NULL, ",", &saveptr);
    }

    free(work);
    return dev;
}

static int vivint_decode(r_device *decoder, bitbuffer_t *bitbuffer)
{
    uint8_t const preamble_pattern[2] = {0xff, 0xe0}; // 12 bits of 0xFFFE

    if (bitbuffer->num_rows != 1) {
        return DECODE_ABORT_EARLY;
    }

    bitbuffer_invert(bitbuffer);

    int pos = bitbuffer_search(bitbuffer, 0, 0, preamble_pattern, 12) + 12;
    int len = bitbuffer->bits_per_row[0] - pos;
    if (len < VIVINT_MSG_BIT_LEN) {
        decoder_logf(decoder, 2, __func__, "Too short (%d bits after preamble)", len);
        return DECODE_ABORT_LENGTH;
    }

    uint8_t b[VIVINT_MSG_BIT_LEN / 8];
    bitbuffer_extract_bytes(bitbuffer, 0, pos, b, VIVINT_MSG_BIT_LEN);
    decoder_log_bitrow(decoder, 2, __func__, b, VIVINT_MSG_BIT_LEN, "MSG (inverted, aligned)");

    int msg_type   = b[0];
    int is_poweron = msg_type == 0xd0;
    if (!is_poweron && (msg_type & 0xf0) != 0x70) {
        decoder_logf(decoder, 2, __func__, "Unknown message type %02x", msg_type);
        return DECODE_ABORT_EARLY;
    }

    uint32_t id = ((uint32_t)b[4] << 24) | (b[5] << 16) | (b[6] << 8) | b[7];
    if (id == 0 || id == 0xffffffff) {
        return DECODE_FAIL_SANITY;
    }

    int crc_valid;
    if (is_poweron) {
        crc_valid = crc16(b, 10, 0x8050, 0) == 0;
    } else {
        uint8_t c[9];
        memcpy(c, b, sizeof(c));
        c[8] &= 0xf0;
        crc_valid = crc16(c, 9, 0x8050, 0) >> 4 == (((b[8] & 0x0f) << 8) | b[9]);
    }
    if (!crc_valid) {
        decoder_log(decoder, 2, __func__, "CRC check failed");
        return DECODE_FAIL_MIC;
    }

    char id_str[13];
    snprintf(id_str, sizeof(id_str), "%04u-%07u", id >> 20, id & 0xfffff);

    // Unencrypted events have the event in the next byte
    int event_type        = msg_type == 0x71 ? b[1] >> 4 : msg_type & 0x0f;
    int is_event          = 0;
    char const *event_str = NULL;
    if (is_poweron) {
        event_str = "power_on";
    } else if (event_type == 0x2) {
        event_str = "battery";
    } else if (event_type == 0x3) {
        event_str = "seed";
    } else if (event_type == 0x4) {
        event_str = "motion";
        is_event  = 1;
    } else if (event_type == 0x6) {
        event_str = "manufacturing";
    } else if (event_type == 0x7) {
        event_str = "flood_heat_freeze";
        is_event  = 1;
    } else if (event_type == 0x9) {
        event_str = "glass_break";
        is_event  = 1;
    } else if (event_type == 0xa) {
        event_str = "door_window";
        is_event  = 1;
    } else {
        decoder_logf(decoder, 2, __func__, "Unknown event %x", event_type);
        return DECODE_FAIL_SANITY;
    }

    // Fixed values of these messages, from the firmware
    if (event_type == 0x3 && b[3] != 0x02) {
        return DECODE_FAIL_SANITY;
    }
    if (event_type == 0x6 && (!(b[3] & VIVINT_FLAG_UNENCRYPTED) || (b[1] & 0xfe) != 0x34 || b[2] != 0xca)) {
        return DECODE_FAIL_SANITY;
    }

    int flags          = b[3];
    int counter        = (b[1] << 8) | b[2];
    int is_encrypted   = is_event && msg_type != 0x71 && !(flags & VIVINT_FLAG_UNENCRYPTED);
    int has_flags      = is_event && msg_type == 0x71;
    char const *status = "unencrypted";
    vivint_sensor_t *sensor = NULL; // rtl_433_ESP
    if (is_encrypted) {
        if (counter > VIVINT_LAST_COUNTER) {
            return DECODE_FAIL_SANITY;
        }
        status    = vivint_decrypt(decoder, id, id_str, (uint16_t)counter, b[8] >> 4, &flags, &sensor);
        has_flags = !strcmp(status, "decoded");
    }

    int device_type    = b[2];
    int battery_raw    = ((b[3] & 0xf0) << 4) | b[1];
    char const *device = NULL;
    if (is_poweron) {
        if (device_type == 0x0a) {
            device = "V-PIR2";
        } else if (device_type == 0x0b) {
            device = "VS-SKEY2";
        } else if (device_type == 0x0c) {
            device = "VS-FLD001";
        } else if (device_type == 0x0f) {
            device = "V-DW21R";
        } else if (device_type == 0x14) {
            device = "V-GB2/V-GB3";
        } else if (device_type == 0x18) {
            device = "V-DW11/V-DW12";
        }
    }

    // rtl_433_ESP: seed as text for the output
#if OUTPUT_VIVINT_DECODE
    char seed_str[5] = {0};
    if (sensor && sensor->has_seed) {
        snprintf(seed_str, sizeof(seed_str), "%04x", sensor->seed);
    }
#else
    (void)sensor;
#endif

    char payload[VIVINT_MSG_BIT_LEN / 4 + 1];
    bitrow_snprint(b, VIVINT_MSG_BIT_LEN, payload, sizeof(payload));

    /* clang-format off */
    data_t *data = data_new();
    data_str(data, "model",         "",              NULL,         "Vivint-Security");
    data_str(data, "id",            "",              NULL,         id_str);
    data_str(data, "event",         "Event",         NULL,         event_str);
    data_int(data, "event_type",    "",              "%02x",       msg_type);
    if (device != NULL) {
        data_str(data, "device",        "Device",        NULL,         device ? device : "");
    }
    if (is_poweron) {
        data_int(data, "device_type",   "Device Type",   "%02x",       device_type);
    }
    if (is_poweron) {
        data_int(data, "battery_raw",   "Battery Raw",   NULL,         battery_raw);
    }
    if (is_encrypted) {
        data_int(data, "counter",       "",              "%04x",       counter);
    }
#if OUTPUT_VIVINT_DECODE // rtl_433_ESP: upstream only has decode_status, always
    if (is_event) {
        data_str(data, "decode_status", "Decode Status", NULL,         status);
    }
    if (*seed_str) {
        data_str(data, "seed",          "",              NULL,         seed_str);
    }
    if (sensor && !sensor->has_seed) {
        data_int(data, "seed_data_count", "Seed samples collected", NULL, sensor->num_samples);
        data_int(data, "seed_data_required", "Seed samples required", NULL, VIVINT_SEED_DATA_REQUIRED);
        if (sensor->seed_matches >= 0) {
            data_int(data, "seed_candidate_count", "Seed candidates", NULL, sensor->seed_matches);
        }
    }
#endif
    if (has_flags) {
        data_int(data, "flags",         "",              "%02x",       flags);
    }
    if (has_flags) {
        data_int(data, "loop1",         "Loop 1",        NULL,         (flags >> 7) & 1);
    }
    if (has_flags) {
        data_int(data, "tamper",        "Tamper",        NULL,         (flags >> 6) & 1);
    }
    if (has_flags) {
        data_int(data, "loop2",         "Loop 2",        NULL,         (flags >> 5) & 1);
    }
    if (has_flags) {
        data_int(data, "loop3",         "Loop 3",        NULL,         (flags >> 4) & 1);
    }
    if (has_flags) {
        data_int(data, "battery_ok",    "Battery",       NULL,         !((flags >> 3) & 1));
    }
    if (has_flags) {
        data_int(data, "heartbeat",     "Heartbeat",     NULL,         (flags >> 2) & 1);
    }
    if (!has_flags) {
        data_str(data, "data",          "",              NULL,         payload);
    }
    data_str(data, "mic",           "Integrity",     NULL,         "CRC");
    /* clang-format on */

    decoder_output_data(decoder, data);
    return 1;
}

static char const *const output_fields[] = {
        "model",
        "id",
        "event",
        "event_type",
        "device",
        "device_type",
        "battery_raw",
        "counter",
#if OUTPUT_VIVINT_DECODE // rtl_433_ESP: upstream only has decode_status, always
        "decode_status",
        "seed",
        "seed_data_count",
        "seed_data_required",
        "seed_candidate_count",
#endif
        "flags",
        "loop1",
        "tamper",
        "loop2",
        "loop3",
        "battery_ok",
        "heartbeat",
        "data",
        "mic",
        NULL,
};

r_device const vivint = {
        .name        = "Vivint security sensors, V-DW21R/V-DW11 door/window, V-PIR2 motion, V-GB2 glass break, VS-FLD001 flood (-f 345M)",
        .modulation  = OOK_PULSE_MANCHESTER_ZEROBIT,
        .short_width = 139,
        .long_width  = 0,
        .reset_limit = 300,
        .decode_fn   = &vivint_decode,
        .create_fn   = &vivint_create,
        .fields      = output_fields,
};
