#include "color_palette.h"

#include <commdlg.h>
#include <cwchar>

namespace CrosshairPalette {
namespace {

const std::array<Swatch, 8> kPresets = {{
    {L"红色", Gdiplus::Color(255, 255, 0, 0)},
    {L"蓝色", Gdiplus::Color(255, 0, 150, 255)},
    {L"绿色", Gdiplus::Color(255, 0, 255, 0)},
    {L"黄色", Gdiplus::Color(255, 255, 255, 0)},
    {L"紫色", Gdiplus::Color(255, 200, 0, 255)},
    {L"青色", Gdiplus::Color(255, 0, 255, 255)},
    {L"橙色", Gdiplus::Color(255, 255, 165, 0)},
    {L"粉色", Gdiplus::Color(255, 255, 105, 180)},
}};

COLORREF kCustomColors[16] = {
    RGB(255, 64, 64), RGB(255, 145, 48), RGB(255, 220, 64), RGB(80, 220, 120),
    RGB(48, 210, 210), RGB(55, 145, 255), RGB(145, 90, 255), RGB(235, 95, 185),
    RGB(255, 255, 255), RGB(224, 224, 224), RGB(176, 176, 176), RGB(128, 128, 128),
    RGB(88, 88, 88), RGB(48, 48, 48), RGB(20, 20, 20), RGB(0, 0, 0),
};

bool SameRgb(const Gdiplus::Color& left, const Gdiplus::Color& right) {
    return left.GetR() == right.GetR() && left.GetG() == right.GetG() &&
        left.GetB() == right.GetB();
}

}  // namespace

const std::array<Swatch, 8>& Presets() {
    return kPresets;
}

bool IsPresetIndex(int index) {
    return index >= 0 && index < static_cast<int>(kPresets.size());
}

int FindPreset(const Gdiplus::Color& color) {
    for (int index = 0; index < static_cast<int>(kPresets.size()); ++index) {
        if (SameRgb(color, kPresets[index].color)) return index;
    }
    return -1;
}

Gdiplus::Color ColorForIndex(int index, const Gdiplus::Color& fallback) {
    return IsPresetIndex(index) ? kPresets[index].color : fallback;
}

bool Choose(HWND owner, const Gdiplus::Color& initial, Gdiplus::Color& selected) {
    CHOOSECOLORW chooser = {};
    chooser.lStructSize = sizeof(chooser);
    chooser.hwndOwner = owner;
    chooser.rgbResult = RGB(initial.GetR(), initial.GetG(), initial.GetB());
    chooser.lpCustColors = kCustomColors;
    chooser.Flags = CC_FULLOPEN | CC_RGBINIT | CC_ANYCOLOR;
    if (!ChooseColorW(&chooser)) return false;

    selected = Gdiplus::Color(255, GetRValue(chooser.rgbResult),
        GetGValue(chooser.rgbResult), GetBValue(chooser.rgbResult));
    return true;
}

std::wstring Serialize(const Gdiplus::Color& color) {
    const unsigned int value = (static_cast<unsigned int>(color.GetR()) << 16) |
        (static_cast<unsigned int>(color.GetG()) << 8) |
        static_cast<unsigned int>(color.GetB());
    return std::to_wstring(value);
}

Gdiplus::Color Deserialize(const wchar_t* value, const Gdiplus::Color& fallback) {
    if (!value || !value[0]) return fallback;
    wchar_t* end = nullptr;
    const unsigned long parsed = std::wcstoul(value, &end, 10);
    if (end == value || *end != L'\0' || parsed > 0xFFFFFFUL) return fallback;
    return Gdiplus::Color(255, static_cast<BYTE>((parsed >> 16) & 0xFF),
        static_cast<BYTE>((parsed >> 8) & 0xFF), static_cast<BYTE>(parsed & 0xFF));
}

}  // namespace CrosshairPalette
