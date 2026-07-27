#pragma once

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <gdiplus.h>
#include <string>

namespace UI {

enum class ThemeId {
    Tech = 0,
    Dark = 1,
    Light = 2,
    Red = 3,
    Orange = 4,
    Yellow = 5,
    Green = 6,
    Cyan = 7,
    Blue = 8,
    Purple = 9,
    Custom = 10,
};

enum class PanelId {
    Editor = 0,
    Calibration = 1,
    Library = 2,
    Presets = 3,
    Settings = 4,
};

enum class IconId {
    Editor,
    Calibration,
    Library,
    Presets,
    Settings,
    Eye,
    Target,
    Add,
    Import,
    Remove,
    Delete,
    Reset,
    Fullscreen,
    Save,
    Apply,
    Rename,
    Check,
    Close,
    Palette,
};

extern const wchar_t* FONT;
extern Gdiplus::Color BG;
extern Gdiplus::Color TOPBAR;
extern Gdiplus::Color SIDEBAR;
extern Gdiplus::Color SURFACE;
extern Gdiplus::Color SURFACE_ALT;
extern Gdiplus::Color BORDER;
extern Gdiplus::Color TEXT;
extern Gdiplus::Color TEXT_MUTED;
extern Gdiplus::Color ACCENT;
extern Gdiplus::Color ACCENT_SOFT;
extern Gdiplus::Color DANGER;
extern int RADIUS;

constexpr int SIDEBAR_WIDTH = 72;
constexpr int HEADER_HEIGHT = 72;

struct ShellLayout {
    RECT sidebar = {};
    RECT header = {};
    RECT content = {};
    RECT nav[4] = {};
    RECT settings = {};
};

void ApplyTheme(ThemeId theme);
void ApplyCustomTheme(const Gdiplus::Color& top, const Gdiplus::Color& sidebar,
    const Gdiplus::Color& body, const Gdiplus::Color& text);
ThemeId CurrentTheme();
bool IsLightTheme();
int PresetThemeCount();
const wchar_t* ThemeName(ThemeId theme);
void ThemeSwatches(ThemeId theme, Gdiplus::Color& top,
    Gdiplus::Color& sidebar, Gdiplus::Color& body);
Gdiplus::Color CustomTopColor();
Gdiplus::Color CustomSidebarColor();
Gdiplus::Color CustomBodyColor();
Gdiplus::Color CustomTextColor();
bool LoadBackgroundImage(const std::wstring& path);
void ClearBackgroundImage();
const std::wstring& BackgroundImagePath();
bool HasBackgroundImage();
void SetBackgroundOpacity(int opacity);
int BackgroundOpacity();
void SetBackgroundBlur(int blur);
int BackgroundBlur();
void DrawWindowBackground(Gdiplus::Graphics& graphics, const RECT& bounds);
Gdiplus::Color ChromeColor(const Gdiplus::Color& color, BYTE alpha = 220);
ShellLayout GetShellLayout(HWND hwnd, bool fullscreen = false);
void RoundedRect(Gdiplus::GraphicsPath& path, float x, float y, float w, float h, float radius);
void SectionLabel(Gdiplus::Graphics& graphics, const wchar_t* title, const wchar_t* detail, int x, int y);
void DrawIcon(Gdiplus::Graphics& graphics, IconId icon, const RECT& rect,
    const Gdiplus::Color& color, float strokeWidth = 1.7f);
void DrawSidebar(Gdiplus::Graphics& graphics, const ShellLayout& layout, PanelId activePanel);
const wchar_t* PanelTitle(PanelId panel);

}  // namespace UI
