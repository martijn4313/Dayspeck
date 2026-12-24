// Native unit tests for the multi-device binary sync protocol and peer table (firmware/lib/multisync).
#include <unity.h>
#include <stdio.h>
#include <string.h>
#include "multisync.h"

void setUp() {}
void tearDown() {}

// Compact FIPS 180-4 SHA-256 for native host tests (mirrors BearSSL SHA-256 on the device)
static void testSha256(const uint8_t* data, size_t len, uint8_t out[32]) {
    static const uint32_t K[64] = {
        0x428a2f98u, 0x71374491u, 0xb5c0fbcfu, 0xe9b5dba5u, 0x3956c25bu, 0x59f111f1u, 0x923f82a4u, 0xab1c5ed5u,
        0xd807aa98u, 0x12835b01u, 0x243185beu, 0x550c7dc3u, 0x72be5d74u, 0x80deb1feu, 0x9bdc06a7u, 0xc19bf174u,
        0xe49b69c1u, 0xefbe4786u, 0x0fc19dc6u, 0x240ca1ccu, 0x2de92c6fu, 0x4a7484aau, 0x5cb0a9dcu, 0x76f988dau,
        0x983e5152u, 0xa831c66du, 0xb00327c8u, 0xbf597fc7u, 0xc6e00bf3u, 0xd5a79147u, 0x06ca6351u, 0x14292967u,
        0x27b70a85u, 0x2e1b2138u, 0x4d2c6dfcu, 0x53380d13u, 0x650a7354u, 0x766a0abbu, 0x81c2c92eu, 0x92722c85u,
        0xa2bfe8a1u, 0xa81a664bu, 0xc24b8b70u, 0xc76c51a3u, 0xd192e819u, 0xd6990624u, 0xf40e3585u, 0x106aa070u,
        0x19a4c116u, 0x1e376c08u, 0x2748774cu, 0x34b0bcb5u, 0x391c0cb3u, 0x4ed8aa4au, 0x5b9cca4fu, 0x682e6ff3u,
        0x748f82eeu, 0x78a5636fu, 0x84c87814u, 0x8cc70208u, 0x90befffau, 0xa4506cebu, 0xbef9a3f7u, 0xc67178f2u,
    };
    auto rotr = [](uint32_t x, int n) -> uint32_t { return (x >> n) | (x << (32 - n)); };
    uint32_t h[8] = { 0x6a09e667u, 0xbb67ae85u, 0x3c6ef372u, 0xa54ff53au,
                      0x510e527fu, 0x9b05688cu, 0x1f83d9abu, 0x5be0cd19u };
    uint8_t msg[512];
    size_t padded = ((len + 9 + 63) / 64) * 64;
    memset(msg, 0, padded);
    memcpy(msg, data, len);
    msg[len] = 0x80;
    uint64_t bits = (uint64_t)len * 8u;
    for (int i = 0; i < 8; i++) msg[padded - 1 - i] = (uint8_t)(bits >> (i * 8));

    for (size_t off = 0; off < padded; off += 64) {
        uint32_t w[64];
        for (int i = 0; i < 16; i++) {
            const uint8_t* p = msg + off + i * 4;
            w[i] = ((uint32_t)p[0] << 24) | ((uint32_t)p[1] << 16) | ((uint32_t)p[2] << 8) | p[3];
        }
        for (int i = 16; i < 64; i++) {
            uint32_t s0 = rotr(w[i - 15], 7) ^ rotr(w[i - 15], 18) ^ (w[i - 15] >> 3);
            uint32_t s1 = rotr(w[i - 2], 17) ^ rotr(w[i - 2], 19) ^ (w[i - 2] >> 10);
            w[i] = w[i - 16] + s0 + w[i - 7] + s1;
        }
        uint32_t a = h[0], b = h[1], c = h[2], d = h[3], e = h[4], f = h[5], g = h[6], hh = h[7];
        for (int i = 0; i < 64; i++) {
            uint32_t S1 = rotr(e, 6) ^ rotr(e, 11) ^ rotr(e, 25);
            uint32_t ch = (e & f) ^ ((~e) & g);
            uint32_t t1 = hh + S1 + ch + K[i] + w[i];
            uint32_t S0 = rotr(a, 2) ^ rotr(a, 13) ^ rotr(a, 22);
            uint32_t maj = (a & b) ^ (a & c) ^ (b & c);
            uint32_t t2 = S0 + maj;
            hh = g; g = f; f = e; e = d + t1; d = c; c = b; b = a; a = t1 + t2;
        }
        h[0] += a; h[1] += b; h[2] += c; h[3] += d; h[4] += e; h[5] += f; h[6] += g; h[7] += hh;
    }
    for (int i = 0; i < 8; i++) {
        out[i * 4 + 0] = (uint8_t)(h[i] >> 24);
        out[i * 4 + 1] = (uint8_t)(h[i] >> 16);
        out[i * 4 + 2] = (uint8_t)(h[i] >> 8);
        out[i * 4 + 3] = (uint8_t)h[i];
    }
}

