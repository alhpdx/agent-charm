#pragma once
#include <stdint.h>
// Scratch buffer for one strip of eye pixels, and the length of each face in the DEMO reel (30 ticks a second).
alignas(4) static uint16_t strip[368*8];
constexpr unsigned clipStart[]={0,54,108,162,216,270,324,378};
