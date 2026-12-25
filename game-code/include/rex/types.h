#pragma once
// Stands in for the SDK's rex/types.h: the integer names its PPC headers and the generated code use.
#include <cstdint>

namespace rex {
using u8 = uint8_t;
using u16 = uint16_t;
using u32 = uint32_t;
using u64 = uint64_t;
using i8 = int8_t;
using i16 = int16_t;
using i32 = int32_t;
using i64 = int64_t;
using f32 = float;
using f64 = double;
}  // namespace rex

using rex::u8, rex::u16, rex::u32, rex::u64, rex::i8, rex::i16, rex::i32, rex::i64, rex::f32, rex::f64;