void test_key_validation_and_group_tag() {
    TEST_ASSERT_FALSE(multiKeyValid(nullptr));
    TEST_ASSERT_FALSE(multiKeyValid(""));
    TEST_ASSERT_FALSE(multiKeyValid("abc"));                            // too short (<4)
    TEST_ASSERT_FALSE(multiKeyValid("123456789012345678901234567890123")); // 33 > 32
    TEST_ASSERT_FALSE(multiKeyValid("bad\nkey"));
    TEST_ASSERT_TRUE(multiKeyValid("1234"));
    TEST_ASSERT_TRUE(multiKeyValid("hallway-row-42"));

    uint8_t tag1[4], tag2[4], tag3[4];
    multiGroupTag("hallway-row-42", testSha256, tag1);
    multiGroupTag("hallway-row-42", testSha256, tag2);
    multiGroupTag("different-key", testSha256, tag3);
    TEST_ASSERT_EQUAL_UINT8_ARRAY(tag1, tag2, 4);
    TEST_ASSERT_TRUE(memcmp(tag1, tag3, 4) != 0);

    multiGroupTag("", testSha256, tag3);
    uint8_t zero[4] = { 0, 0, 0, 0 };
    TEST_ASSERT_EQUAL_UINT8_ARRAY(zero, tag3, 4);
}

void test_pack_hours_and_sampling() {
    for (uint8_t sky = 0; sky <= 7; sky++) {
        for (uint8_t precip = 0; precip <= 3; precip++) {
            for (int windy = 0; windy <= 1; windy++) {
                uint8_t packed = multiPackHour(sky, precip, windy != 0);
                uint8_t outSky = 99, outPrecip = 99;
                bool outWindy = false;
                multiUnpackHour(packed, outSky, outPrecip, outWindy);
                TEST_ASSERT_EQUAL(sky, outSky);
                TEST_ASSERT_EQUAL(precip, outPrecip);
                TEST_ASSERT_EQUAL(windy != 0, outWindy);
            }
        }
    }
    TEST_ASSERT_EQUAL(0, multiSelectHourIndex(0, 5, 5));
    TEST_ASSERT_EQUAL(4, multiSelectHourIndex(4, 5, 5));
    TEST_ASSERT_EQUAL(0, multiSelectHourIndex(0, 7, 10));
    TEST_ASSERT_EQUAL(8, multiSelectHourIndex(6, 7, 10));
}

void test_beacon_roundtrip_and_rejection() {
    MultiBeacon in = {};
    in.senderId = 0x12AB34CDu;
    in.seq = 42;
    in.role = MULTI_ROLE_LEADER;
    in.flags = MULTI_BEACON_WIFI | MULTI_BEACON_WEATHER | MULTI_BEACON_HAS_KEY;
    multiGroupTag("secret", testSha256, in.groupTag);
    in.fw[0] = 0; in.fw[1] = 3; in.fw[2] = 1;
    snprintf(in.name, sizeof(in.name), "hallway-left");

    uint8_t wire[MULTI_MAX_PACKET_LEN];
    size_t len = 0;
    TEST_ASSERT_TRUE(multiEncodeBeacon(in, wire, sizeof(wire), len));
    TEST_ASSERT_EQUAL(MULTI_BEACON_WIRE_LEN, len);
    TEST_ASSERT_EQUAL(MULTI_PKT_BEACON, multiPeekPacketType(wire, len));

    MultiBeacon out = {};
    TEST_ASSERT_TRUE(multiDecodeBeacon(wire, len, out));
    TEST_ASSERT_EQUAL_UINT32(in.senderId, out.senderId);
    TEST_ASSERT_EQUAL_UINT32(in.seq, out.seq);
    TEST_ASSERT_EQUAL(in.role, out.role);
    TEST_ASSERT_EQUAL(in.flags, out.flags);
    TEST_ASSERT_EQUAL_UINT8_ARRAY(in.groupTag, out.groupTag, 4);
    TEST_ASSERT_EQUAL_UINT8_ARRAY(in.fw, out.fw, 3);
    TEST_ASSERT_EQUAL_STRING("hallway-left", out.name);

    // Reject truncated or invalid role/magic/name length
    TEST_ASSERT_FALSE(multiDecodeBeacon(wire, len - 1, out));
    wire[12] = 9;
    TEST_ASSERT_FALSE(multiDecodeBeacon(wire, len, out));
    wire[12] = MULTI_ROLE_LEADER;
    wire[21] = HOSTNAME_MAX_LEN + 1;
    TEST_ASSERT_FALSE(multiDecodeBeacon(wire, len, out));
}

