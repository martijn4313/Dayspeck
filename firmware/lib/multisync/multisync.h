// Dayspeck — Pure binary LAN sync protocol and peer table for multi-device rows.
// Zero Arduino dependencies: unit tested natively with `pio test -e native`.

#ifndef MULTISYNC_H
#define MULTISYNC_H

#include <stddef.h>
#include <stdint.h>
#include "motologic.h"   // HOSTNAME_MAX_LEN, MULTI_MAX_DEVICES, intervalElapsed

#define MULTI_UDP_PORT            41327
#define MULTI_PROTO_VERSION       1
#define MULTI_MAX_PEERS           10
#define MULTI_KEY_MIN_LEN         4
#define MULTI_KEY_MAX_LEN         32
#define MULTI_MAX_TIMELINE_HOURS  7

// Device role
#define MULTI_ROLE_OFF            0
#define MULTI_ROLE_LEADER         1
#define MULTI_ROLE_FOLLOWER       2

// Spanned screen modes
#define MULTI_MODE_NONE           0
#define MULTI_MODE_CLOCK          1
#define MULTI_MODE_WEATHER        2
#define MULTI_MODE_BOTH           3
#define MULTI_MODE_TRAIN          4

// Packet types
#define MULTI_PKT_BEACON          1
#define MULTI_PKT_STATE           2
#define MULTI_PKT_IDENTIFY        3
#define MULTI_PKT_INPUT           4

// Touch input events forwarded from Followers to Leader
#define MULTI_INPUT_TAP           1
#define MULTI_INPUT_HOLD          2

// Beacon flags
#define MULTI_BEACON_WIFI         0x01
#define MULTI_BEACON_WEATHER      0x02
#define MULTI_BEACON_HAS_KEY      0x04

// State flags
#define MULTI_STATE_TIME_VALID    0x01
#define MULTI_STATE_WEATHER_OK    0x02
#define MULTI_STATE_NIGHT         0x04
#define MULTI_STATE_DISPLAY_OFF   0x08
#define MULTI_STATE_NL            0x10
#define MULTI_STATE_FAHRENHEIT    0x20
#define MULTI_STATE_AUTUMN_LEAF   0x40

// Weather slot flags
#define MULTI_SLOT_VALID          0x01
#define MULTI_SLOT_NOW            0x02
#define MULTI_SLOT_AFTER_SLEEP    0x04

#define MULTI_TEMP_INVALID        ((int8_t)-128)

// Fixed wire sizes (bytes)
#define MULTI_BEACON_WIRE_LEN       48
#define MULTI_WEATHER_SLOT_WIRE_LEN 14
#define MULTI_STATE_WIRE_LEN        128
#define MULTI_IDENTIFY_WIRE_LEN     24
#define MULTI_INPUT_WIRE_LEN        22
#define MULTI_MAX_PACKET_LEN        128

// SHA-256 callback provided by the platform (BearSSL on ESP8266, pure C in native tests)
typedef void (*MultiSha256Fn)(const uint8_t* data, size_t len, uint8_t out[32]);

struct MultiBeacon {
    uint32_t senderId;
    uint32_t seq;
    uint8_t  role;
    uint8_t  flags;
    uint8_t  groupTag[4];
    uint8_t  fw[3];
    char     name[HOSTNAME_MAX_LEN + 1];
};

struct MultiWeatherSlot {
    uint8_t part;
    uint8_t weather;
    uint8_t light;
    uint8_t precip;
    int8_t  temp;          // already in display units (C or F); MULTI_TEMP_INVALID if invalid
    uint8_t flags;
    uint8_t hourCount;     // 0..MULTI_MAX_TIMELINE_HOURS
    uint8_t hours[MULTI_MAX_TIMELINE_HOURS];
};

struct MultiState {
    uint32_t         senderId;
    uint32_t         seq;
    uint8_t          slot;
    uint8_t          count;
    uint8_t          mode;
    uint8_t          flags;
    uint8_t          contrast;
    uint8_t          windKmh;
    uint32_t         epochSec;
    uint16_t         subSecMs;
    int32_t          utcOffsetSec;
    uint32_t         animElapsedMs;
    uint32_t         timelapseLoopMs;
    uint8_t          weatherCount;   // 0..MULTI_MAX_DEVICES
    MultiWeatherSlot weather[MULTI_MAX_DEVICES];
};

struct MultiIdentify {
    uint32_t senderId;
    uint32_t seq;
    uint8_t  durationSec;
    uint8_t  slotNumber;   // 1..6 or 0 if unassigned
};

