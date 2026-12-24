// Dayspeck — Pure binary LAN sync protocol and peer table implementation.

#include "multisync.h"
#include <string.h>

static void putU16(uint8_t* p, uint16_t v) {
    p[0] = (uint8_t)(v & 0xFF);
    p[1] = (uint8_t)((v >> 8) & 0xFF);
}

static void putU32(uint8_t* p, uint32_t v) {
    p[0] = (uint8_t)(v & 0xFF);
    p[1] = (uint8_t)((v >> 8) & 0xFF);
    p[2] = (uint8_t)((v >> 16) & 0xFF);
    p[3] = (uint8_t)((v >> 24) & 0xFF);
}

static uint16_t getU16(const uint8_t* p) {
    return (uint16_t)p[0] | ((uint16_t)p[1] << 8);
}

static uint32_t getU32(const uint8_t* p) {
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

static void writeHeader(uint8_t* out, uint8_t type, uint32_t senderId, uint32_t seq) {
    out[0] = 'D';
    out[1] = 'S';
    out[2] = MULTI_PROTO_VERSION;
    out[3] = type;
    putU32(out + 4, senderId);
    putU32(out + 8, seq);
}

static bool readHeader(const uint8_t* buf, size_t len, uint8_t expectedType, uint32_t& senderId, uint32_t& seq) {
    if (!buf || len < 12) return false;
    if (buf[0] != 'D' || buf[1] != 'S' || buf[2] != MULTI_PROTO_VERSION || buf[3] != expectedType) return false;
    senderId = getU32(buf + 4);
    seq = getU32(buf + 8);
    return true;
}

bool multiKeyValid(const char* key) {
    if (!key) return false;
    size_t len = strlen(key);
    if (len < MULTI_KEY_MIN_LEN || len > MULTI_KEY_MAX_LEN) return false;
    for (size_t i = 0; i < len; i++) {
        uint8_t c = (uint8_t)key[i];
        if (c < 0x20 || c > 0x7E) return false;
    }
    return true;
}

void multiGroupTag(const char* key, MultiSha256Fn sha256, uint8_t out[4]) {
    memset(out, 0, 4);
    if (!sha256 || !multiKeyValid(key)) return;
    uint8_t buf[4 + MULTI_KEY_MAX_LEN];
    memcpy(buf, "DSG:", 4);
    size_t klen = strlen(key);
    memcpy(buf + 4, key, klen);
    uint8_t digest[32];
    sha256(buf, 4 + klen, digest);
    memcpy(out, digest, 4);
}

static bool computeAuthTag(const char* key, const uint8_t* payload, size_t payloadLen,
                           MultiSha256Fn sha256, uint8_t outTag[8]) {
    if (!sha256 || !multiKeyValid(key) || payloadLen > MULTI_MAX_PACKET_LEN - 8) return false;
    size_t klen = strlen(key);
    uint8_t buf[4 + MULTI_KEY_MAX_LEN + MULTI_MAX_PACKET_LEN];
    memcpy(buf, "DS1:", 4);
    memcpy(buf + 4, key, klen);
    memcpy(buf + 4 + klen, payload, payloadLen);
    uint8_t digest[32];
    sha256(buf, 4 + klen + payloadLen, digest);
    memcpy(outTag, digest, 8);
    return true;
}

static bool verifyAuthTag(const char* key, const uint8_t* packet, size_t totalLen, MultiSha256Fn sha256) {
    if (totalLen < 20) return false;
    uint8_t expected[8];
    if (!computeAuthTag(key, packet, totalLen - 8, sha256, expected)) return false;
    uint8_t diff = 0;
    const uint8_t* got = packet + totalLen - 8;
    for (int i = 0; i < 8; i++) diff |= (uint8_t)(got[i] ^ expected[i]);
    return diff == 0;
}

uint8_t multiPackHour(uint8_t sky, uint8_t precip, bool windy) {
    return (uint8_t)((sky & 0x07) | ((precip & 0x03) << 3) | (windy ? 0x20 : 0));
}

void multiUnpackHour(uint8_t packed, uint8_t& sky, uint8_t& precip, bool& windy) {
    sky = packed & 0x07;
    precip = (packed >> 3) & 0x03;
    windy = (packed & 0x20) != 0;
}

size_t multiSelectHourIndex(size_t outIdx, size_t outCount, size_t srcCount) {
    if (srcCount == 0 || outCount == 0) return 0;
    if (outCount >= srcCount) return outIdx < srcCount ? outIdx : srcCount - 1;
    size_t idx = (outIdx * srcCount) / outCount;
    return idx < srcCount ? idx : srcCount - 1;
}

uint8_t multiPeekPacketType(const uint8_t* buf, size_t len) {
    if (!buf || len < 12 || buf[0] != 'D' || buf[1] != 'S' || buf[2] != MULTI_PROTO_VERSION) return 0;
    return buf[3];
}

bool multiEncodeBeacon(const MultiBeacon& b, uint8_t* out, size_t outCap, size_t& outLen) {
    if (!out || outCap < MULTI_BEACON_WIRE_LEN) return false;
    memset(out, 0, MULTI_BEACON_WIRE_LEN);
    writeHeader(out, MULTI_PKT_BEACON, b.senderId, b.seq);
    out[12] = b.role;
    out[13] = b.flags;
    memcpy(out + 14, b.groupTag, 4);
    memcpy(out + 18, b.fw, 3);
    size_t nlen = strnlen(b.name, HOSTNAME_MAX_LEN);
    out[21] = (uint8_t)nlen;
    memcpy(out + 22, b.name, nlen);
    out[47] = 0;
    outLen = MULTI_BEACON_WIRE_LEN;
    return true;
}

bool multiDecodeBeacon(const uint8_t* buf, size_t len, MultiBeacon& out) {
    if (len != MULTI_BEACON_WIRE_LEN) return false;
    uint32_t senderId = 0, seq = 0;
    if (!readHeader(buf, len, MULTI_PKT_BEACON, senderId, seq)) return false;
    uint8_t role = buf[12];
    if (role > MULTI_ROLE_FOLLOWER) return false;
    uint8_t nlen = buf[21];
    if (nlen > HOSTNAME_MAX_LEN) return false;
    memset(&out, 0, sizeof(out));
    out.senderId = senderId;
    out.seq = seq;
    out.role = role;
    out.flags = buf[13];
    memcpy(out.groupTag, buf + 14, 4);
    memcpy(out.fw, buf + 18, 3);
    memcpy(out.name, buf + 22, nlen);
    out.name[nlen] = '\0';
    return true;
}

static bool prepareSignedPacket(uint8_t* out, size_t outCap, size_t wireLen,
                                uint8_t type, uint32_t senderId, uint32_t seq) {
    if (!out || outCap < wireLen) return false;
    memset(out, 0, wireLen);
    writeHeader(out, type, senderId, seq);
    return true;
}

static bool finishSignedPacket(uint8_t* out, size_t wireLen, const char* key,
                               MultiSha256Fn sha256, size_t& outLen) {
    if (!computeAuthTag(key, out, wireLen - 8, sha256, out + wireLen - 8)) return false;
    outLen = wireLen;
    return true;
}

static bool decodeSignedHeader(const uint8_t* buf, size_t len, size_t expectedLen,
                               uint8_t expectedType, const char* key, MultiSha256Fn sha256,
                               uint32_t& senderId, uint32_t& seq) {
    if (len != expectedLen) return false;
    if (!readHeader(buf, len, expectedType, senderId, seq)) return false;
    return verifyAuthTag(key, buf, len, sha256);
}

bool multiEncodeState(const MultiState& s, const char* key, MultiSha256Fn sha256,
                      uint8_t* out, size_t outCap, size_t& outLen) {
    if (s.weatherCount > MULTI_MAX_DEVICES) return false;
    if (!prepareSignedPacket(out, outCap, MULTI_STATE_WIRE_LEN, MULTI_PKT_STATE, s.senderId, s.seq)) return false;
    out[12] = s.slot;
    out[13] = s.count;
    out[14] = (uint8_t)((s.mode & 0x0F) | ((s.weatherCount & 0x0F) << 4));
    out[15] = s.flags;
    out[16] = s.contrast;
    out[17] = s.windKmh;
    putU32(out + 18, s.epochSec);
    putU16(out + 22, s.subSecMs);
    putU32(out + 24, (uint32_t)s.utcOffsetSec);
    putU32(out + 28, s.animElapsedMs);
    putU32(out + 32, s.timelapseLoopMs);
    for (uint8_t i = 0; i < s.weatherCount; i++) {
        uint8_t* dst = out + 36 + i * MULTI_WEATHER_SLOT_WIRE_LEN;
        const MultiWeatherSlot& w = s.weather[i];
        dst[0] = w.part;
        dst[1] = w.weather;
        dst[2] = w.light;
        dst[3] = w.precip;
        dst[4] = (uint8_t)w.temp;
        dst[5] = w.flags;
        uint8_t hc = w.hourCount > MULTI_MAX_TIMELINE_HOURS ? MULTI_MAX_TIMELINE_HOURS : w.hourCount;
        dst[6] = hc;
        memcpy(dst + 7, w.hours, hc);
    }
    return finishSignedPacket(out, MULTI_STATE_WIRE_LEN, key, sha256, outLen);
}

bool multiDecodeState(const uint8_t* buf, size_t len, const char* key, MultiSha256Fn sha256,
                      MultiState& out) {
    uint32_t senderId = 0, seq = 0;
    if (!decodeSignedHeader(buf, len, MULTI_STATE_WIRE_LEN, MULTI_PKT_STATE, key, sha256, senderId, seq)) {
        return false;
    }
    uint8_t mode = buf[14] & 0x0F;
    uint8_t weatherCount = (buf[14] >> 4) & 0x0F;
    if (mode > MULTI_MODE_TRAIN || weatherCount > MULTI_MAX_DEVICES) return false;
    memset(&out, 0, sizeof(out));
    out.senderId = senderId;
    out.seq = seq;
    out.slot = buf[12];
    out.count = buf[13];
    out.mode = mode;
    out.weatherCount = weatherCount;
    out.flags = buf[15];
    out.contrast = buf[16];
    out.windKmh = buf[17];
    out.epochSec = getU32(buf + 18);
    out.subSecMs = getU16(buf + 22);
    out.utcOffsetSec = (int32_t)getU32(buf + 24);
    out.animElapsedMs = getU32(buf + 28);
    out.timelapseLoopMs = getU32(buf + 32);
    for (uint8_t i = 0; i < weatherCount; i++) {
        const uint8_t* src = buf + 36 + i * MULTI_WEATHER_SLOT_WIRE_LEN;
        MultiWeatherSlot& w = out.weather[i];
        w.part = src[0];
        w.weather = src[1];
        w.light = src[2];
        w.precip = src[3];
        w.temp = (int8_t)src[4];
        w.flags = src[5];
        w.hourCount = src[6] > MULTI_MAX_TIMELINE_HOURS ? MULTI_MAX_TIMELINE_HOURS : src[6];
        memcpy(w.hours, src + 7, w.hourCount);
    }
    return true;
}

bool multiEncodeIdentify(const MultiIdentify& id, const char* key, MultiSha256Fn sha256,
                         uint8_t* out, size_t outCap, size_t& outLen) {
    if (!prepareSignedPacket(out, outCap, MULTI_IDENTIFY_WIRE_LEN, MULTI_PKT_IDENTIFY, id.senderId, id.seq)) {
        return false;
    }
    out[12] = id.durationSec;
    out[13] = id.slotNumber;
    return finishSignedPacket(out, MULTI_IDENTIFY_WIRE_LEN, key, sha256, outLen);
}

bool multiDecodeIdentify(const uint8_t* buf, size_t len, const char* key, MultiSha256Fn sha256,
                         MultiIdentify& out) {
    uint32_t senderId = 0, seq = 0;
    if (!decodeSignedHeader(buf, len, MULTI_IDENTIFY_WIRE_LEN, MULTI_PKT_IDENTIFY, key, sha256, senderId, seq)) {
        return false;
    }
    out.senderId = senderId;
    out.seq = seq;
    out.durationSec = buf[12];
    out.slotNumber = buf[13];
    return true;
}

bool multiEncodeInput(const MultiInput& in, const char* key, MultiSha256Fn sha256,
                      uint8_t* out, size_t outCap, size_t& outLen) {
    if (in.event != MULTI_INPUT_TAP && in.event != MULTI_INPUT_HOLD) return false;
    if (!prepareSignedPacket(out, outCap, MULTI_INPUT_WIRE_LEN, MULTI_PKT_INPUT, in.senderId, in.seq)) return false;
    out[12] = in.event;
    return finishSignedPacket(out, MULTI_INPUT_WIRE_LEN, key, sha256, outLen);
}

bool multiDecodeInput(const uint8_t* buf, size_t len, const char* key, MultiSha256Fn sha256,
                      MultiInput& out) {
    uint32_t senderId = 0, seq = 0;
    if (!decodeSignedHeader(buf, len, MULTI_INPUT_WIRE_LEN, MULTI_PKT_INPUT, key, sha256, senderId, seq)) {
        return false;
    }
    if (buf[12] != MULTI_INPUT_TAP && buf[12] != MULTI_INPUT_HOLD) return false;
    out.senderId = senderId;
    out.seq = seq;
    out.event = buf[12];
    return true;
}

// How far a is past b, across the wraparound
static int32_t seqAhead(uint32_t a, uint32_t b) { return (int32_t)(a - b); }

bool multiSeqFresh(uint32_t lastSeq, bool hasLast, uint32_t newSeq, uint32_t silentMs) {
    if (!hasLast || seqAhead(newSeq, lastSeq) > 0) return true;
    return newSeq != lastSeq && silentMs >= MULTI_SEQ_SILENCE_MS;
}

uint32_t multiNextInputSeq(uint32_t leaderSeq, uint32_t lastInputSeq) {
    // Two touches between two state packets need different numbers. (Far ahead: the leader restarted.)
    int32_t ahead = seqAhead(lastInputSeq, leaderSeq);
    return ahead >= 0 && ahead < MULTI_INPUT_MAX_AHEAD ? lastInputSeq + 1 : leaderSeq;
}

bool multiInputFresh(uint32_t leaderSeq, uint32_t lastSeq, bool hasLast, uint32_t newSeq) {
    int32_t ahead = seqAhead(newSeq, leaderSeq);
    if (ahead > MULTI_INPUT_MAX_AHEAD || ahead < -MULTI_INPUT_MAX_AGE) return false;
    return !hasLast || seqAhead(newSeq, lastSeq) > 0;
}

void multiPeerInit(MultiPeerTable& table) {
    memset(&table, 0, sizeof(table));
}

bool multiPeerUpsert(MultiPeerTable& table, const MultiBeacon& b, const uint8_t ip[4], uint32_t nowMs) {
    if (b.senderId == 0) return false;
    int existing = -1, empty = -1, oldest = 0;
    for (int i = 0; i < MULTI_MAX_PEERS; i++) {
        if (table.entries[i].used) {
            if (table.entries[i].chipId == b.senderId) {
                existing = i;
                break;
            }
            if ((uint32_t)(nowMs - table.entries[i].lastSeenMs) >
                (uint32_t)(nowMs - table.entries[oldest].lastSeenMs)) {
                oldest = i;
            }
        } else if (empty < 0) {
            empty = i;
        }
    }
    int idx = existing >= 0 ? existing : (empty >= 0 ? empty : oldest);
    MultiPeer& p = table.entries[idx];
    if (existing >= 0 && !multiSeqFresh(p.lastBeaconSeq, p.hasBeaconSeq, b.seq, nowMs - p.lastSeenMs)) {
        return false;
    }
    p.used = true;
    p.chipId = b.senderId;
    memcpy(p.ip, ip, 4);
    p.role = b.role;
    p.flags = b.flags;
    memcpy(p.groupTag, b.groupTag, 4);
    strncpy(p.name, b.name, HOSTNAME_MAX_LEN);
    p.name[HOSTNAME_MAX_LEN] = '\0';
    p.lastSeenMs = nowMs;
    p.lastBeaconSeq = b.seq;
    p.hasBeaconSeq = true;
    return true;
}

const MultiPeer* multiPeerFind(const MultiPeerTable& table, uint32_t chipId) {
    for (int i = 0; i < MULTI_MAX_PEERS; i++) {
        if (table.entries[i].used && table.entries[i].chipId == chipId) return &table.entries[i];
    }
    return nullptr;
}

void multiPeerPrune(MultiPeerTable& table, uint32_t nowMs, uint32_t expiryMs) {
    for (int i = 0; i < MULTI_MAX_PEERS; i++) {
        if (table.entries[i].used && intervalElapsed(nowMs, table.entries[i].lastSeenMs, expiryMs)) {
            table.entries[i].used = false;
        }
    }
}
