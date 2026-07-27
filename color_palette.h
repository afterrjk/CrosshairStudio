#pragma once

#ifndef NOMINMAX
#define NOMINMAX
#endif

#include <windows.h>
#include <gdiplus.h>
#include <array>
#include <string>

namespace CrosshairPalette {

struct Swatch {
    const wchar_t* name;
    Gdiplus::Color color;
};

const std::array<Swatch, 8>& Presets();
bool IsPresetIndex(int index);
int FindPreset(const Gdiplus::Color& color);
Gdiplus::Color ColorForIndex(int index, const Gdiplus::Color& fallback);

// Opens the full Windows color palette and remembers its custom swatches.
bool Choose(HWND owner, const Gdiplus::Color& initial, Gdiplus::Color& selected);

std::wstring Serialize(const Gdiplus::Color& color);
Gdiplus::Color Deserialize(const wchar_t* value, const Gdiplus::Color& fallback);

}  // namespace CrosshairPalette
