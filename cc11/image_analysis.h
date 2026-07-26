#pragma once

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <gdiplus.h>

namespace ImageAnalysis {

// Returns true when the visible pixels form a single-color or neutral,
// low-complexity mask that can be safely recolored while preserving alpha.
bool IsTintable(Gdiplus::Image* image);

}  // namespace ImageAnalysis
