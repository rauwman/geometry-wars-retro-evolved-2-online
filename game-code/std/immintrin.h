#pragma once
// The compiler's own header of this name brings in every instruction set it knows. The game code needs these.
#define __IMMINTRIN_H
#include <nmmintrin.h>
#if defined(__AVX2__)
#include <avxintrin.h>
#include <avx2intrin.h>
#include <fmaintrin.h>
#endif