void test_state_roundtrip_tamper_and_wrong_key() {
    MultiState s = {};
    s.senderId = 0xAABBCCDDu;
    s.seq = 0x01020304u;
    s.slot = 2;
    s.count = 4;
    s.mode = MULTI_MODE_TRAIN;   // the highest mode there is
    s.flags = MULTI_STATE_TIME_VALID | MULTI_STATE_WEATHER_OK | MULTI_STATE_NL | MULTI_STATE_AUTUMN_LEAF;
    s.contrast = 26;
    s.windKmh = 48;
    s.epochSec = 1797018715u;
    s.subSecMs = 735;
    s.utcOffsetSec = 3600;
    s.animElapsedMs = 4500;
    s.timelapseLoopMs = 12000;
    s.weatherCount = 2;
    s.weather[0].part = KIDS_PART_MORNING;
    s.weather[0].weather = KIDS_WEATHER_RAIN;
    s.weather[0].light = KIDS_LIGHT_DAY;
    s.weather[0].precip = KIDS_PRECIP_HEAVY;
    s.weather[0].temp = -4;
    s.weather[0].flags = MULTI_SLOT_VALID | MULTI_SLOT_NOW;
    s.weather[0].hourCount = 3;
    s.weather[0].hours[0] = multiPackHour(KIDS_WEATHER_PARTLY, KIDS_PRECIP_DRIZZLE, false);
    s.weather[0].hours[1] = multiPackHour(KIDS_WEATHER_RAIN, KIDS_PRECIP_HEAVY, true);
    s.weather[0].hours[2] = multiPackHour(KIDS_WEATHER_CLEAR, KIDS_PRECIP_DRIZZLE, false);

    s.weather[1].part = KIDS_PART_AFTERNOON;
    s.weather[1].weather = KIDS_WEATHER_CLEAR;
    s.weather[1].light = KIDS_LIGHT_DUSK;
    s.weather[1].temp = 19;
    s.weather[1].flags = MULTI_SLOT_VALID | MULTI_SLOT_AFTER_SLEEP;

    uint8_t wire[MULTI_MAX_PACKET_LEN];
    size_t len = 0;
    // Empty key must fail closed
    TEST_ASSERT_FALSE(multiEncodeState(s, "", testSha256, wire, sizeof(wire), len));
    TEST_ASSERT_TRUE(multiEncodeState(s, "hallway-key", testSha256, wire, sizeof(wire), len));
    TEST_ASSERT_EQUAL(MULTI_STATE_WIRE_LEN, len);
    TEST_ASSERT_EQUAL(MULTI_PKT_STATE, multiPeekPacketType(wire, len));

    MultiState got = {};
    TEST_ASSERT_TRUE(multiDecodeState(wire, len, "hallway-key", testSha256, got));
    TEST_ASSERT_EQUAL_UINT32(s.senderId, got.senderId);
    TEST_ASSERT_EQUAL_UINT32(s.seq, got.seq);
    TEST_ASSERT_EQUAL(s.slot, got.slot);
    TEST_ASSERT_EQUAL(s.count, got.count);
    TEST_ASSERT_EQUAL(s.mode, got.mode);
    TEST_ASSERT_EQUAL(s.flags, got.flags);
    TEST_ASSERT_EQUAL(s.contrast, got.contrast);
    TEST_ASSERT_EQUAL(s.windKmh, got.windKmh);
    TEST_ASSERT_EQUAL_UINT32(s.epochSec, got.epochSec);
    TEST_ASSERT_EQUAL_UINT16(s.subSecMs, got.subSecMs);
    TEST_ASSERT_EQUAL_INT32(s.utcOffsetSec, got.utcOffsetSec);
    TEST_ASSERT_EQUAL_UINT32(s.animElapsedMs, got.animElapsedMs);
    TEST_ASSERT_EQUAL_UINT32(s.timelapseLoopMs, got.timelapseLoopMs);
    TEST_ASSERT_EQUAL(2, got.weatherCount);
    TEST_ASSERT_EQUAL_INT8(-4, got.weather[0].temp);
    TEST_ASSERT_EQUAL(3, got.weather[0].hourCount);
    TEST_ASSERT_EQUAL(s.weather[0].hours[1], got.weather[0].hours[1]);
    TEST_ASSERT_EQUAL(MULTI_SLOT_VALID | MULTI_SLOT_AFTER_SLEEP, got.weather[1].flags);

    // Wrong key or tampered payload/tag is rejected
    TEST_ASSERT_FALSE(multiDecodeState(wire, len, "wrong-key", testSha256, got));
    wire[19] ^= 0x01;
    TEST_ASSERT_FALSE(multiDecodeState(wire, len, "hallway-key", testSha256, got));
    wire[19] ^= 0x01;
    wire[len - 1] ^= 0x80;
    TEST_ASSERT_FALSE(multiDecodeState(wire, len, "hallway-key", testSha256, got));
}

