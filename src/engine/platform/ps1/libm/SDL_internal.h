#pragma once

#include <assert.h>
#include <stdint.h>
#include <string.h>

#define SDL_BIG_ENDIAN __ORDER_BIG_ENDIAN__
#define SDL_FLOATWORDORDER __FLOAT_WORD_ORDER__
#define SDL_assert assert
#define SDL_memset memset
#define SDL_arraysize(a) (sizeof(a) / sizeof((a)[0]))
#define SDL_zero(a) memset(&(a), 0, sizeof(a))
