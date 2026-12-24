// Slot arithmetic of the log ring buffer (weather.cpp): `head` is the oldest entry, `count` how many there are.
#ifndef LOG_RING_H
#define LOG_RING_H
#include <stddef.h>

// Where the next message goes; in a full ring that is the oldest entry (head then moves on by one)
inline size_t logWriteSlot(size_t head, size_t count, size_t capacity) { return (head + count) % capacity; }
// Where entry i is, 0 = the oldest
inline size_t logReadSlot(size_t head, size_t i, size_t capacity) { return (head + i) % capacity; }
#endif // LOG_RING_H