void test_identify_and_input_roundtrip() {
    uint8_t wire[MULTI_MAX_PACKET_LEN];
    size_t len = 0;

    MultiIdentify id = { 0x11223344u, 7, 5, 3 };
    TEST_ASSERT_TRUE(multiEncodeIdentify(id, "pair1", testSha256, wire, sizeof(wire), len));
    TEST_ASSERT_EQUAL(MULTI_IDENTIFY_WIRE_LEN, len);
    MultiIdentify idOut = {};
    TEST_ASSERT_TRUE(multiDecodeIdentify(wire, len, "pair1", testSha256, idOut));
    TEST_ASSERT_EQUAL(5, idOut.durationSec);
    TEST_ASSERT_EQUAL(3, idOut.slotNumber);
    TEST_ASSERT_FALSE(multiDecodeIdentify(wire, len, "pair2", testSha256, idOut));

    MultiInput in = { 0x55667788u, 9, MULTI_INPUT_HOLD };
    TEST_ASSERT_TRUE(multiEncodeInput(in, "pair1", testSha256, wire, sizeof(wire), len));
    TEST_ASSERT_EQUAL(MULTI_INPUT_WIRE_LEN, len);
    MultiInput inOut = {};
    TEST_ASSERT_TRUE(multiDecodeInput(wire, len, "pair1", testSha256, inOut));
    TEST_ASSERT_EQUAL(MULTI_INPUT_HOLD, inOut.event);
    wire[12] = 99;
    TEST_ASSERT_FALSE(multiDecodeInput(wire, len, "pair1", testSha256, inOut));
}

