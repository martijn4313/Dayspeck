// Dayspeck — shared non-streaming ArduinoJson entry points so template code is emitted once
#ifndef JSON_IO_H
#define JSON_IO_H

#include <Arduino.h>
#include <ArduinoJson.h>

DeserializationError parseJsonText(JsonDocument& doc, const String& text);
DeserializationError parseJsonStream(JsonDocument& doc, Stream& stream, JsonDocument* filter = nullptr);
size_t formatJsonText(const JsonDocument& doc, String& out);

#endif // JSON_IO_H
