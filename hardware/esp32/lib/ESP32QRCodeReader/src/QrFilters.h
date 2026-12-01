#pragma once
#include <stdint.h>
#include <stddef.h>
namespace qr_filters {
// 0 raw, 1 mild sharpen, 2 strong sharpen, 3 Gaussian, 4 median,
// 5 bicubic (destination 2w x 2h), 6 adaptive, 7 CLAHE.
int nextMode(unsigned mask, unsigned frame);
bool apply(int mode, const uint8_t* src, uint8_t* dst, int w, int h);
}
