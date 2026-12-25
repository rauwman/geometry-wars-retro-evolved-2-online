#pragma once
// The game's memory, for the hooks: numbers there are big endian.
#include <cstdint>

#include <rex/memory/endian.h>

namespace gw2 {
template <class T> T Get(const uint8_t* base, uint32_t at) { return rex::memory::load_and_swap<T>(base + at); }
template <class T> void Put(uint8_t* base, uint32_t at, T value) { rex::memory::store_and_swap<T>(base + at, value); }

inline uint16_t GetU16(const uint8_t* base, uint32_t at) { return Get<uint16_t>(base, at); }
inline uint32_t GetU32(const uint8_t* base, uint32_t at) { return Get<uint32_t>(base, at); }
inline uint64_t GetU64(const uint8_t* base, uint32_t at) { return Get<uint64_t>(base, at); }
inline float GetFloat(const uint8_t* base, uint32_t at) { return Get<float>(base, at); }
inline void PutU16(uint8_t* base, uint32_t at, uint16_t value) { Put(base, at, value); }
inline void PutU32(uint8_t* base, uint32_t at, uint32_t value) { Put(base, at, value); }
inline void PutU64(uint8_t* base, uint32_t at, uint64_t value) { Put(base, at, value); }
inline void PutFloat(uint8_t* base, uint32_t at, float value) { Put(base, at, value); }
}  // namespace gw2