void test_seq_freshness_and_peer_table() {
    TEST_ASSERT_TRUE(multiSeqFresh(0, false, 0, 0));
    TEST_ASSERT_FALSE(multiSeqFresh(100, true, 100, 60000));    // duplicate
    TEST_ASSERT_FALSE(multiSeqFresh(100, true, 95, 0));         // old
    TEST_ASSERT_FALSE(multiSeqFresh(1000, true, 10, 14999));    // much older: a replay while the sender is active
    TEST_ASSERT_TRUE(multiSeqFresh(1000, true, 10, 15000));     // a restarted sender, after its silence
    TEST_ASSERT_TRUE(multiSeqFresh(100, true, 101, 0));         // forward
    TEST_ASSERT_TRUE(multiSeqFresh(0xFFFFFFFEu, true, 2, 0));   // forward across the wraparound

    // Touches: numbered after the leader's state packets
    TEST_ASSERT_EQUAL_UINT32(5000, multiNextInputSeq(5000, 0));
    TEST_ASSERT_EQUAL_UINT32(5001, multiNextInputSeq(5000, 5000));   // a second touch before the next state
    TEST_ASSERT_EQUAL_UINT32(70, multiNextInputSeq(70, 5001));       // the leader restarted lower
    TEST_ASSERT_TRUE(multiInputFresh(5004, 0, false, 5000));
    TEST_ASSERT_TRUE(multiInputFresh(5000, 5000, true, 5001));
    TEST_ASSERT_FALSE(multiInputFresh(5004, 5000, true, 5000));      // sent twice: once is enough
    TEST_ASSERT_FALSE(multiInputFresh(9000, 5000, true, 4000));      // replayed
    TEST_ASSERT_FALSE(multiInputFresh(9000, 0, false, 5000));        // replayed after the leader forgot the member
    TEST_ASSERT_FALSE(multiInputFresh(5000, 0, false, 5017));        // from the future
    TEST_ASSERT_TRUE(multiInputFresh(3, 0xFFFFFFF0u, true, 0xFFFFFFFEu));   // across the wraparound

    MultiPeerTable t;
    multiPeerInit(t);
    uint8_t ip1[4] = { 192, 168, 1, 10 };
    uint8_t ip2[4] = { 192, 168, 1, 11 };

    MultiBeacon b = {};
    b.senderId = 0x101u;
    b.seq = 10;
    b.role = MULTI_ROLE_FOLLOWER;
    snprintf(b.name, sizeof(b.name), "unit-one");
    TEST_ASSERT_TRUE(multiPeerUpsert(t, b, ip1, 1000));
    TEST_ASSERT_FALSE(multiPeerUpsert(t, b, ip1, 1200)); // duplicate seq ignored

    b.seq = 11;
    TEST_ASSERT_TRUE(multiPeerUpsert(t, b, ip2, 2000));  // DHCP IP updated
    const MultiPeer* p = multiPeerFind(t, 0x101u);
    TEST_ASSERT_NOT_NULL(p);
    TEST_ASSERT_EQUAL_UINT8_ARRAY(ip2, p->ip, 4);

    // Fill past MULTI_MAX_PEERS (10): oldest entry gets evicted cleanly
    for (uint32_t i = 2; i <= MULTI_MAX_PEERS + 1; i++) {
        b.senderId = 0x200u + i;
        b.seq = i;
        TEST_ASSERT_TRUE(multiPeerUpsert(t, b, ip1, 3000 + i * 100));
    }
    TEST_ASSERT_NULL(multiPeerFind(t, 0x101u));         // oldest (at 2000 ms) evicted
    TEST_ASSERT_NOT_NULL(multiPeerFind(t, 0x200u + MULTI_MAX_PEERS + 1));

    // Prune expired peers cleanly across millis() rollover
    multiPeerPrune(t, 28500, 25000);
    TEST_ASSERT_NULL(multiPeerFind(t, 0x202u));                          // seen at 3200 -> 25300 ms old >= 25000
    TEST_ASSERT_NOT_NULL(multiPeerFind(t, 0x200u + MULTI_MAX_PEERS + 1)); // seen at 4100 -> 24400 ms old < 25000

    b.senderId = 0x999u; b.seq = 1;
    TEST_ASSERT_TRUE(multiPeerUpsert(t, b, ip1, 0xFFFFFC00u));
    multiPeerPrune(t, 500u, 2000u);   // elapsed = 500 - 0xFFFFFC00 = 1524 < 2000 -> kept
    TEST_ASSERT_NOT_NULL(multiPeerFind(t, 0x999u));
    multiPeerPrune(t, 1200u, 2000u);  // elapsed = 2224 >= 2000 -> pruned
    TEST_ASSERT_NULL(multiPeerFind(t, 0x999u));
}

int main(int, char**) {
    UNITY_BEGIN();
    RUN_TEST(test_key_validation_and_group_tag);
    RUN_TEST(test_pack_hours_and_sampling);
    RUN_TEST(test_beacon_roundtrip_and_rejection);
    RUN_TEST(test_state_roundtrip_tamper_and_wrong_key);
    RUN_TEST(test_identify_and_input_roundtrip);
    RUN_TEST(test_seq_freshness_and_peer_table);
    return UNITY_END();
}
