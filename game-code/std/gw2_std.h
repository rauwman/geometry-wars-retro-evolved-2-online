#pragma once
// The few standard functions the game module uses. The module is built on the player's computer without any system
// headers or libraries: the compiler's built-ins cover most of this, the rest comes from the program (GameModuleHost).
#include <limits.h>
#include <stddef.h>
#include <stdint.h>

extern "C" {
void* memcpy(void* dest, const void* source, size_t size) noexcept;
void* memmove(void* dest, const void* source, size_t size) noexcept;
void* memset(void* dest, int value, size_t size) noexcept;
int memcmp(const void* a, const void* b, size_t size) noexcept;
double fma(double a, double b, double c) noexcept;
float log2f(float value) noexcept;
float exp2f(float value) noexcept;
}

inline double sqrt(double value) noexcept { return __builtin_sqrt(value); }

namespace std {
using ::int8_t, ::int16_t, ::int32_t, ::int64_t, ::uint8_t, ::uint16_t, ::uint32_t, ::uint64_t;
using ::intptr_t, ::uintptr_t, ::size_t, ::ptrdiff_t;
using ::memcpy, ::memmove, ::memset, ::memcmp;
using ::fma, ::log2f, ::exp2f;

constexpr bool isnan(double value) noexcept { return __builtin_isnan(value); }

template <class To, class From>
  requires(sizeof(To) == sizeof(From))
constexpr To bit_cast(const From& from) noexcept {
  return __builtin_bit_cast(To, from);
}

enum memory_order { memory_order_relaxed, memory_order_seq_cst = __ATOMIC_SEQ_CST };
inline void atomic_thread_fence(memory_order) noexcept { __atomic_thread_fence(__ATOMIC_SEQ_CST); }
}  // namespace std
