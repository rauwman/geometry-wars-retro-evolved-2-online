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
using ::fma, ::log2f, ::exp2f, ::sqrt;
inline float sqrt(float value) noexcept { return __builtin_sqrtf(value); }
inline float log2(float value) noexcept { return ::log2f(value); }
inline float exp2(float value) noexcept { return ::exp2f(value); }

constexpr bool isnan(double value) noexcept { return __builtin_isnan(value); }

template <class To, class From>
  requires(sizeof(To) == sizeof(From))
constexpr To bit_cast(const From& from) noexcept {
  return __builtin_bit_cast(To, from);
}

constexpr int countl_zero(uint32_t value) noexcept { return value ? __builtin_clz(value) : 32; }
constexpr int countl_zero(uint64_t value) noexcept { return value ? __builtin_clzll(value) : 64; }
constexpr int bit_width(uint32_t value) noexcept { return 32 - countl_zero(value); }
constexpr int bit_width(uint64_t value) noexcept { return 64 - countl_zero(value); }

// The compiler makes these from {a, b, c} and knows the two members.
template <class T>
class initializer_list {
  const T* first;
  size_t count;

 public:
  constexpr size_t size() const noexcept { return count; }
  constexpr const T* begin() const noexcept { return first; }
  constexpr const T* end() const noexcept { return first + count; }
};

template <class A, class B>
inline constexpr bool is_same_v = __is_same(A, B);
template <class T>
inline constexpr bool is_floating_point_v = __is_floating_point(T);
template <class T>
inline constexpr bool is_signed_v = T(-1) < T(0);
template <class T>
inline constexpr bool is_unsigned_v = !is_signed_v<T>;
template <bool B, class T, class F>
struct conditional {
  using type = T;
};
template <class T, class F>
struct conditional<false, T, F> {
  using type = F;
};
template <bool B, class T, class F>
using conditional_t = typename conditional<B, T, F>::type;

template <class T, size_t N>
struct array {
  T items[N];
  constexpr T& operator[](size_t i) noexcept { return items[i]; }
  constexpr const T& operator[](size_t i) const noexcept { return items[i]; }
  constexpr T* data() noexcept { return items; }
  constexpr const T* data() const noexcept { return items; }
  constexpr T* begin() noexcept { return items; }
  constexpr T* end() noexcept { return items + N; }
  constexpr const T* begin() const noexcept { return items; }
  constexpr const T* end() const noexcept { return items + N; }
  constexpr size_t size() const noexcept { return N; }
};

enum memory_order {
  memory_order_relaxed = __ATOMIC_RELAXED,
  memory_order_acquire = __ATOMIC_ACQUIRE,
  memory_order_release = __ATOMIC_RELEASE,
  memory_order_acq_rel = __ATOMIC_ACQ_REL,
  memory_order_seq_cst = __ATOMIC_SEQ_CST,
};
inline __attribute__((always_inline)) void atomic_thread_fence(memory_order order) noexcept {
  __atomic_thread_fence(order);
}

template <class T>
struct atomic {
  T value;
  __attribute__((always_inline)) bool compare_exchange_strong(T& expected, T desired, memory_order success,
                                                              memory_order failure) noexcept {
    return __atomic_compare_exchange_n(&value, &expected, desired, false, success, failure);
  }
};
}  // namespace std
