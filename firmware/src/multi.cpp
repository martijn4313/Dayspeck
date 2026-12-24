// Dayspeck — ESP8266 multi-device WLAN discovery and UDP lockstep synchronization
#include "multi.h"
#include "multisync.h"   // direct include so PlatformIO links firmware/lib/multisync
#include "config.h"
#include "app_state.h"
#include "touch.h"
#include "version.h"
#include "weather.h"     // logMessage
#include <ESP8266WiFi.h>
#include <WiFiUdp.h>
#include <bearssl/bearssl_hash.h>

uint8_t     multiRole = MULTI_ROLE_OFF;
String      multiKey;
MultiMember multiMembers[MULTI_MAX_DEVICES] = {};
uint8_t     multiMemberCount = 0;

static WiFiUDP udp;
static bool udpRunning = false;
static MultiPeerTable peerTable;
static uint32_t txSeq = 1;

// Leader state & repeat-send tracking
static MultiState leaderState = {};
static bool       leaderStateReady = false;
static bool       leaderStateDirty = false;
static bool       leaderRepeatPending = false;
static unsigned long leaderLastSendMs = 0;
static unsigned long leaderStateSetMs = 0;
static uint32_t   memberInputSeq[MULTI_MAX_DEVICES] = {};
static bool       memberHasInputSeq[MULTI_MAX_DEVICES] = {};
static int        pendingRemoteTouch = TOUCH_NONE;

// Follower state & interpolation tracking
static MultiState    followerState = {};
static bool          followerHaveState = false;
static unsigned long followerLastRxMs = 0;
static uint32_t      followerLastSeq = 0;
static bool          followerHasSeq = false;
static uint8_t       followerLeaderIp[4] = {};
static char          followerLeaderName[HOSTNAME_MAX_LEN + 1] = "";

// Beacon & prune timers
static unsigned long lastBeaconMs = 0;
static unsigned long lastPruneMs = 0;

// Identify overlay timer
static bool          identifyActive = false;
static uint8_t       identifySlot = 0;
static unsigned long identifyStartMs = 0;
static unsigned long identifyDurationMs = 0;

uint32_t multiSelfId() {
    return ESP.getChipId();
}

const char* multiRoleName(uint8_t role) {
    if (role == MULTI_ROLE_LEADER) return "leader";
    if (role == MULTI_ROLE_FOLLOWER) return "follower";
    return "off";
}

uint8_t multiRoleFromName(const char* name) {
    if (!name) return MULTI_ROLE_OFF;
    if (strcmp(name, "leader") == 0) return MULTI_ROLE_LEADER;
    if (strcmp(name, "follower") == 0) return MULTI_ROLE_FOLLOWER;
    return MULTI_ROLE_OFF;
}

void multiFormatId(uint32_t id, char* out, size_t size) {
    snprintf(out, size, "%06lx", (unsigned long)id);
}

bool multiParseId(const char* hex, uint32_t& out) {
    if (!hex || !hex[0]) return false;
    size_t len = strlen(hex);
    if (len > 8) return false;
    uint32_t v = 0;
    for (size_t i = 0; i < len; i++) {
        char c = hex[i];
        uint32_t d;
        if (c >= '0' && c <= '9') d = (uint32_t)(c - '0');
        else if (c >= 'a' && c <= 'f') d = (uint32_t)(c - 'a' + 10);
        else if (c >= 'A' && c <= 'F') d = (uint32_t)(c - 'A' + 10);
        else return false;
        v = (v << 4) | d;
    }
    if (v == 0) return false;
    out = v;
    return true;
}

void multiSha256(const uint8_t* data, size_t len, uint8_t out[32]) {
    br_sha256_context ctx;
    br_sha256_init(&ctx);
    br_sha256_update(&ctx, data, len);
    br_sha256_out(&ctx, out);
}

void multiGroupTagNow(uint8_t out[4]) {
    multiGroupTag(multiKey.c_str(), multiSha256, out);
}

static void startIdentifyLocal(uint8_t slotNum, uint8_t durationSec) {
    identifySlot = slotNum;
    identifyDurationMs = (unsigned long)(durationSec > 0 ? durationSec : MULTI_IDENTIFY_SEC) * 1000UL;
    identifyStartMs = millis();
    identifyActive = true;
    state.displayDirty = true;
}

void multiInit() {
    multiPeerInit(peerTable);
    txSeq = (ESP.random() ^ micros()) | 1u;
}

void multiStop() {
    if (udpRunning) {
        udp.stop();
        udpRunning = false;
    }
}

void multiOnWifiChanged(bool connected) {
    if (!connected) {
        multiStop();
        return;
    }
    if (!udpRunning) {
        udpRunning = udp.begin(MULTI_UDP_PORT) != 0;
        lastBeaconMs = millis() - MULTI_BEACON_MS;   // send an immediate discovery beacon
        lastPruneMs = millis();
    }
}

