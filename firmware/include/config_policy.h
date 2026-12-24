// What a failed read of config.json means for a save (webserver.cpp: beginConfigUpdate)
#ifndef CONFIG_POLICY_H
#define CONFIG_POLICY_H
#include <ArduinoJson.h>

// True when the file itself is damaged: it is set aside and a new one started. Anything else (out of memory
// above all) says nothing about the file: the save must fail and leave it alone, or it would wipe the settings.
inline bool configFileCorrupt(DeserializationError error) {
    return error == DeserializationError::EmptyInput || error == DeserializationError::IncompleteInput ||
           error == DeserializationError::InvalidInput;
}
#endif // CONFIG_POLICY_H
