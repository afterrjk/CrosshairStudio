#define UNICODE
#define _UNICODE
#define NOMINMAX

#include "ui_shell.h"

#include <algorithm>
#include <cmath>
#include <memory>

using namespace Gdiplus;

namespace UI {

const wchar_t* FONT = L"Microsoft YaHei UI";
Color BG;
Color TOPBAR;
Color SIDEBAR;
Color SURFACE;
Color SURFACE_ALT;
Color BORDER;
Color TEXT;
Color TEXT_MUTED;
Color ACCENT;
Color ACCENT_SOFT;
Color DANGER;
int RADIUS = 6;

static ThemeId g_theme = ThemeId::Light;
static Color g_customTop(255, 28, 35, 48);
static Color g_customSidebar(255, 13, 17, 24);
static Color g_customBody(255, 20, 26, 35);
static Color g_customText(255, 240, 244, 248);
static std::wstring g_backgroundPath;
static std::unique_ptr<Image> g_backgroundSource;
static std::unique_ptr<Bitmap> g_backgroundProxy;
static int g_backgroundOpacity = 45;
static int g_backgroundBlur = 8;

struct ThemeDefinition {
    ThemeId id;
    const wchar_t* name;
    Color top;
    Color sidebar;
    Color body;
    Color surface;
    Color surfaceAlt;
    Color border;
    Color text;
    Color muted;
    Color accent;
};

static const ThemeDefinition THEMES[] = {
    {ThemeId::Tech, L"科技风", Color(255,20,21,58), Color(255,5,10,29), Color(255,6,23,34),
        Color(255,17,34,45), Color(255,25,45,59), Color(255,52,76,96),
        Color(255,235,247,255), Color(255,139,169,188), Color(255,41,226,210)},
    {ThemeId::Dark, L"深色", Color(255,23,25,28), Color(255,13,14,16), Color(255,18,19,21),
        Color(255,29,31,34), Color(255,38,41,45), Color(255,55,59,64),
        Color(255,239,242,244), Color(255,151,158,164), Color(255,64,169,255)},
    {ThemeId::Light, L"浅色", Color(255,252,253,254), Color(255,235,240,243), Color(255,244,247,249),
        Color(255,255,255,255), Color(255,232,239,242), Color(255,207,216,221),
        Color(255,28,35,39), Color(255,100,112,119), Color(255,0,137,123)},
    {ThemeId::Red, L"红色", Color(255,58,18,25), Color(255,25,7,12), Color(255,35,11,17),
        Color(255,49,18,25), Color(255,63,23,31), Color(255,91,39,47),
        Color(255,255,241,243), Color(255,198,151,158), Color(255,255,82,105)},
    {ThemeId::Orange, L"橙色", Color(255,61,31,12), Color(255,27,13,6), Color(255,39,20,9),
        Color(255,54,29,14), Color(255,69,38,18), Color(255,96,57,31),
        Color(255,255,246,238), Color(255,205,166,137), Color(255,255,151,61)},
    {ThemeId::Yellow, L"黄色", Color(255,55,46,10), Color(255,25,21,5), Color(255,36,31,8),
        Color(255,50,43,12), Color(255,64,55,15), Color(255,91,80,30),
        Color(255,255,252,229), Color(255,199,190,133), Color(255,246,211,58)},
    {ThemeId::Green, L"绿色", Color(255,15,51,33), Color(255,6,23,15), Color(255,9,34,22),
        Color(255,14,48,32), Color(255,20,61,41), Color(255,35,86,60),
        Color(255,235,255,244), Color(255,139,194,161), Color(255,57,219,130)},
    {ThemeId::Cyan, L"青色", Color(255,10,49,55), Color(255,4,22,26), Color(255,7,33,38),
        Color(255,12,47,53), Color(255,17,61,68), Color(255,31,85,94),
        Color(255,235,253,255), Color(255,135,190,196), Color(255,39,214,224)},
    {ThemeId::Blue, L"蓝色", Color(255,14,37,68), Color(255,6,16,31), Color(255,9,25,46),
        Color(255,14,37,62), Color(255,20,48,79), Color(255,35,69,106),
        Color(255,239,247,255), Color(255,142,174,202), Color(255,70,156,255)},
    {ThemeId::Purple, L"紫色", Color(255,44,22,69), Color(255,20,9,31), Color(255,30,15,46),
        Color(255,43,23,61), Color(255,55,31,77), Color(255,78,46,103),
        Color(255,250,242,255), Color(255,185,155,204), Color(255,182,103,255)},
};

static const ThemeDefinition* FindTheme(ThemeId theme) {
    for (const auto& definition : THEMES) if (definition.id == theme) return &definition;
    return &THEMES[0];
}

static Color Shift(const Color& color, int delta) {
    auto channel = [delta](BYTE value) { return (BYTE)std::max(0, std::min(255, (int)value + delta)); };
    return Color(255, channel(color.GetR()), channel(color.GetG()), channel(color.GetB()));
}

static void RebuildBackgroundProxy() {
    g_backgroundProxy.reset();
    if (!g_backgroundSource || g_backgroundBlur <= 0) return;
    int sourceW = std::max(1, (int)g_backgroundSource->GetWidth());
    int sourceH = std::max(1, (int)g_backgroundSource->GetHeight());
    float divisor = 1.0f + g_backgroundBlur * 0.45f;
    int targetW = std::max(36, (int)(sourceW / divisor));
    int targetH = std::max(36, (int)(sourceH / divisor));
    float maxScale = std::min(640.0f / targetW, 360.0f / targetH);
    if (maxScale < 1.0f) { targetW = std::max(36, (int)(targetW * maxScale)); targetH = std::max(36, (int)(targetH * maxScale)); }
    g_backgroundProxy = std::make_unique<Bitmap>(targetW, targetH, PixelFormat32bppARGB);
    Graphics proxy(g_backgroundProxy.get());
    proxy.SetCompositingMode(CompositingModeSourceCopy);
    proxy.SetInterpolationMode(InterpolationModeHighQualityBicubic);
    proxy.DrawImage(g_backgroundSource.get(), 0, 0, targetW, targetH);
}

void ApplyTheme(ThemeId theme) {
    g_theme = theme;
    if (theme == ThemeId::Custom) {
        TOPBAR = g_customTop;
        SIDEBAR = g_customSidebar;
        BG = g_customBody;
        SURFACE = Shift(g_customBody, 12);
        SURFACE_ALT = Shift(g_customBody, 24);
        BORDER = Shift(g_customBody, 48);
        TEXT = g_customText;
        TEXT_MUTED = Color(255, (BYTE)((g_customText.GetR() + g_customBody.GetR()) / 2),
            (BYTE)((g_customText.GetG() + g_customBody.GetG()) / 2),
            (BYTE)((g_customText.GetB() + g_customBody.GetB()) / 2));
        ACCENT = Color(255, 45, 211, 184);
    } else {
        const ThemeDefinition* definition = FindTheme(theme);
        TOPBAR = definition->top;
        SIDEBAR = definition->sidebar;
        BG = definition->body;
        SURFACE = definition->surface;
        SURFACE_ALT = definition->surfaceAlt;
        BORDER = definition->border;
        TEXT = definition->text;
        TEXT_MUTED = definition->muted;
        ACCENT = definition->accent;
    }
    ACCENT_SOFT = Color(46, ACCENT.GetR(), ACCENT.GetG(), ACCENT.GetB());
    DANGER = Color(255, 242, 87, 103);
}

void ApplyCustomTheme(const Color& top, const Color& sidebar, const Color& body, const Color& text) {
    g_customTop = Color(255, top.GetR(), top.GetG(), top.GetB());
    g_customSidebar = Color(255, sidebar.GetR(), sidebar.GetG(), sidebar.GetB());
    g_customBody = Color(255, body.GetR(), body.GetG(), body.GetB());
    g_customText = Color(255, text.GetR(), text.GetG(), text.GetB());
    ApplyTheme(ThemeId::Custom);
}

ThemeId CurrentTheme() { return g_theme; }
bool IsLightTheme() {
    int luminance = (int)BG.GetR() * 299 + (int)BG.GetG() * 587 + (int)BG.GetB() * 114;
    return luminance >= 155000;
}
int PresetThemeCount() { return (int)(sizeof(THEMES) / sizeof(THEMES[0])); }
const wchar_t* ThemeName(ThemeId theme) { return theme == ThemeId::Custom ? L"自定义" : FindTheme(theme)->name; }
void ThemeSwatches(ThemeId theme, Color& top, Color& sidebar, Color& body) {
    if (theme == ThemeId::Custom) { top = g_customTop; sidebar = g_customSidebar; body = g_customBody; return; }
    const ThemeDefinition* definition = FindTheme(theme);
    top = definition->top; sidebar = definition->sidebar; body = definition->body;
}
Color CustomTopColor() { return g_customTop; }
Color CustomSidebarColor() { return g_customSidebar; }
Color CustomBodyColor() { return g_customBody; }
Color CustomTextColor() { return g_customText; }

bool LoadBackgroundImage(const std::wstring& path) {
    std::unique_ptr<Image> image(Image::FromFile(path.c_str()));
    if (!image || image->GetLastStatus() != Ok || image->GetWidth() < 1 || image->GetHeight() < 1) return false;
    g_backgroundSource = std::move(image);
    g_backgroundPath = path;
    RebuildBackgroundProxy();
    return true;
}
void ClearBackgroundImage() { g_backgroundProxy.reset(); g_backgroundSource.reset(); g_backgroundPath.clear(); }
const std::wstring& BackgroundImagePath() { return g_backgroundPath; }
bool HasBackgroundImage() { return g_backgroundSource != nullptr; }
void SetBackgroundOpacity(int opacity) { g_backgroundOpacity = std::max(0, std::min(100, opacity)); }
int BackgroundOpacity() { return g_backgroundOpacity; }
void SetBackgroundBlur(int blur) { g_backgroundBlur = std::max(0, std::min(30, blur)); RebuildBackgroundProxy(); }
int BackgroundBlur() { return g_backgroundBlur; }

void DrawWindowBackground(Graphics& graphics, const RECT& bounds) {
    int width = bounds.right - bounds.left, height = bounds.bottom - bounds.top;
    if (width <= 0 || height <= 0) return;
    if (g_theme == ThemeId::Tech && !HasBackgroundImage()) {
        LinearGradientBrush base(Point(bounds.left, bounds.top), Point(bounds.right, bounds.bottom),
            Color(255, 4, 38, 50), Color(255, 43, 18, 70));
        graphics.FillRectangle(&base, bounds.left, bounds.top, width, height);
        LinearGradientBrush highlight(Point(bounds.left, bounds.top), Point(bounds.right, bounds.top),
            Color(70, 0, 230, 215), Color(45, 105, 75, 255));
        graphics.FillRectangle(&highlight, bounds.left, bounds.top, width, std::max(72, height / 3));
        return;
    }
    SolidBrush base(BG);
    graphics.FillRectangle(&base, bounds.left, bounds.top, width, height);
    if (!HasBackgroundImage() || g_backgroundOpacity <= 0) return;
    Image* image = g_backgroundProxy ? static_cast<Image*>(g_backgroundProxy.get()) : g_backgroundSource.get();
    REAL iw = (REAL)image->GetWidth(), ih = (REAL)image->GetHeight();
    REAL targetAspect = (REAL)width / height, sourceAspect = iw / ih;
    RectF source(0, 0, iw, ih);
    if (sourceAspect > targetAspect) { source.Width = ih * targetAspect; source.X = (iw - source.Width) / 2; }
    else { source.Height = iw / targetAspect; source.Y = (ih - source.Height) / 2; }
    ColorMatrix matrix = {};
    matrix.m[0][0] = matrix.m[1][1] = matrix.m[2][2] = 1.0f;
    matrix.m[3][3] = g_backgroundOpacity / 100.0f;
    matrix.m[4][4] = 1.0f;
    ImageAttributes attributes;
    attributes.SetColorMatrix(&matrix);
    graphics.SetInterpolationMode(g_backgroundBlur > 0 ? InterpolationModeHighQualityBicubic : InterpolationModeHighQualityBicubic);
    graphics.DrawImage(image, RectF((REAL)bounds.left, (REAL)bounds.top, (REAL)width, (REAL)height),
        source, UnitPixel, &attributes);
}

Color ChromeColor(const Color& color, BYTE alpha) {
    if (!HasBackgroundImage() && g_theme != ThemeId::Tech) return color;
    return Color(alpha, color.GetR(), color.GetG(), color.GetB());
}

ShellLayout GetShellLayout(HWND hwnd, bool fullscreen) {
    RECT client = {};
    GetClientRect(hwnd, &client);
    ShellLayout layout;
    if (fullscreen) {
        layout.content = client;
        return layout;
    }
    layout.sidebar = {0, 0, SIDEBAR_WIDTH, client.bottom};
    layout.header = {SIDEBAR_WIDTH, 0, client.right, HEADER_HEIGHT};
    layout.content = {SIDEBAR_WIDTH + 20, HEADER_HEIGHT + 16, client.right - 20, client.bottom - 18};
    for (int i = 0; i < 4; ++i) {
        int top = 20 + i * 62;
        layout.nav[i] = {10, top, SIDEBAR_WIDTH - 10, top + 50};
    }
    layout.settings = {10, std::max(342L, client.bottom - 66), SIDEBAR_WIDTH - 10,
        std::max(392L, client.bottom - 16)};
    return layout;
}

void RoundedRect(GraphicsPath& path, float x, float y, float w, float h, float radius) {
    float d = radius * 2.0f;
    path.AddArc(x, y, d, d, 180.0f, 90.0f);
    path.AddArc(x + w - d, y, d, d, 270.0f, 90.0f);
    path.AddArc(x + w - d, y + h - d, d, d, 0.0f, 90.0f);
    path.AddArc(x, y + h - d, d, d, 90.0f, 90.0f);
    path.CloseFigure();
}

void SectionLabel(Graphics& graphics, const wchar_t* title, const wchar_t* detail, int x, int y) {
    Font titleFont(FONT, 10, FontStyleBold);
    SolidBrush titleBrush(TEXT);
    graphics.DrawString(title, -1, &titleFont, PointF((float)x, (float)y), &titleBrush);
    if (detail && detail[0]) {
        RectF titleBounds;
        graphics.MeasureString(title, -1, &titleFont, PointF((float)x, (float)y), &titleBounds);
        Font detailFont(FONT, 8, FontStyleRegular);
        SolidBrush detailBrush(TEXT_MUTED);
        graphics.DrawString(detail, -1, &detailFont,
            PointF((float)(x + (int)std::ceil(titleBounds.Width) + 12), (float)(y + 2)), &detailBrush);
    }
}

static RectF IconBox(const RECT& rect) {
    float size = (float)std::min(rect.right - rect.left, rect.bottom - rect.top);
    size = std::min(size, 24.0f);
    return RectF((rect.left + rect.right - size) / 2.0f,
        (rect.top + rect.bottom - size) / 2.0f, size, size);
}

void DrawIcon(Graphics& graphics, IconId icon, const RECT& rect, const Color& color, float strokeWidth) {
    RectF b = IconBox(rect);
    float x = b.X, y = b.Y, w = b.Width, h = b.Height;
    Pen pen(color, strokeWidth);
    pen.SetStartCap(LineCapRound);
    pen.SetEndCap(LineCapRound);
    pen.SetLineJoin(LineJoinRound);
    switch (icon) {
        case IconId::Editor:
            graphics.DrawRectangle(&pen, RectF(x + 3, y + 3, w - 6, h - 6));
            graphics.DrawLine(&pen, x + 7, y + 9, x + w - 7, y + 9);
            graphics.DrawLine(&pen, x + 7, y + 14, x + w - 10, y + 14);
            graphics.DrawLine(&pen, x + 7, y + 19, x + w - 13, y + 19);
            break;
        case IconId::Calibration:
        case IconId::Target:
            graphics.DrawEllipse(&pen, RectF(x + 4, y + 4, w - 8, h - 8));
            graphics.DrawEllipse(&pen, RectF(x + 9, y + 9, w - 18, h - 18));
            graphics.DrawLine(&pen, x + w / 2, y + 1, x + w / 2, y + 7);
            graphics.DrawLine(&pen, x + w / 2, y + h - 7, x + w / 2, y + h - 1);
            graphics.DrawLine(&pen, x + 1, y + h / 2, x + 7, y + h / 2);
            graphics.DrawLine(&pen, x + w - 7, y + h / 2, x + w - 1, y + h / 2);
            break;
        case IconId::Library:
            graphics.DrawRectangle(&pen, RectF(x + 3, y + 5, w - 6, h - 8));
            graphics.DrawLine(&pen, x + 8, y + 5, x + 8, y + h - 3);
            graphics.DrawLine(&pen, x + 13, y + 9, x + w - 6, y + 9);
            graphics.DrawLine(&pen, x + 13, y + 14, x + w - 8, y + 14);
            break;
        case IconId::Presets:
            graphics.DrawRectangle(&pen, RectF(x + 4, y + 3, w - 8, h - 6));
            graphics.DrawLine(&pen, x + 8, y + 8, x + w - 8, y + 8);
            graphics.DrawLine(&pen, x + 8, y + 13, x + w - 11, y + 13);
            graphics.DrawLine(&pen, x + 8, y + 18, x + w - 9, y + 18);
            break;
        case IconId::Settings:
            {
                GraphicsPath gear;
                float cx = x + w / 2, cy = y + h / 2;
                PointF points[32];
                for (int i = 0; i < 32; ++i) {
                    double angle = -3.14159265358979323846 / 2.0 + i * 3.14159265358979323846 / 16.0;
                    float radius = (i % 4 == 0 || i % 4 == 1) ? 11.0f : 8.5f;
                    points[i] = PointF(cx + (float)std::cos(angle) * radius,
                        cy + (float)std::sin(angle) * radius);
                }
                gear.AddLines(points, 32);
                gear.CloseFigure();
                graphics.DrawPath(&pen, &gear);
                graphics.DrawEllipse(&pen, RectF(cx - 3.5f, cy - 3.5f, 7.0f, 7.0f));
            }
            break;
        case IconId::Eye:
            graphics.DrawArc(&pen, x + 2, y + 6, w - 4, h - 9, 200, 140);
            graphics.DrawArc(&pen, x + 2, y + 4, w - 4, h - 9, 20, 140);
            graphics.DrawEllipse(&pen, RectF(x + 9, y + 9, w - 18, h - 18));
            break;
        case IconId::Add:
            graphics.DrawLine(&pen, x + w / 2, y + 5, x + w / 2, y + h - 5);
            graphics.DrawLine(&pen, x + 5, y + h / 2, x + w - 5, y + h / 2);
            break;
        case IconId::Import:
            graphics.DrawLine(&pen, x + w / 2, y + 3, x + w / 2, y + 15);
            graphics.DrawLine(&pen, x + w / 2, y + 15, x + 7, y + 10);
            graphics.DrawLine(&pen, x + w / 2, y + 15, x + w - 7, y + 10);
            graphics.DrawLine(&pen, x + 4, y + 17, x + 4, y + h - 3);
            graphics.DrawLine(&pen, x + 4, y + h - 3, x + w - 4, y + h - 3);
            graphics.DrawLine(&pen, x + w - 4, y + h - 3, x + w - 4, y + 17);
            break;
        case IconId::Remove:
            graphics.DrawLine(&pen, x + 5, y + h / 2, x + w - 5, y + h / 2);
            break;
        case IconId::Delete:
            graphics.DrawLine(&pen, x + 7, y + 8, x + w - 7, y + 8);
            graphics.DrawRectangle(&pen, RectF(x + 8, y + 10, w - 16, h - 13));
            graphics.DrawLine(&pen, x + 10, y + 5, x + w - 10, y + 5);
            break;
        case IconId::Reset:
            graphics.DrawArc(&pen, x + 4, y + 4, w - 8, h - 8, 40, 285);
            graphics.DrawLine(&pen, x + 4, y + 7, x + 4, y + 2);
            graphics.DrawLine(&pen, x + 4, y + 7, x + 9, y + 7);
            break;
        case IconId::Fullscreen:
            graphics.DrawLine(&pen, x + 3, y + 9, x + 3, y + 3);
            graphics.DrawLine(&pen, x + 3, y + 3, x + 9, y + 3);
            graphics.DrawLine(&pen, x + w - 9, y + 3, x + w - 3, y + 3);
            graphics.DrawLine(&pen, x + w - 3, y + 3, x + w - 3, y + 9);
            graphics.DrawLine(&pen, x + 3, y + h - 9, x + 3, y + h - 3);
            graphics.DrawLine(&pen, x + 3, y + h - 3, x + 9, y + h - 3);
            graphics.DrawLine(&pen, x + w - 9, y + h - 3, x + w - 3, y + h - 3);
            graphics.DrawLine(&pen, x + w - 3, y + h - 9, x + w - 3, y + h - 3);
            break;
        case IconId::Save:
            graphics.DrawRectangle(&pen, RectF(x + 4, y + 3, w - 8, h - 6));
            graphics.DrawRectangle(&pen, RectF(x + 8, y + 4, w - 16, 6));
            graphics.DrawRectangle(&pen, RectF(x + 8, y + 14, w - 16, h - 18));
            break;
        case IconId::Apply:
        case IconId::Check:
            graphics.DrawLine(&pen, x + 4, y + 13, x + 10, y + 19);
            graphics.DrawLine(&pen, x + 10, y + 19, x + 21, y + 6);
            break;
        case IconId::Rename:
            graphics.DrawLine(&pen, x + 5, y + 19, x + 18, y + 6);
            graphics.DrawLine(&pen, x + 15, y + 5, x + 19, y + 9);
            graphics.DrawLine(&pen, x + 4, y + 20, x + 9, y + 19);
            break;
        case IconId::Close:
            graphics.DrawLine(&pen, x + 6, y + 6, x + w - 6, y + h - 6);
            graphics.DrawLine(&pen, x + w - 6, y + 6, x + 6, y + h - 6);
            break;
        case IconId::Palette:
            graphics.DrawArc(&pen, x + 2, y + 2, w - 4, h - 4, 25, 290);
            graphics.DrawLine(&pen, x + 7, y + h - 5, x + 12, y + h - 5);
            graphics.DrawEllipse(&pen, RectF(x + 7, y + 8, 1.8f, 1.8f));
            graphics.DrawEllipse(&pen, RectF(x + 12, y + 5.5f, 1.8f, 1.8f));
            graphics.DrawEllipse(&pen, RectF(x + 17, y + 9, 1.8f, 1.8f));
            break;
    }
}

const wchar_t* PanelTitle(PanelId panel) {
    switch (panel) {
        case PanelId::Editor: return L"准心编辑";
        case PanelId::Calibration: return L"校准工作台";
        case PanelId::Library: return L"资源库";
        case PanelId::Presets: return L"预设管理";
        case PanelId::Settings: return L"设置";
    }
    return L"Crosshair Studio";
}

void DrawSidebar(Graphics& graphics, const ShellLayout& layout, PanelId activePanel) {
    SolidBrush sidebar(ChromeColor(SIDEBAR));
    graphics.FillRectangle(&sidebar, (INT)layout.sidebar.left, (INT)layout.sidebar.top,
        (INT)(layout.sidebar.right - layout.sidebar.left), (INT)(layout.sidebar.bottom - layout.sidebar.top));
    Pen divider(BORDER, 1.0f);
    graphics.DrawLine(&divider, (INT)layout.sidebar.right - 1, 0,
        (INT)layout.sidebar.right - 1, (INT)layout.sidebar.bottom);

    const IconId icons[4] = {IconId::Editor, IconId::Calibration, IconId::Library, IconId::Presets};
    for (int i = 0; i < 4; ++i) {
        bool selected = static_cast<int>(activePanel) == i;
        if (selected) {
            GraphicsPath path;
            RoundedRect(path, (float)layout.nav[i].left, (float)layout.nav[i].top,
                (float)(layout.nav[i].right - layout.nav[i].left),
                (float)(layout.nav[i].bottom - layout.nav[i].top), 6.0f);
            SolidBrush selectedBrush(ACCENT_SOFT);
            graphics.FillPath(&selectedBrush, &path);
            SolidBrush marker(ACCENT);
            graphics.FillRectangle(&marker, layout.nav[i].left, layout.nav[i].top + 12, 3, 26);
        }
        DrawIcon(graphics, icons[i], layout.nav[i], selected ? ACCENT : TEXT_MUTED, 1.8f);
    }
    bool settingsSelected = activePanel == PanelId::Settings;
    if (settingsSelected) {
        GraphicsPath path;
        RoundedRect(path, (float)layout.settings.left, (float)layout.settings.top,
            (float)(layout.settings.right - layout.settings.left),
            (float)(layout.settings.bottom - layout.settings.top), 6.0f);
        SolidBrush selectedBrush(ACCENT_SOFT);
        graphics.FillPath(&selectedBrush, &path);
    }
    DrawIcon(graphics, IconId::Settings, layout.settings,
        settingsSelected ? ACCENT : TEXT_MUTED, 1.8f);
}

struct ThemeInitializer {
    ThemeInitializer() { ApplyTheme(ThemeId::Light); }
} g_themeInitializer;

}  // namespace UI