void multiNotifyConfigChanged() {
    if (multiRole != MULTI_ROLE_FOLLOWER) {
        followerHaveState = false;
        followerHasSeq = false;
        followerLeaderName[0] = '\0';
    }
    if (multiRole != MULTI_ROLE_LEADER) {
        leaderStateDirty = false;
        leaderRepeatPending = false;
        pendingRemoteTouch = TOUCH_NONE;
    } else {
        leaderStateDirty = true;
    }
    memset(memberHasInputSeq, 0, sizeof(memberHasInputSeq));
    lastBeaconMs = millis() - MULTI_BEACON_MS;
}

static void sendBeacon(bool wifiConnected, bool weatherValid) {
    if (!udpRunning || !wifiConnected) return;
    MultiBeacon b = {};
    b.senderId = multiSelfId();
    b.seq = ++txSeq;
    b.role = multiRole;
    if (wifiConnected) b.flags |= MULTI_BEACON_WIFI;
    if (weatherValid) b.flags |= MULTI_BEACON_WEATHER;
    if (multiKeyValid(multiKey.c_str())) b.flags |= MULTI_BEACON_HAS_KEY;
    multiGroupTagNow(b.groupTag);
    uint16_t fwv[3] = { 0, 0, 0 };
    parseVersion(FW_VERSION, fwv);
    for (int i = 0; i < 3; i++) b.fw[i] = fwv[i] > 255 ? 255 : (uint8_t)fwv[i];
    snprintf(b.name, sizeof(b.name), "%s", deviceName.c_str());

    uint8_t wire[MULTI_BEACON_WIRE_LEN];
    size_t len = 0;
    if (!multiEncodeBeacon(b, wire, sizeof(wire), len)) return;

    uint32_t ip = (uint32_t)WiFi.localIP();
    uint32_t mask = (uint32_t)WiFi.subnetMask();
    IPAddress bcast = mask != 0 ? IPAddress(ip | ~mask) : IPAddress(255, 255, 255, 255);
    udp.beginPacket(bcast, MULTI_UDP_PORT);
    udp.write(wire, len);
    udp.endPacket();
}

static void sendStateToFollowers() {
    if (!udpRunning || multiRole != MULTI_ROLE_LEADER || !leaderStateReady) return;
    if (!multiKeyValid(multiKey.c_str()) || multiMemberCount < 2) return;

    uint32_t self = multiSelfId();
    MultiState pkt = leaderState;
    uint32_t age = (uint32_t)(millis() - leaderStateSetMs);
    if (pkt.flags & MULTI_STATE_TIME_VALID) {
        uint32_t secAdd = age / 1000UL;
        uint32_t msRem = (uint32_t)pkt.subSecMs + (age % 1000UL);
        if (msRem >= 1000UL) {
            secAdd++;
            msRem -= 1000UL;
        }
        pkt.epochSec += secAdd;
        pkt.subSecMs = (uint16_t)msRem;
    }
    pkt.animElapsedMs += age;
    pkt.senderId = self;
    pkt.count = multiMemberCount;

    uint8_t wire[MULTI_STATE_WIRE_LEN];
    for (uint8_t i = 0; i < multiMemberCount; i++) {
        uint32_t id = multiMembers[i].id;
        if (id == 0 || id == self) continue;
        const MultiPeer* p = multiPeerFind(peerTable, id);
        if (!p) continue;
        pkt.slot = i;
        pkt.seq = ++txSeq;
        size_t len = 0;
        if (!multiEncodeState(pkt, multiKey.c_str(), multiSha256, wire, sizeof(wire), len)) continue;
        udp.beginPacket(IPAddress(p->ip[0], p->ip[1], p->ip[2], p->ip[3]), MULTI_UDP_PORT);
        udp.write(wire, len);
        udp.endPacket();
    }
}

