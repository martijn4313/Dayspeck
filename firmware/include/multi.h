// Dayspeck — ESP8266 multi-device WLAN discovery and UDP lockstep synchronization
#ifndef MULTI_H
#define MULTI_H

#include <Arduino.h>
#include "multisync.h"

struct MultiMember {
    uint32_t id;
    char     name[HOSTNAME_MAX_LEN + 1];
};

// Configured settings (loaded from config.json "multi")
extern uint8_t     multiRole;
extern String      multiKey;
extern MultiMember multiMembers[MULTI_MAX_DEVICES];
extern uint8_t     multiMemberCount;

// Device identity & ID helpers
uint32_t    multiSelfId();
const char* multiRoleName(uint8_t role);
uint8_t     multiRoleFromName(const char* name);
void        multiFormatId(uint32_t id, char* out, size_t size);
bool        multiParseId(const char* hex, uint32_t& out);
void        multiSha256(const uint8_t* data, size_t len, uint8_t out[32]);
void        multiGroupTagNow(uint8_t out[4]);

// Lifecycle
void multiInit();
void multiStop();
void multiOnWifiChanged(bool connected);
void multiNotifyConfigChanged();
void multiLoop(bool wifiConnected, bool weatherValid);

// Leader side
uint8_t multiLeaderSlot();
uint8_t multiLeaderCount();
bool    multiMemberOnline(uint32_t chipId);
void    multiLeaderSetState(const MultiState& st, bool immediate);
void    multiFlushLeader();
int     multiPopRemoteTouch();

// Follower side
bool              multiFollowerSynced();
const MultiState& multiFollowerState();
const char*       multiFollowerLeaderName();
void              multiFollowerNow(uint32_t& epochSec, uint16_t& subSecMs, unsigned long& animElapsedMs);
void              multiSendInput(uint8_t event);

// Identify & discovered peers
bool                  multiTriggerIdentify(uint32_t targetId, uint8_t slotNum);
bool                  multiIdentifyActive(uint8_t& slotNum);
const MultiPeerTable& multiPeers();

#endif // MULTI_H