struct MultiInput {
    uint32_t senderId;
    uint32_t seq;
    uint8_t  event;        // MULTI_INPUT_TAP or MULTI_INPUT_HOLD
};

// Group key validation: MULTI_KEY_MIN_LEN..MULTI_KEY_MAX_LEN printable ASCII characters (0x20..0x7E)
bool multiKeyValid(const char* key);

// 4-byte group fingerprint from key (0,0,0,0 when key is empty or invalid)
void multiGroupTag(const char* key, MultiSha256Fn sha256, uint8_t out[4]);

// Pack/unpack one timeline hour (sky 0..7, precip 0..3, windy bool) into 1 byte
uint8_t multiPackHour(uint8_t sky, uint8_t precip, bool windy);
void    multiUnpackHour(uint8_t packed, uint8_t& sky, uint8_t& precip, bool& windy);

// Sample source timeline index when srcCount > outCount (outCount <= MULTI_MAX_TIMELINE_HOURS)
size_t  multiSelectHourIndex(size_t outIdx, size_t outCount, size_t srcCount);

// Peek packet type from raw UDP datagram without verifying auth tag (returns 0 if invalid header)
uint8_t multiPeekPacketType(const uint8_t* buf, size_t len);

// Encode/decode functions return true on success; STATE/IDENTIFY/INPUT fail closed when key is invalid.
bool multiEncodeBeacon(const MultiBeacon& b, uint8_t* out, size_t outCap, size_t& outLen);
bool multiDecodeBeacon(const uint8_t* buf, size_t len, MultiBeacon& out);

bool multiEncodeState(const MultiState& s, const char* key, MultiSha256Fn sha256,
                      uint8_t* out, size_t outCap, size_t& outLen);
bool multiDecodeState(const uint8_t* buf, size_t len, const char* key, MultiSha256Fn sha256,
                      MultiState& out);

bool multiEncodeIdentify(const MultiIdentify& id, const char* key, MultiSha256Fn sha256,
                         uint8_t* out, size_t outCap, size_t& outLen);
bool multiDecodeIdentify(const uint8_t* buf, size_t len, const char* key, MultiSha256Fn sha256,
                         MultiIdentify& out);

bool multiEncodeInput(const MultiInput& in, const char* key, MultiSha256Fn sha256,
                      uint8_t* out, size_t outCap, size_t& outLen);
bool multiDecodeInput(const uint8_t* buf, size_t len, const char* key, MultiSha256Fn sha256,
                      MultiInput& out);

// Anti-replay check of a sender's sequence number: only forward. A device that restarted has a new random number,
// which may be lower: that is accepted once nothing newer was accepted from it for MULTI_SEQ_SILENCE_MS
// (silentMs: how long ago the last one was).
#define MULTI_SEQ_SILENCE_MS      15000UL
bool multiSeqFresh(uint32_t lastSeq, bool hasLast, uint32_t newSeq, uint32_t silentMs);

// Touches are rare, so silence says nothing there. A follower numbers them after the leader's latest state packet
// instead, and the leader only takes numbers close to its own current one, each newer than the member's last.
#define MULTI_INPUT_MAX_AGE       256
#define MULTI_INPUT_MAX_AHEAD     16
uint32_t multiNextInputSeq(uint32_t leaderSeq, uint32_t lastInputSeq);
bool     multiInputFresh(uint32_t leaderSeq, uint32_t lastSeq, bool hasLast, uint32_t newSeq);

// Discovered peer tracking table
struct MultiPeer {
    bool     used;
    uint32_t chipId;
    uint8_t  ip[4];
    uint8_t  role;
    uint8_t  flags;
    uint8_t  groupTag[4];
    char     name[HOSTNAME_MAX_LEN + 1];
    uint32_t lastSeenMs;
    uint32_t lastBeaconSeq;
    bool     hasBeaconSeq;
};

struct MultiPeerTable {
    MultiPeer entries[MULTI_MAX_PEERS];
};

void             multiPeerInit(MultiPeerTable& table);
bool             multiPeerUpsert(MultiPeerTable& table, const MultiBeacon& b, const uint8_t ip[4], uint32_t nowMs);
const MultiPeer* multiPeerFind(const MultiPeerTable& table, uint32_t chipId);
void             multiPeerPrune(MultiPeerTable& table, uint32_t nowMs, uint32_t expiryMs);

#endif // MULTISYNC_H