static bool handleIncomingPacket() {
    int pktLen = udp.parsePacket();
    if (pktLen <= 0) return false;

    uint8_t buf[MULTI_MAX_PACKET_LEN];
    if (pktLen > (int)sizeof(buf)) {
        udp.flush();
        return true;
    }
    int n = udp.read(buf, sizeof(buf));
    if (n <= 0) return true;

    IPAddress rem = udp.remoteIP();
    uint8_t ip[4] = { rem[0], rem[1], rem[2], rem[3] };
    uint32_t self = multiSelfId();
    uint8_t ptype = multiPeekPacketType(buf, (size_t)n);

    if (ptype == MULTI_PKT_BEACON) {
        MultiBeacon b;
        if (!multiDecodeBeacon(buf, (size_t)n, b) || b.senderId == self) return true;
        multiPeerUpsert(peerTable, b, ip, millis());
        if (followerHaveState && b.senderId == followerState.senderId && b.name[0]) {
            snprintf(followerLeaderName, sizeof(followerLeaderName), "%s", b.name);
        }
        return true;
    }

    if (!multiKeyValid(multiKey.c_str())) return true;

    if (ptype == MULTI_PKT_STATE && multiRole == MULTI_ROLE_FOLLOWER) {
        MultiState s;
        if (!multiDecodeState(buf, (size_t)n, multiKey.c_str(), multiSha256, s) || s.senderId == self) return true;
        if (followerHaveState && s.senderId == followerState.senderId &&
            !multiSeqFresh(followerLastSeq, followerHasSeq, s.seq, (uint32_t)(millis() - followerLastRxMs))) {
            return true;
        }
        bool changed = !followerHaveState ||
                       s.mode != followerState.mode ||
                       s.slot != followerState.slot ||
                       s.count != followerState.count ||
                       s.flags != followerState.flags ||
                       s.contrast != followerState.contrast ||
                       s.windKmh != followerState.windKmh ||
                       s.weatherCount != followerState.weatherCount ||
                       memcmp(s.weather, followerState.weather, sizeof(s.weather)) != 0;
        followerState = s;
        followerHaveState = true;
        followerLastRxMs = millis();
        followerLastSeq = s.seq;
        followerHasSeq = true;
        memcpy(followerLeaderIp, ip, 4);
        const MultiPeer* p = multiPeerFind(peerTable, s.senderId);
        if (p && p->name[0]) snprintf(followerLeaderName, sizeof(followerLeaderName), "%s", p->name);
        else snprintf(followerLeaderName, sizeof(followerLeaderName), "%u.%u.%u.%u", ip[0], ip[1], ip[2], ip[3]);
        if (changed) state.displayDirty = true;
    } else if (ptype == MULTI_PKT_IDENTIFY && multiRole != MULTI_ROLE_OFF) {
        MultiIdentify id;
        if (!multiDecodeIdentify(buf, (size_t)n, multiKey.c_str(), multiSha256, id) || id.senderId == self) return true;
        startIdentifyLocal(id.slotNumber, id.durationSec);
    } else if (ptype == MULTI_PKT_INPUT && multiRole == MULTI_ROLE_LEADER) {
        MultiInput in;
        if (!multiDecodeInput(buf, (size_t)n, multiKey.c_str(), multiSha256, in) || in.senderId == self) return true;
        int idx = -1;
        for (uint8_t i = 0; i < multiMemberCount; i++) {
            if (multiMembers[i].id == in.senderId) { idx = i; break; }
        }
        if (idx < 0) return true;
        if (!multiInputFresh(txSeq, memberInputSeq[idx], memberHasInputSeq[idx], in.seq)) return true;
        memberInputSeq[idx] = in.seq;
        memberHasInputSeq[idx] = true;
        pendingRemoteTouch = (in.event == MULTI_INPUT_HOLD) ? TOUCH_LONG : TOUCH_SHORT;
    }
    return true;
}

void multiLoop(bool wifiConnected, bool weatherValid) {
    uint8_t dummySlot = 0;
    multiIdentifyActive(dummySlot);

    if (!wifiConnected) {
        multiStop();
        return;
    }
    if (!udpRunning) multiOnWifiChanged(true);

    for (int i = 0; i < 8 && udpRunning; i++) {
        if (!handleIncomingPacket()) break;
    }

    uint32_t now = millis();
    if (intervalElapsed(now, lastBeaconMs, MULTI_BEACON_MS)) {
        lastBeaconMs = now;
        sendBeacon(wifiConnected, weatherValid);
    }
    if (intervalElapsed(now, lastPruneMs, 5000UL)) {
        lastPruneMs = now;
        multiPeerPrune(peerTable, now, MULTI_PEER_EXPIRY_MS);
    }

    if (multiRole == MULTI_ROLE_LEADER && leaderStateReady) {
        uint32_t period = (leaderState.flags & MULTI_STATE_DISPLAY_OFF) ? MULTI_STATE_OFF_MS : MULTI_STATE_MS;
        if (leaderStateDirty) {
            leaderStateDirty = false;
            sendStateToFollowers();
            leaderLastSendMs = now;
            leaderRepeatPending = true;
        } else if (leaderRepeatPending && intervalElapsed(now, leaderLastSendMs, 50UL)) {
            leaderRepeatPending = false;
            sendStateToFollowers();
            leaderLastSendMs = now;
        } else if (intervalElapsed(now, leaderLastSendMs, period)) {
            sendStateToFollowers();
            leaderLastSendMs = now;
        }
    }
}

