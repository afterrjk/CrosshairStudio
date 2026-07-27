#pragma once

#include <windows.h>
#include <string>
#include <vector>

namespace TrayMenu {

UINT Show(HWND owner, POINT anchor, bool crosshairVisible,
    const std::vector<std::wstring>& presets, const std::wstring& currentPreset,
    UINT toggleCommand, UINT settingsCommand, UINT exitCommand, UINT presetBase);

bool HandleMeasureItem(MEASUREITEMSTRUCT* measure);
bool HandleDrawItem(DRAWITEMSTRUCT* draw);

}  // namespace TrayMenu
