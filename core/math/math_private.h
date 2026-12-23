// What the three files here take from NetBSD's headers.
#pragma once
#include <math.h>
#include <stdint.h>
#include <string.h>
#define GET_FLOAT_WORD(i, f) do { float f_ = (f); memcpy(&(i), &f_, 4); } while (0)
#define SET_FLOAT_WORD(f, i) do { uint32_t i_ = (uint32_t)(i); memcpy(&(f), &i_, 4); } while (0)
#define __ieee754_sqrtf sqrtf