uint8_t multiLeaderSlot() {
    uint32_t self = multiSelfId();
    for (uint8_t i = 0; i < multiMemberCount; i++) {
        if (multiMembers[i].id == self) return i;
    }
    return 0;
}

uint8_t multiLeaderCount() {
    return multiMemberCount >= 2 ? multiMemberCount : 1;
}

bool multiMemberOnline(uint32_t chipId) {
    if (chipId == 0) return false;
    if (chipId == multiSelfId()) return true;
    return multiPeerFind(peerTable, chipId) != nullptr;
}

void multiLeaderSetState(const MultiState& st, bool immediate) {
    bool changed = !leaderStateReady ||
                   st.mode != leaderState.mode ||
                   st.flags != leaderState.flags ||
                   st.contrast != leaderState.contrast ||
                   st.windKmh != leaderState.windKmh ||
                   st.timelapseLoopMs != leaderState.timelapseLoopMs ||
                   st.weatherCount != leaderState.weatherCount ||
                   memcmp(st.weather, leaderState.weather, sizeof(st.weather)) != 0;
    leaderState = st;
    leaderStateSetMs = millis();
    leaderStateReady = true;
    if (immediate || changed) {
        leaderStateDirty = true;
    }
}

int multiPopRemoteTouch() {
    int ev = pendingRemoteTouch;
    pendingRemoteTouch = TOUCH_NONE;
    return ev;
}

bool multiFollowerSynced() {
    return multiRole == MULTI_ROLE_FOLLOWER && followerHaveState &&
           !intervalElapsed((uint32_t)millis(), (uint32_t)followerLastRxMs, MULTI_TIMEOUT_MS);
}

const MultiState& multiFollowerState() {
    return followerState;
}

const char* multiFollowerLeaderName() {
    return followerLeaderName;
}

void multiFollowerNow(uint32_t& epochSec, uint16_t& subSecMs, unsigned long& animElapsedMs) {
    uint32_t dt = (uint32_t)(millis() - followerLastRxMs);
    uint32_t secAdd = dt / 1000UL;
    uint32_t msRem = (uint32_t)followerState.subSecMs + (dt % 1000UL);
    if (msRem >= 1000UL) {
        secAdd++;
        msRem -= 1000UL;
    }
    epochSec = followerState.epochSec + secAdd;
    subSecMs = (uint16_t)msRem;
    animElapsedMs = followerState.animElapsedMs + (unsigned long)dt;
}

void multiSendInput(uint8_t event) {
    if (!udpRunning || !multiFollowerSynced() || !multiKeyValid(multiKey.c_str())) return;
    static uint32_t lastInputSeq = 0;
    lastInputSeq = multiNextInputSeq(followerLastSeq, lastInputSeq);
    MultiInput in = { multiSelfId(), lastInputSeq, event };
    uint8_t wire[MULTI_INPUT_WIRE_LEN];
    size_t len = 0;
    if (!multiEncodeInput(in, multiKey.c_str(), multiSha256, wire, sizeof(wire), len)) return;
    IPAddress dst(followerLeaderIp[0], followerLeaderIp[1], followerLeaderIp[2], followerLeaderIp[3]);
    for (int r = 0; r < 2; r++) {
        udp.beginPacket(dst, MULTI_UDP_PORT);
        udp.write(wire, len);
        udp.endPacket();
    }
}

bool multiTriggerIdentify(uint32_t targetId, uint8_t slotNum) {
    if (targetId == multiSelfId()) {
        startIdentifyLocal(slotNum, MULTI_IDENTIFY_SEC);
        return true;
    }
    if (!udpRunning || !multiKeyValid(multiKey.c_str())) return false;
    const MultiPeer* p = multiPeerFind(peerTable, targetId);
    if (!p) return false;
    MultiIdentify id = { multiSelfId(), ++txSeq, MULTI_IDENTIFY_SEC, slotNum };
    uint8_t wire[MULTI_IDENTIFY_WIRE_LEN];
    size_t len = 0;
    if (!multiEncodeIdentify(id, multiKey.c_str(), multiSha256, wire, sizeof(wire), len)) return false;
    IPAddress dst(p->ip[0], p->ip[1], p->ip[2], p->ip[3]);
    for (int r = 0; r < 2; r++) {
        udp.beginPacket(dst, MULTI_UDP_PORT);
        udp.write(wire, len);
        udp.endPacket();
    }
    return true;
}

bool multiIdentifyActive(uint8_t& slotNum) {
    if (identifyActive && intervalElapsed((uint32_t)millis(), (uint32_t)identifyStartMs, (uint32_t)identifyDurationMs)) {
        identifyActive = false;
        state.displayDirty = true;
    }
    slotNum = identifySlot;
    return identifyActive;
}

const MultiPeerTable& multiPeers() {
    return peerTable;
}
