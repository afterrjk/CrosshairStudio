// crosshair.cpp - 屏幕准心软件
// 使用 Windows API + GDI+ 开发

#define UNICODE
#define _UNICODE
#define NOMINMAX

#include <windows.h>
#include <windowsx.h>
#include <shellapi.h>
#include <shlwapi.h>
#include <shlobj.h>
#include <gdiplus.h>
#include <commctrl.h>
#include <dwmapi.h>
#include <commdlg.h>
#include <shlobj.h>
#include <string>
#include <vector>
#include <filesystem>
#include <algorithm>
#include <cmath>
#include <map>
#include <cwctype>
#include <atomic>
#include <thread>
#include <mutex>
#include <memory>

#include "ui_shell.h"
#include "tray_menu.h"
#include "image_analysis.h"
#include "preset_store.h"
#include "color_palette.h"

#pragma comment(lib, "gdiplus.lib")
#pragma comment(lib, "comctl32.lib")
#pragma comment(lib, "dwmapi.lib")
#pragma comment(lib, "shlwapi.lib")
#pragma comment(lib, "shell32.lib")

// 图标资源ID（与crosshair.rc中的定义一致）
#define IDI_MAINICON 1

using namespace Gdiplus;
namespace fs = std::filesystem;

// 全局变量
HINSTANCE g_hInst = nullptr;
HANDLE g_instanceMutex = nullptr;
HICON g_hAppIcon = nullptr;
HICON g_hAppIconSmall = nullptr;
HWND g_hwndCrosshair = nullptr;
HWND g_hwndCenterDot = nullptr;
NOTIFYICONDATA g_nid = {0};
Image* g_pCurrentImage = nullptr;
bool g_bVisible = true;  // 默认显示准心
bool g_centerDotVisible = false;
bool g_singleLayerSurfaceValid = false;
int g_surfaceOffsetX = 0;
int g_surfaceOffsetY = 0;
bool g_inSizeMove = false;
UI::PanelId g_activePanel = UI::PanelId::Editor;
int g_libraryScroll = 0;
int g_settingsDragging = -1;
float g_settingsScroll = 0.0f;
float g_settingsScrollTarget = 0.0f;
float g_settingsScrollStart = 0.0f;
ULONGLONG g_settingsScrollAnimationStarted = 0;
std::unique_ptr<Bitmap> g_settingsChromeCache;
std::unique_ptr<Bitmap> g_settingsContentCache;
int g_settingsCacheWidth = 0;
int g_settingsCacheHeight = 0;
bool g_settingsCacheDirty = true;
bool g_closeMainPanelExits = false;
RECT g_mainWindowedRect = {};
DWORD g_mainWindowedStyle = 0;
HBRUSH g_uiEditBrush = nullptr;

// 配置文件路径
std::wstring g_configPath;
// Resource目录路径
std::wstring g_resourceDir;
// 预设目录路径
std::wstring g_presetsDir;
// 当前选中的预设名（用于重命名/删除）
std::wstring g_currentPresetName;

struct HotkeyBinding {
    UINT modifiers = 0;
    UINT virtualKey = 0;
};

enum HotkeyAction {
    HOTKEY_TOGGLE = 0,
    HOTKEY_PREVIOUS_PRESET = 1,
    HOTKEY_NEXT_PRESET = 2,
    HOTKEY_ACTION_COUNT = 3,
};

const HotkeyBinding g_defaultHotkeys[HOTKEY_ACTION_COUNT] = {
    {MOD_CONTROL | MOD_SHIFT, 'C'},
    {MOD_CONTROL | MOD_SHIFT, VK_F11},
    {MOD_CONTROL | MOD_SHIFT, VK_F12},
};
HotkeyBinding g_hotkeys[HOTKEY_ACTION_COUNT] = {
    {MOD_CONTROL | MOD_SHIFT, 'C'},
    {MOD_CONTROL | MOD_SHIFT, VK_F11},
    {MOD_CONTROL | MOD_SHIFT, VK_F12},
};
bool g_hotkeyRegistered[HOTKEY_ACTION_COUNT] = {};
int g_hotkeyCapture = -1;

// 准心图片映射
struct CrosshairInfo {
    std::wstring name;
    std::wstring path;
    std::wstring group;
    bool custom = false;
    bool tintable = true;
};

std::vector<CrosshairInfo> g_crosshairs;
int g_currentIndex = 0;
std::map<std::wstring, Image*> g_libraryImageCache;
std::map<std::wstring, Bitmap*> g_previewImageCache;
std::map<std::wstring, Bitmap*> g_interactiveImageCache;
std::map<std::wstring, Bitmap*> g_compressionProjectionCache;

struct ImageContentBounds {
    int left = 0;
    int top = 0;
    int right = 1;
    int bottom = 1;
};

std::map<std::wstring, ImageContentBounds> g_imageContentBoundsCache;

ImageContentBounds GetImageContentBounds(const std::wstring& path, Image* source) {
    int width = source ? std::max(1, (int)source->GetWidth()) : 1;
    int height = source ? std::max(1, (int)source->GetHeight()) : 1;
    ImageContentBounds full = {0, 0, width, height};
    if (!source || source->GetLastStatus() != Ok) return full;
    auto found = g_imageContentBoundsCache.find(path);
    if (found != g_imageContentBoundsCache.end()) return found->second;

    std::wstring extension = fs::path(path).extension().wstring();
    std::transform(extension.begin(), extension.end(), extension.begin(), towlower);
    if (extension == L".gif") {
        g_imageContentBoundsCache[path] = full;
        return full;
    }

    Bitmap canvas(width, height, PixelFormat32bppARGB);
    {
        Graphics graphics(&canvas);
        graphics.SetCompositingMode(CompositingModeSourceCopy);
        graphics.Clear(Color(0, 0, 0, 0));
        graphics.DrawImage(source, 0, 0, width, height);
    }
    Rect rect(0, 0, width, height);
    BitmapData data = {};
    if (canvas.LockBits(&rect, ImageLockModeRead, PixelFormat32bppARGB, &data) != Ok) {
        g_imageContentBoundsCache[path] = full;
        return full;
    }

    int left = width, top = height, right = -1, bottom = -1;
    for (int y = 0; y < height; ++y) {
        BYTE* row = static_cast<BYTE*>(data.Scan0) + y * data.Stride;
        for (int x = 0; x < width; ++x) {
            if (row[x * 4 + 3] <= 2) continue;
            left = std::min(left, x);
            top = std::min(top, y);
            right = std::max(right, x);
            bottom = std::max(bottom, y);
        }
    }
    canvas.UnlockBits(&data);
    ImageContentBounds bounds = full;
    if (right >= left && bottom >= top) {
        bounds.left = std::max(0, left - 2);
        bounds.top = std::max(0, top - 2);
        bounds.right = std::min(width, right + 3);
        bounds.bottom = std::min(height, bottom + 3);
    }
    g_imageContentBoundsCache[path] = bounds;
    return bounds;
}

Image* GetInteractiveImage(const std::wstring& path, Image* source) {
    if (!source || source->GetLastStatus() != Ok) return source;
    auto found = g_interactiveImageCache.find(path);
    if (found != g_interactiveImageCache.end()) return found->second;
    ImageContentBounds content = GetImageContentBounds(path, source);
    int contentWidth = std::max(1, content.right - content.left);
    int contentHeight = std::max(1, content.bottom - content.top);
    float scale = std::min(1.0f, 512.0f / (float)std::max(contentWidth, contentHeight));
    int outputWidth = std::max(1, (int)std::round(contentWidth * scale));
    int outputHeight = std::max(1, (int)std::round(contentHeight * scale));
    Bitmap* proxy = new Bitmap(outputWidth, outputHeight, PixelFormat32bppPARGB);
    Graphics graphics(proxy);
    graphics.SetCompositingMode(CompositingModeSourceCopy);
    graphics.SetInterpolationMode(InterpolationModeHighQualityBilinear);
    graphics.SetPixelOffsetMode(PixelOffsetModeHighQuality);
    graphics.Clear(Color(0, 0, 0, 0));
    RectF destination(0, 0, (REAL)outputWidth, (REAL)outputHeight);
    RectF sourceRect((REAL)content.left, (REAL)content.top,
        (REAL)contentWidth, (REAL)contentHeight);
    graphics.DrawImage(source, destination, sourceRect, UnitPixel);
    g_interactiveImageCache[path] = proxy;
    return proxy;
}

Image* GetPreviewImage(const std::wstring& path, Image* source) {
    if (!source || source->GetLastStatus() != Ok) return nullptr;
    int width = (int)source->GetWidth();
    int height = (int)source->GetHeight();
    if (width < 1 || height < 1 || std::max(width, height) <= 256) return source;
    auto found = g_previewImageCache.find(path);
    if (found != g_previewImageCache.end()) return found->second;

    float scale = 256.0f / (float)std::max(width, height);
    int thumbW = std::max(1, (int)std::round(width * scale));
    int thumbH = std::max(1, (int)std::round(height * scale));
    Bitmap* thumbnail = new Bitmap(thumbW, thumbH, PixelFormat32bppPARGB);
    Graphics graphics(thumbnail);
    graphics.SetCompositingMode(CompositingModeSourceCopy);
    graphics.SetSmoothingMode(SmoothingModeHighQuality);
    graphics.SetInterpolationMode(InterpolationModeHighQualityBicubic);
    graphics.SetPixelOffsetMode(PixelOffsetModeHighQuality);
    graphics.Clear(Color(0, 0, 0, 0));
    graphics.DrawImage(source, 0, 0, thumbW, thumbH);
    g_previewImageCache[path] = thumbnail;
    return thumbnail;
}

void ReleasePreviewImage(const std::wstring& path) {
    auto found = g_previewImageCache.find(path);
    if (found != g_previewImageCache.end()) {
        delete found->second;
        g_previewImageCache.erase(found);
    }
    auto interactive = g_interactiveImageCache.find(path);
    if (interactive != g_interactiveImageCache.end()) {
        delete interactive->second;
        g_interactiveImageCache.erase(interactive);
    }
    std::wstring prefix = path + L"|";
    for (auto it = g_compressionProjectionCache.begin(); it != g_compressionProjectionCache.end();) {
        if (it->first.rfind(prefix, 0) == 0) {
            delete it->second;
            it = g_compressionProjectionCache.erase(it);
        } else {
            ++it;
        }
    }
    g_imageContentBoundsCache.erase(path);
}

Bitmap* GetCompressionProjectionImage(const std::wstring& path, Image* source,
    bool horizontalLine, bool verticalLine) {
    if (!source || (!horizontalLine && !verticalLine)) return nullptr;
    std::wstring key = path + (horizontalLine ? L"|H" : L"|") + (verticalLine ? L"V" : L"");
    auto found = g_compressionProjectionCache.find(key);
    if (found != g_compressionProjectionCache.end()) return found->second;

    int width = std::max(1, (int)source->GetWidth());
    int height = std::max(1, (int)source->GetHeight());
    Bitmap canvas(width, height, PixelFormat32bppARGB);
    {
        Graphics graphics(&canvas);
        graphics.SetCompositingMode(CompositingModeSourceCopy);
        graphics.Clear(Color(0, 0, 0, 0));
        graphics.DrawImage(source, 0, 0, width, height);
    }

    Rect sourceRect(0, 0, width, height);
    BitmapData sourceData = {};
    if (canvas.LockBits(&sourceRect, ImageLockModeRead, PixelFormat32bppARGB, &sourceData) != Ok) return nullptr;
    int outputWidth = horizontalLine ? 1 : width;
    int outputHeight = verticalLine ? 1 : height;
    Bitmap* projection = new Bitmap(outputWidth, outputHeight, PixelFormat32bppARGB);
    Rect outputRect(0, 0, outputWidth, outputHeight);
    BitmapData outputData = {};
    if (projection->LockBits(&outputRect, ImageLockModeWrite, PixelFormat32bppARGB, &outputData) != Ok) {
        canvas.UnlockBits(&sourceData);
        delete projection;
        return nullptr;
    }

    auto writeProjectionPixel = [&](int outputX, int outputY, int startX, int endX, int startY, int endY) {
        unsigned long long red = 0, green = 0, blue = 0, alphaWeight = 0;
        BYTE maxAlpha = 0;
        for (int y = startY; y < endY; ++y) {
            BYTE* row = static_cast<BYTE*>(sourceData.Scan0) + y * sourceData.Stride;
            for (int x = startX; x < endX; ++x) {
                BYTE* pixel = row + x * 4;
                BYTE alpha = pixel[3];
                if (!alpha) continue;
                blue += (unsigned long long)pixel[0] * alpha;
                green += (unsigned long long)pixel[1] * alpha;
                red += (unsigned long long)pixel[2] * alpha;
                alphaWeight += alpha;
                maxAlpha = std::max(maxAlpha, alpha);
            }
        }
        BYTE* outputRow = static_cast<BYTE*>(outputData.Scan0) + outputY * outputData.Stride;
        BYTE* outputPixel = outputRow + outputX * 4;
        if (alphaWeight) {
            outputPixel[0] = (BYTE)(blue / alphaWeight);
            outputPixel[1] = (BYTE)(green / alphaWeight);
            outputPixel[2] = (BYTE)(red / alphaWeight);
            outputPixel[3] = maxAlpha;
        } else {
            outputPixel[0] = outputPixel[1] = outputPixel[2] = outputPixel[3] = 0;
        }
    };

    if (horizontalLine && verticalLine) {
        writeProjectionPixel(0, 0, 0, width, 0, height);
    } else if (horizontalLine) {
        for (int y = 0; y < height; ++y) writeProjectionPixel(0, y, 0, width, y, y + 1);
    } else {
        for (int x = 0; x < width; ++x) writeProjectionPixel(x, 0, x, x + 1, 0, height);
    }

    projection->UnlockBits(&outputData);
    canvas.UnlockBits(&sourceData);
    g_compressionProjectionCache[key] = projection;
    return projection;
}

void PrimeImageRenderCaches(const std::wstring& path, Image* source) {
    if (!source) return;
    GetImageContentBounds(path, source);
    GetInteractiveImage(path, source);
    Image* preview = GetPreviewImage(path, source);
    GetCompressionProjectionImage(path, preview, true, false);
    GetCompressionProjectionImage(path, preview, false, true);
    GetCompressionProjectionImage(path, preview, true, true);
}

Image* GetLibraryImage(const std::wstring& path) {
    auto found = g_libraryImageCache.find(path);
    if (found != g_libraryImageCache.end()) return found->second;
    Image* image = Image::FromFile(path.c_str());
    if (!image || image->GetLastStatus() != Ok) {
        if (image) delete image;
        return nullptr;
    }
    g_libraryImageCache[path] = image;
    return image;
}

void ReleaseLibraryImage(const std::wstring& path) {
    auto found = g_libraryImageCache.find(path);
    if (found == g_libraryImageCache.end()) return;
    delete found->second;
    g_libraryImageCache.erase(found);
}

// ===== 多图层准心模型 =====
enum BlendMode { BLEND_NATURAL = 0, BLEND_LAYER = 1 };

// 单个准心图层（所有参数独立可调）
struct CrosshairLayer {
    std::wstring name;
    std::wstring path;
    std::wstring group;
    Image* img = nullptr;       // 解码缓存（nullptr=需加载）
    bool custom = false;        // 是否自定义图（不应用颜色）
    bool tintable = true;       // 是否可保留透明形态并替换主体颜色
    int colorIndex = 0;         // 该层应用的颜色索引
    Color tintColor = Color(255, 255, 0, 0); // 实际 RGB；支持每层独立的任意颜色
    float scale = 1.0f;         // 0.5~2.0
    int offsetX = 0;            // -500~500
    int offsetY = 0;            // -500~500
    float rotation = 0.0f;      // 0~360
    float horizontalCompression = 0.0f; // 0~200，围绕屏幕垂直中心线压缩/镜像
    float verticalCompression = 0.0f;   // 0~200，围绕屏幕水平中心线压缩/镜像
    int opacity = 100;          // 0~100 透明度（新增）
    int layer = 0;              // 层级号（层级覆盖模式用）
    bool visible = true;        // 该层是否参与渲染
};

std::vector<CrosshairLayer> g_layers;   // 当前叠加层（有序）
int g_selectedLayer = 0;                 // 设置窗口选中的图层索引
int g_blendMode = BLEND_NATURAL;         // 重叠模式（自然融合/层级覆盖）

// 透明度（百分比）与层级（作为"选中图层"的 UI 桥接）
int g_crosshairOpacity = 100;
const int OPACITY_MIN = 0;
const int OPACITY_MAX = 100;
int g_crosshairLayer = 0;
const int LAYER_MIN = 0;
const int LAYER_MAX = 99;

// 准心缩放
float g_crosshairScale = 1.0f;  // 默认缩放比例 1.0
const float SCALE_MIN = 0.5f;   // 最小50%
const float SCALE_MAX = 2.0f;   // 最大200%
const float SCALE_STEP = 0.1f;  // 每次调整10%
bool g_isDraggingScaleSlider = false;  // 是否正在拖拽滑块

// 准心位置偏移（像素）。正数 X=向右，正数 Y=向下
int g_offsetX = 0;
int g_offsetY = 0;
const int OFFSET_MIN = -500;     // 最小偏移 -500px
const int OFFSET_MAX = 500;      // 最大偏移 +500px
bool g_isDraggingOffsetXSlider = false;  // 是否正在拖拽水平偏移滑块
bool g_isDraggingOffsetYSlider = false;  // 是否正在拖拽垂直偏移滑块
bool g_isDraggingHorizontalCompressionSlider = false;
bool g_isDraggingVerticalCompressionSlider = false;
bool g_isDraggingOpacitySlider = false;
bool g_isDraggingLayerSlider = false;

const int MARGIN = 24;        // 全局边距（资源库网格、按钮区等共用）
const int WINDOW_W = 1040;
const int WINDOW_H = 720;
const int LEFT_X = MARGIN;
const int LEFT_W = 320;
const int RIGHT_X = 370;
const int RIGHT_W = WINDOW_W - RIGHT_X - MARGIN;
const int LIBRARY_X = RIGHT_X;

// ===== 参数调节行布局（统一行，避免文字/滑块/数值互相重叠）=====
// 每行结构：[标签]  [==== 滑块 ====]  [−] [数值] [+] [重置]
const int CTRL_TRACK_X = RIGHT_X + 120;  // 滑块起点 X
const int CTRL_TRACK_W = 280;            // 滑块宽度
const int CTRL_BTN     = 24;             // ± 按钮边长
const int CTRL_BTN_MINUS_X = CTRL_TRACK_X + CTRL_TRACK_W + 14;
const int CTRL_EDIT_W  = 52;             // 数值框宽
const int CTRL_EDIT_X  = CTRL_BTN_MINUS_X + CTRL_BTN + 8;
const int CTRL_BTN_PLUS_X  = CTRL_EDIT_X + CTRL_EDIT_W + 8;
const int CTRL_RESET_X = CTRL_BTN_PLUS_X + CTRL_BTN + 12;

// 各参数行的垂直中心（标签、滑块、按钮对齐到同一 Y）
const int ROW_SCALE_Y = 164;   // 大小
const int ROW_OFFX_Y  = 202;   // 水平偏移
const int ROW_OFFY_Y  = 240;   // 垂直偏移
const int ROW_ROT_Y   = 278;   // 旋转
const int ROW_OPACITY_Y = 316; // 透明度
const int ROW_LAYER_Y  = 354;  // 层级

// 参数卡片覆盖到最末行 + 间距
const int PARAM_CARD_BOTTOM = ROW_LAYER_Y + 24;

// 重叠模式按钮区
const int BLEND_BTN_Y = 498;
const int BLEND_BTN_H = 30;
const int BLEND_BTN_W = 154;
const int BLEND_BTN_X0 = LEFT_X;                // 自然融合
const int BLEND_BTN_X1 = MARGIN + BLEND_BTN_W + 12; // 层级覆盖

// 图层列表条（横向卡片）。标题绘制在卡片上方 22px，预留完整标题行，
// 避免与重叠模式按钮相交。
const int LAYER_BAR_Y = 382;
const int LAYER_CARD_W = 60;
const int LAYER_CARD_H = 76;
const int LAYER_CARD_GAP = 6;
const int LAYER_ADD_W = 40;
void GetLayerCardRect(int i, RECT* rc);
void GetLayerAddRect(RECT* rc);

// 预设工具条。标题同样位于控件上方 22px，因此卡片下方至少留 34px。
const int PRESET_BAR_Y = 586;
const int PRESET_BTN_Y = 618;
const int PRESET_EDIT_X = LEFT_X;
const int PRESET_EDIT_W = LEFT_W;
const int PRESET_EDIT_H = 24;
const int PRESET_BTN_W = 74;
const int PRESET_BTN_H = 24;
const int PRESET_BTN_GAP = 8;
// 预设按钮 (0=保存,1=加载,2=重命名,3=删除)
void GetPresetBtnRect(int id, RECT* rc);

// 资源库 Tab 起点（原 320，已随参数区下移）
const int SEP_Y = 414;
const float STEP_SCALE_FINE = 0.001f;
const float STEP_ROT_FINE = 0.1f;
const float STEP_COMPRESSION_FINE = 0.1f;

// ± 按钮步进值
const float STEP_SCALE = 0.01f;  // 缩放每次 ±1%（最小幅度）
const int   STEP_OFFSET = 1;     // 偏移每次 ±1px（最小幅度）
const float STEP_ROT = 1.0f;     // 旋转每次 ±1°（最小幅度）
const int   STEP_OPACITY = 1;    // 透明度每次 ±1%
const int   STEP_LAYER = 1;      // 层级每次 ±1

// 微调按钮状态（0=大小-,1=大小+;2=水平-,3=水平+;4=垂直-,5=垂直+;6=旋转-,7=旋转+）
int g_hoverStep = -1;
int g_pressStep = -1;

// 重叠模式按钮状态（0=自然融合,1=层级覆盖）
int g_hoverBlend = -1;
int g_pressBlend = -1;
// 图层卡片状态
int g_hoverLayer = -1;
int g_pressLayerDelete = -1;
int g_hoverAddLayer = -1;
int g_pressAddLayer = -1;
// 预设按钮状态（0=保存,1=加载,2=重命名,3=删除）
int g_hoverPresetBtn = -1;
int g_pressPresetBtn = -1;

// 保持旧代码兼容的别名
const int OFF_TRACK_X = CTRL_TRACK_X;
const int OFF_TRACK_W = CTRL_TRACK_W;

// 旋转（角度）
float g_crosshairRotation = 0.0f;       // 默认不旋转
const float ROT_MIN = 0.0f;            // 最小 0 度
const float ROT_MAX = 360.0f;          // 最大 360 度
bool g_isDraggingRotationSlider = false;  // 是否正在拖拽旋转滑块
float g_horizontalCompression = 0.0f;
float g_verticalCompression = 0.0f;
const float COMPRESSION_MIN = 0.0f;
const float COMPRESSION_MAX = 200.0f;
// 旋转轨道坐标别名（与新布局统一）
const int ROT_TRACK_X = CTRL_TRACK_X;
const int ROT_TRACK_W = CTRL_TRACK_W;
const int ROT_TRACK_Y = ROW_ROT_Y - 2;

// 设置窗口中的数值输入框句柄
HWND g_hEditScale = nullptr;
HWND g_hEditOffsetX = nullptr;
HWND g_hEditOffsetY = nullptr;
HWND g_hEditRotation = nullptr;
HWND g_hEditHorizontalCompression = nullptr;
HWND g_hEditVerticalCompression = nullptr;
HWND g_hEditOpacity = nullptr;
HWND g_hEditLayer = nullptr;
HWND g_hEditPresetName = nullptr;
const int IDC_EDIT_SCALE = 2001;
const int IDC_EDIT_OFFSETX = 2002;
const int IDC_EDIT_OFFSETY = 2003;
const int IDC_EDIT_ROTATION = 2004;
const int IDC_EDIT_OPACITY = 2005;
const int IDC_EDIT_LAYER = 2006;
const int IDC_EDIT_PRESETNAME = 2007;
const int IDC_EDIT_HORIZONTAL_COMPRESSION = 2008;
const int IDC_EDIT_VERTICAL_COMPRESSION = 2009;

// 当前在资源库中"选中"的准心（供"+"按钮再添加一层）
int g_selectedLibraryIndex = 0;

const auto& g_colors = CrosshairPalette::Presets();
int g_currentColorIndex = 0;  // 默认选中红色
Color g_currentCrosshairColor(255, 255, 0, 0);
constexpr int COLOR_SWATCH_SIZE = 24;
constexpr int COLOR_SWATCH_GAP = 8;
constexpr int COLOR_PICKER_WIDTH = 42;

// 预览窗口相关
HWND g_hwndPreview = nullptr;
bool g_bPreviewWindowVisible = false;
HWND g_hwndPixelPreview = nullptr;
bool g_bPixelPreviewVisible = false;
bool g_calibrationActive = false;
bool g_calibrationFullscreen = false;
RECT g_calibrationWindowedRect = {};
DWORD g_calibrationWindowedStyle = 0;
int g_calibrationDraggingRow = -1;
int g_calibrationLayerScroll = 0;
RECT g_fullscreenParameterPanel = {};
RECT g_fullscreenLayerPanel = {};
RECT g_fullscreenAddPanel = {};
bool g_fullscreenParameterPanelVisible = true;
bool g_fullscreenLayerPanelVisible = true;
bool g_fullscreenAddPanelVisible = false;
bool g_fullscreenPanelLayoutInitialized = false;
int g_fullscreenDraggingPanel = 0;
POINT g_fullscreenPanelDragOffset = {};
int g_fullscreenAddScroll = 0;
int g_embeddedPreviewWidth = 320;
bool g_draggingPreviewSplitter = false;
HDC g_pixelPreviewBufferDC = nullptr;
HBITMAP g_pixelPreviewBufferBitmap = nullptr;
HBITMAP g_pixelPreviewBufferOriginal = nullptr;
int g_pixelPreviewBufferWidth = 0;
int g_pixelPreviewBufferHeight = 0;
HWND g_hwndLibrary = nullptr;
HWND g_hwndPresetManager = nullptr;
HWND g_hPresetManagerEdit = nullptr;
std::vector<std::wstring> g_presetManagerItems;
int g_presetManagerSelection = -1;
int g_presetManagerScroll = 0;
bool g_bUpdatingEdits = false;  // 防止 SetWindowText 触发 EN_CHANGE 造成递归更新
HDC g_uiBufferDC = nullptr;
HBITMAP g_uiBufferBitmap = nullptr;
HBITMAP g_uiBufferOriginal = nullptr;
int g_uiBufferWidth = 0;
int g_uiBufferHeight = 0;
HFONT g_uiEditFont = nullptr;

bool EnsureUIBackBuffer(HDC reference, int width, int height) {
    if (g_uiBufferDC && g_uiBufferBitmap && g_uiBufferWidth >= width && g_uiBufferHeight >= height) return true;
    if (!g_uiBufferDC) g_uiBufferDC = CreateCompatibleDC(reference);
    if (!g_uiBufferDC) return false;
    int newWidth = std::max(width, g_uiBufferWidth > 0 ? g_uiBufferWidth + g_uiBufferWidth / 4 : width);
    int newHeight = std::max(height, g_uiBufferHeight > 0 ? g_uiBufferHeight + g_uiBufferHeight / 4 : height);
    if (g_uiBufferBitmap) {
        SelectObject(g_uiBufferDC, g_uiBufferOriginal);
        DeleteObject(g_uiBufferBitmap);
        g_uiBufferBitmap = nullptr;
    }
    g_uiBufferBitmap = CreateCompatibleBitmap(reference, newWidth, newHeight);
    if (!g_uiBufferBitmap) return false;
    g_uiBufferOriginal = (HBITMAP)SelectObject(g_uiBufferDC, g_uiBufferBitmap);
    g_uiBufferWidth = newWidth;
    g_uiBufferHeight = newHeight;
    return true;
}

bool EnsurePixelPreviewBackBuffer(HDC reference, int width, int height) {
    if (g_pixelPreviewBufferDC && g_pixelPreviewBufferBitmap &&
        g_pixelPreviewBufferWidth >= width && g_pixelPreviewBufferHeight >= height) return true;
    if (!g_pixelPreviewBufferDC) g_pixelPreviewBufferDC = CreateCompatibleDC(reference);
    if (!g_pixelPreviewBufferDC) return false;
    int newWidth = std::max(width, g_pixelPreviewBufferWidth > 0
        ? g_pixelPreviewBufferWidth + g_pixelPreviewBufferWidth / 4 : width);
    int newHeight = std::max(height, g_pixelPreviewBufferHeight > 0
        ? g_pixelPreviewBufferHeight + g_pixelPreviewBufferHeight / 4 : height);
    if (g_pixelPreviewBufferBitmap) {
        SelectObject(g_pixelPreviewBufferDC, g_pixelPreviewBufferOriginal);
        DeleteObject(g_pixelPreviewBufferBitmap);
    }
    g_pixelPreviewBufferBitmap = CreateCompatibleBitmap(reference, newWidth, newHeight);
    if (!g_pixelPreviewBufferBitmap) return false;
    g_pixelPreviewBufferOriginal = (HBITMAP)SelectObject(g_pixelPreviewBufferDC, g_pixelPreviewBufferBitmap);
    g_pixelPreviewBufferWidth = newWidth;
    g_pixelPreviewBufferHeight = newHeight;
    return true;
}

// Switch动画相关（已移除动画，直接使用状态）
float g_switchAnimPos = 0.0f;  // 0.0 = 关闭位置, 1.0 = 开启位置（不再使用动画）
bool g_switchAnimating = false;  // 不再使用
const UINT TIMER_SWITCH_ANIM = 100;  // 不再使用

// 重置图标旋转动画
float g_resetIconRotation = 0.0f;  // 当前旋转角度
bool g_resetIconAnimating = false;  // 是否正在旋转动画
const UINT TIMER_RESET_ANIM = 101;
const UINT TIMER_KEEP_TOPMOST = 102;  // 保持置顶定时器
const UINT TIMER_GIF_ANIM = 103;  // GIF动画定时器
const UINT TIMER_INTERACTIVE_RENDER = 104;
const UINT TIMER_UI_FEEDBACK = 105;
const UINT TIMER_SETTINGS_SCROLL = 106;
const float RESET_ROTATION_SPEED = 30.0f;  // 每帧旋转角度

RECT g_interactionHoverRect = {};
RECT g_interactionPressedRect = {};
RECT g_interactionPulseRect = {};
POINT g_interactionPulsePoint = {};
bool g_hasInteractionHover = false;
bool g_hasInteractionPress = false;
bool g_interactionPulseActive = false;
ULONGLONG g_interactionPulseStarted = 0;

// GIF动画相关
int g_gifCurrentFrame = 0;  // 当前GIF帧索引
int g_gifFrameCount = 0;  // GIF总帧数
bool g_isGifAnimation = false;  // 是否是GIF动画
GUID g_gifFrameDimension = FrameDimensionTime;  // GIF帧维度
const float SWITCH_ANIM_SPEED = 0.2f;  // 动画速度（提高速度）
const float SWITCH_ANIM_DAMPING = 0.85f;  // 阻尼系数（平滑过渡）

// Tab切换相关
std::vector<std::wstring> g_tabGroups;  // 所有的组名
int g_currentTabIndex = 0;  // 当前选中的Tab索引
std::vector<std::wstring> g_defaultSubgroups = {L"丁字", L"十字", L"圆点", L"战术", L"指示圈"};
int g_currentSubcategoryIndex = 0;
float g_tabSliderPos = 0.0f;  // Tab滑块位置（动画用）
int g_tabSliderTargetIndex = 0;  // 滑块目标Tab索引

// 鼠标悬停状态
int g_hoveredCrosshairIndex = -1;  // 当前鼠标悬停的准心索引（-1表示未悬停）
int g_rightClickedCrosshairIndex = -1;  // 当前右键点击的准心索引（用于菜单操作）
HWND g_hwndMenu = nullptr;  // 自定义菜单窗口
bool g_menuItemHovered = false;  // 菜单项是否悬停

// 自定义标题栏
const int TITLEBAR_HEIGHT = 40;
bool g_bCloseButtonHover = false;

// 窗口类名和托盘ID
const wchar_t* CLASS_NAME = L"CrosshairWindowClass";
const wchar_t* CENTER_DOT_CLASS_NAME = L"CrosshairCenterDotWindowClass";
const wchar_t* PREVIEW_CLASS_NAME = L"CrosshairPreviewWindowClass";
const wchar_t* PIXEL_PREVIEW_CLASS_NAME = L"CrosshairPixelPreviewWindowClass";
const wchar_t* MENU_CLASS_NAME = L"CrosshairMenuWindowClass";
const wchar_t* LIBRARY_CLASS_NAME = L"CrosshairLibraryWindowClass";
const wchar_t* PRESET_MANAGER_CLASS_NAME = L"CrosshairPresetManagerClass";
const UINT WM_TRAYICON = WM_USER + 1;
const UINT WM_PREVIEW_SELECT = WM_USER + 2;
const UINT WM_INTERACTIVE_RENDER_COMPLETE = WM_APP + 10;
const UINT WM_SHOW_EXISTING_INSTANCE = WM_APP + 11;
const UINT TRAY_ID = 1;
const UINT IDM_TOGGLE = 1001;
const UINT IDM_EXIT = 1002;
const UINT IDM_SHOW_SETTINGS = 1003;
const UINT IDM_OPEN_SETTINGS = 1004;
const UINT IDM_CROSSHAIR_BASE = 2000;
const UINT IDM_COLOR_BASE = 3000;
const UINT IDM_DELETE_CROSSHAIR = 4001;
const UINT IDM_PRESET_BASE = 5000;

// 热键ID
const int HOTKEY_ID_BASE = 1;

// 函数声明
LRESULT CALLBACK WndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam);
LRESULT CALLBACK CenterDotWndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam);
LRESULT CALLBACK PreviewWndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam);
LRESULT CALLBACK MenuWndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam);
LRESULT CALLBACK ModernMainWndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam);
LRESULT CALLBACK PixelPreviewWndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam);
LRESULT CALLBACK LibraryWndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam);
LRESULT CALLBACK PresetManagerWndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam);
void ShowDeleteMenu(HWND hwnd, int x, int y);
void LoadCrosshairImages();
void CreateTrayIcon(HWND hwnd);
void ShowContextMenu(HWND hwnd);
void WakeMainWindow();
void CyclePreset(int direction);
bool RegisterConfiguredHotkeys();
void UnregisterConfiguredHotkeys();
std::wstring HotkeyBindingText(const HotkeyBinding& binding);
void SetCrosshair(int index);
void ToggleVisibility();
void CenterWindow(HWND hwnd);
void SaveConfig();
void LoadConfig();
std::wstring GetGroupName(const std::wstring& name);
std::wstring GetResourceDir();  // 获取resource目录的绝对路径
HICON CreateIconFromImage(Image* img);
HICON CreateSizedIconFromImage(Image* img, int size);
void CreatePreviewWindow();
void ShowPreviewWindow();
void HidePreviewWindow();
void TogglePixelPreviewWindow();
void CloseCalibrationWindow();
void ToggleCalibrationFullscreen();
void SetMainPanel(UI::PanelId panel);
void DrawSettingsPanel(Graphics& graphics, HWND hwnd);
void InvalidateSettingsRenderCache();
void DrawApplicationShell(Graphics& graphics, HWND hwnd);
void PaintLibraryWindow(Graphics& graphics, HWND hwnd);
void PaintPresetManager(Graphics& graphics, HWND hwnd);
int HitLibraryItem(HWND hwnd, int x, int y);
bool HandleLibraryCategoryClick(HWND hwnd, int x, int y);
bool HandleLibraryImportClick(HWND hwnd, int x, int y);
bool ChooseAndImportCustomCrosshairs(HWND owner);
void HandleCustomCrosshairDrop(HWND owner, HDROP drop);
void RefreshPresetManager();
bool HandleCalibrationMouseDown(HWND hwnd, int x, int y);
bool HandleCalibrationMouseMove(HWND hwnd, int x, int y);
bool HandleCalibrationMouseUp(HWND hwnd);
bool HandleCalibrationMouseWheel(HWND hwnd, int delta);
bool HandleSettingsMouseDown(HWND hwnd, int x, int y);
bool HandleSettingsMouseMove(HWND hwnd, int x);
bool HandleSettingsMouseUp(HWND hwnd);
static void ScrollSettingsTo(HWND hwnd, float target, bool animate = true);
bool HandleHotkeyCapture(HWND hwnd, WPARAM virtualKey);
void CancelHotkeyCapture();
void BeginInteractionFeedback(HWND hwnd, int x, int y);
void EndInteractionFeedback(HWND hwnd, int x, int y);
void UpdateInteractionHover(HWND hwnd, int x, int y);
void ClearInteractionHover(HWND hwnd);
void DrawInteractionFeedback(Graphics& graphics);
void InvalidatePixelPreviews();
void ApplyColorToCrosshair();
bool ChooseCurrentCrosshairColor(HWND owner);
void SelectCurrentCrosshairColor(int index, const Color& color);
void DrawColoredImage(Graphics& graphics, Image* img, int x, int y, int width, int height, const Color& tintColor, float opacity = 1.0f);
void DrawColoredImageRegion(Graphics& graphics, Image* img, const RectF& destination,
    const RectF& source, const Color& tintColor, float opacity = 1.0f);
float EaseInOutCubic(float t);  // 缓动函数
void AdjustCrosshairScale(float delta);  // 调整准心缩放
void AdjustCrosshairOffset(int dx, int dy);  // 调整准心位置偏移
int DrawSliderControl(Graphics& graphics, int trackX, int trackY, int trackW, float fill);  // 绘制水平滑块，返回滑块中心X
void DrawResetIcon(Graphics& graphics, int x, int y);   // 绘制刷新/重置图标（14px）
void DrawStepButton(Graphics& graphics, int id, const wchar_t* sign);  // 绘制 ± 微调按钮
void GetStepBtnRect(int id, RECT* rc);  // 获取 ± 按钮矩形（id：0..7）
void RenderCrosshair();  // 用 UpdateLayeredWindow 渲染准心（每像素alpha，消除锯齿/闪烁）
void RenderCrosshair(bool interactive);
void RenderCrosshairSnapshot(const std::vector<CrosshairLayer>& layers, int blendMode, bool interactive);
void RenderCenterDot();
void UpdateOverlayZOrder();
bool TryMoveSingleLayerSurface();
void UpdateEditControls();  // 把当前数值同步到设置窗口的输入框
void ApplyScale(float v);     // 直接设定缩放（并刷新/保存）
void ApplyOffset(int x, int y);  // 直接设定偏移（并刷新/保存）
void ApplyRotation(float r);    // 直接设定旋转（并刷新/保存）
void ApplyHorizontalCompression(float value);
void ApplyVerticalCompression(float value);
void ApplyOpacity(int v);       // 直接设定透明度（并刷新/保存）
void ApplyLayer(int v);         // 直接设定层级（并刷新/保存）
bool IsCustomCrosshair(int index);  // 判断是否是自定义准心
void DeleteCustomCrosshair(int index);  // 删除自定义准心

// ===== 多图层与预设管理 =====
void SyncGlobalsFromSelectedLayer();  // 把选中图层参数拷到全局量（刷新 UI）
void SyncSelectedLayerFromGlobals();  // 把全局量写回选中图层
void AddLayerFromResource(int resIndex);  // 从资源库追加一个新图层
void RemoveLayerAt(int idx);              // 删除指定图层
void BuildRenderOrder(std::vector<int>& order);  // 按重叠模式计算绘制顺序
void SavePreset(const std::wstring& name);
bool LoadPreset(const std::wstring& name);
void DeletePreset(const std::wstring& name);
void RenamePreset(const std::wstring& oldName, const std::wstring& newName);
std::vector<std::wstring> ListPresets();
void DrawBlendButtons(Graphics& graphics);
void DrawLayerBar(Graphics& graphics);
void DrawPresetBar(Graphics& graphics);
void DrawLivePreview(Graphics& graphics);
std::wstring GetPresetNameFromEdit();          // 读取预设名称输入框（去除首尾空白）
void HandlePresetButton(int id);               // 处理预设工具条按钮(0保存/1加载/2重命名/3删除)
void NotifyUser(const std::wstring& title, const std::wstring& msg);  // 托盘气泡提示
void ShowLibraryWindow();
void ShowPresetManagerWindow();

bool g_interactiveRenderPending = false;
bool g_interactiveRenderTimerArmed = false;
ULONGLONG g_lastInteractiveRender = 0;
std::atomic<bool> g_interactiveRenderWorkerRunning(false);
std::thread g_interactiveRenderThread;
HDC g_crosshairSurfaceDC = nullptr;
HBITMAP g_crosshairSurfaceBitmap = nullptr;
HBITMAP g_crosshairSurfaceOriginal = nullptr;
void* g_crosshairSurfaceBits = nullptr;
int g_crosshairSurfaceWidth = 0;
int g_crosshairSurfaceHeight = 0;
int g_crosshairSurfaceContentWidth = 0;
int g_crosshairSurfaceContentHeight = 0;
int g_crosshairSurfaceScreenX = 0;
int g_crosshairSurfaceScreenY = 0;
std::mutex g_crosshairSurfaceMutex;

bool EnsureCrosshairSurface(int width, int height) {
    if (g_crosshairSurfaceDC && g_crosshairSurfaceBitmap &&
        g_crosshairSurfaceWidth >= width && g_crosshairSurfaceHeight >= height) return true;
    if (!g_crosshairSurfaceDC) g_crosshairSurfaceDC = CreateCompatibleDC(nullptr);
    if (!g_crosshairSurfaceDC) return false;

    int newWidth = std::max(width, g_crosshairSurfaceWidth > 0
        ? g_crosshairSurfaceWidth + g_crosshairSurfaceWidth / 4 : width);
    int newHeight = std::max(height, g_crosshairSurfaceHeight > 0
        ? g_crosshairSurfaceHeight + g_crosshairSurfaceHeight / 4 : height);
    BITMAPINFO bitmapInfo = {};
    bitmapInfo.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    bitmapInfo.bmiHeader.biWidth = newWidth;
    bitmapInfo.bmiHeader.biHeight = -newHeight;
    bitmapInfo.bmiHeader.biPlanes = 1;
    bitmapInfo.bmiHeader.biBitCount = 32;
    bitmapInfo.bmiHeader.biCompression = BI_RGB;
    void* bits = nullptr;
    HBITMAP bitmap = CreateDIBSection(nullptr, &bitmapInfo, DIB_RGB_COLORS, &bits, nullptr, 0);
    if (!bitmap) return false;

    if (g_crosshairSurfaceBitmap) {
        SelectObject(g_crosshairSurfaceDC, g_crosshairSurfaceOriginal);
        DeleteObject(g_crosshairSurfaceBitmap);
    }
    g_crosshairSurfaceOriginal = (HBITMAP)SelectObject(g_crosshairSurfaceDC, bitmap);
    g_crosshairSurfaceBitmap = bitmap;
    g_crosshairSurfaceBits = bits;
    g_crosshairSurfaceWidth = newWidth;
    g_crosshairSurfaceHeight = newHeight;
    return true;
}

void InvalidateMainPreview() {
    if (g_hwndPreview && g_bPreviewWindowVisible) {
        InvalidateRect(g_hwndPreview, nullptr, FALSE);
    }
}

void InvalidatePixelPreviews() {
    InvalidateMainPreview();
}

void WaitForInteractiveRenderWorker() {
    if (g_interactiveRenderThread.joinable()) g_interactiveRenderThread.join();
    g_interactiveRenderWorkerRunning = false;
}

void StartInteractiveRenderWorker() {
    if (g_interactiveRenderWorkerRunning) return;
    if (g_interactiveRenderThread.joinable()) g_interactiveRenderThread.join();
    std::vector<CrosshairLayer> layers = g_layers;
    int blendMode = g_blendMode;
    HWND notifyWindow = g_hwndCrosshair;
    g_interactiveRenderWorkerRunning = true;
    g_interactiveRenderThread = std::thread([layers = std::move(layers), blendMode, notifyWindow]() {
        RenderCrosshairSnapshot(layers, blendMode, true);
        g_interactiveRenderWorkerRunning = false;
        if (notifyWindow) PostMessage(notifyWindow, WM_INTERACTIVE_RENDER_COMPLETE, 0, 0);
    });
}

void RequestInteractiveRender(bool force = false) {
    if (!g_hwndCrosshair || (!g_bVisible && !g_calibrationActive)) return;
    const ULONGLONG frameInterval = 33;
    if (force) {
        KillTimer(g_hwndCrosshair, TIMER_INTERACTIVE_RENDER);
        g_interactiveRenderTimerArmed = false;
        g_interactiveRenderPending = false;
        WaitForInteractiveRenderWorker();
        RenderCrosshair(false);
        g_lastInteractiveRender = GetTickCount64();
        InvalidateMainPreview();
        return;
    }
    g_interactiveRenderPending = true;
    if (g_interactiveRenderTimerArmed) return;
    ULONGLONG elapsed = GetTickCount64() - g_lastInteractiveRender;
    UINT delay = (UINT)(elapsed >= frameInterval ? 1 : frameInterval - elapsed);
    SetTimer(g_hwndCrosshair, TIMER_INTERACTIVE_RENDER, std::max<UINT>(1, delay), nullptr);
    g_interactiveRenderTimerArmed = true;
}

static void ActivateExistingInstance() {
    HWND overlay = FindWindowW(CLASS_NAME, L"屏幕准心");
    if (overlay) PostMessageW(overlay, WM_SHOW_EXISTING_INSTANCE, 0, 0);

    HWND mainWindow = nullptr;
    for (int attempt = 0; attempt < 40 && !mainWindow; ++attempt) {
        mainWindow = FindWindowW(PREVIEW_CLASS_NAME, L"Crosshair Studio - 准心编辑器");
        if (!mainWindow) Sleep(25);
    }
    if (!mainWindow) return;

    DWORD processId = 0;
    GetWindowThreadProcessId(mainWindow, &processId);
    if (processId) AllowSetForegroundWindow(processId);
    ShowWindowAsync(mainWindow, IsIconic(mainWindow) ? SW_RESTORE : SW_SHOW);
    BringWindowToTop(mainWindow);
    SetForegroundWindow(mainWindow);
}

// 主函数
int WINAPI WinMain(HINSTANCE hInstance, HINSTANCE hPrevInstance, LPSTR lpCmdLine, int nCmdShow) {
    SetProcessDPIAware();
    g_hInst = hInstance;

    g_instanceMutex = CreateMutexW(nullptr, TRUE, L"Local\\CrosshairStudio.SingleInstance.v1");
    if (!g_instanceMutex) return 1;
    if (GetLastError() == ERROR_ALREADY_EXISTS) {
        CloseHandle(g_instanceMutex);
        g_instanceMutex = nullptr;
        ActivateExistingInstance();
        return 0;
    }
    
    // 获取程序所在目录并设置配置文件路径
    wchar_t exePath[MAX_PATH];
    GetModuleFileName(nullptr, exePath, MAX_PATH);
    std::wstring exeDir = exePath;
    size_t lastSlash = exeDir.find_last_of(L"\\/");
    if (lastSlash != std::wstring::npos) {
        exeDir.resize(lastSlash);
    }
    g_configPath = exeDir + L"\\crosshair_config.ini";
    // 直接构造绝对路径（exeDir已经是绝对路径）
    g_resourceDir = exeDir + L"\\resource";
    g_presetsDir = exeDir + L"\\presets";
    CreateDirectory(g_presetsDir.c_str(), nullptr);  // 目录已存在时忽略错误
    
    // 初始化 GDI+
    GdiplusStartupInput gdiplusStartupInput;
    ULONG_PTR gdiplusToken;
    Status status = GdiplusStartup(&gdiplusToken, &gdiplusStartupInput, nullptr);
    
    if (status != Ok) {
        MessageBox(nullptr, L"GDI+ 初始化失败！", L"错误", MB_ICONERROR);
        return 1;
    }
    
    // 加载程序图标
    // 优先从资源文件加载嵌入的图标（让exe文件本身显示图标）
    g_hAppIcon = (HICON)LoadImage(hInstance, MAKEINTRESOURCE(IDI_MAINICON), IMAGE_ICON,
        GetSystemMetrics(SM_CXICON), GetSystemMetrics(SM_CYICON), LR_DEFAULTCOLOR);
    g_hAppIconSmall = (HICON)LoadImage(hInstance, MAKEINTRESOURCE(IDI_MAINICON), IMAGE_ICON,
        GetSystemMetrics(SM_CXSMICON), GetSystemMetrics(SM_CYSMICON), LR_DEFAULTCOLOR);
    
    // 资源损坏或缺失时，也通过 GDI+ 解码实际像素，不直接读取 ICO 内部图标帧。
    if (!g_hAppIcon || !g_hAppIconSmall) {
        std::wstring logoPath = exeDir + L"\\logo.ico";
        if (fs::exists(logoPath)) {
            std::unique_ptr<Image> logo(Image::FromFile(logoPath.c_str()));
            if (logo && logo->GetLastStatus() == Ok) {
                if (!g_hAppIcon) g_hAppIcon = CreateSizedIconFromImage(
                    logo.get(), GetSystemMetrics(SM_CXICON));
                if (!g_hAppIconSmall) g_hAppIconSmall = CreateSizedIconFromImage(
                    logo.get(), GetSystemMetrics(SM_CXSMICON));
            }
        }
    }
    
    // 如果都没有，使用默认图标
    if (!g_hAppIcon) g_hAppIcon = LoadIcon(nullptr, IDI_APPLICATION);
    if (!g_hAppIconSmall) g_hAppIconSmall = g_hAppIcon;
    
    // 注册准心窗口类
    WNDCLASSEX wcex = {0};
    wcex.cbSize = sizeof(WNDCLASSEX);
    wcex.lpfnWndProc = WndProc;
    wcex.hInstance = hInstance;
    wcex.lpszClassName = CLASS_NAME;
    wcex.hbrBackground = (HBRUSH)GetStockObject(BLACK_BRUSH);
    wcex.hCursor = LoadCursor(nullptr, IDC_ARROW);
    wcex.hIcon = g_hAppIcon;  // 设置窗口图标
    wcex.hIconSm = g_hAppIconSmall;  // 设置小图标
    
    if (!RegisterClassEx(&wcex)) {
        MessageBox(nullptr, L"窗口类注册失败！", L"错误", MB_ICONERROR);
        return 1;
    }

    WNDCLASSEX centerDotClass = wcex;
    centerDotClass.lpfnWndProc = CenterDotWndProc;
    centerDotClass.lpszClassName = CENTER_DOT_CLASS_NAME;
    centerDotClass.hbrBackground = nullptr;
    centerDotClass.hIcon = nullptr;
    centerDotClass.hIconSm = nullptr;
    if (!RegisterClassEx(&centerDotClass)) return 1;
    
    // 注册预览窗口类
    WNDCLASSEX wcexPreview = {0};
    wcexPreview.cbSize = sizeof(WNDCLASSEX);
    wcexPreview.lpfnWndProc = ModernMainWndProc;
    wcexPreview.hInstance = hInstance;
    wcexPreview.lpszClassName = PREVIEW_CLASS_NAME;
    wcexPreview.hbrBackground = nullptr;  // 不使用系统背景，避免边框
    wcexPreview.hCursor = LoadCursor(nullptr, IDC_ARROW);
    wcexPreview.style = CS_HREDRAW | CS_VREDRAW;
    wcexPreview.hIcon = g_hAppIcon;  // 设置窗口图标
    wcexPreview.hIconSm = g_hAppIconSmall;  // 设置小图标
    
    if (!RegisterClassEx(&wcexPreview)) {
        MessageBox(nullptr, L"预览窗口类注册失败！", L"错误", MB_ICONERROR);
        return 1;
    }

    WNDCLASSEX pixelPreviewClass = wcexPreview;
    pixelPreviewClass.lpfnWndProc = PixelPreviewWndProc;
    pixelPreviewClass.lpszClassName = PIXEL_PREVIEW_CLASS_NAME;
    if (!RegisterClassEx(&pixelPreviewClass)) return 1;

    WNDCLASSEX libraryClass = wcexPreview;
    libraryClass.lpfnWndProc = LibraryWndProc;
    libraryClass.lpszClassName = LIBRARY_CLASS_NAME;
    if (!RegisterClassEx(&libraryClass)) return 1;

    WNDCLASSEX presetClass = wcexPreview;
    presetClass.lpfnWndProc = PresetManagerWndProc;
    presetClass.lpszClassName = PRESET_MANAGER_CLASS_NAME;
    if (!RegisterClassEx(&presetClass)) return 1;
    
    // 注册自定义菜单窗口类
    WNDCLASSEX wcexMenu = {0};
    wcexMenu.cbSize = sizeof(WNDCLASSEX);
    wcexMenu.lpfnWndProc = MenuWndProc;
    wcexMenu.hInstance = hInstance;
    wcexMenu.lpszClassName = MENU_CLASS_NAME;
    wcexMenu.hbrBackground = (HBRUSH)GetStockObject(BLACK_BRUSH);
    wcexMenu.hCursor = LoadCursor(nullptr, IDC_ARROW);
    wcexMenu.style = CS_HREDRAW | CS_VREDRAW;
    
    if (!RegisterClassEx(&wcexMenu)) {
        MessageBox(nullptr, L"菜单窗口类注册失败！", L"错误", MB_ICONERROR);
        return 1;
    }
    
    // 创建窗口（隐藏、无边框、置顶、透明）
    g_hwndCrosshair = CreateWindowEx(
        WS_EX_LAYERED | WS_EX_TRANSPARENT | WS_EX_TOPMOST | WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE,
        CLASS_NAME,
        L"屏幕准心",
        WS_POPUP,
        0, 0, 100, 100,
        nullptr,
        nullptr,
        hInstance,
        nullptr
    );
    
    if (!g_hwndCrosshair) {
        MessageBox(nullptr, L"窗口创建失败！", L"错误", MB_ICONERROR);
        return 1;
    }

    g_hwndCenterDot = CreateWindowEx(
        WS_EX_LAYERED | WS_EX_TRANSPARENT | WS_EX_TOPMOST | WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE,
        CENTER_DOT_CLASS_NAME,
        L"屏幕中心点",
        WS_POPUP,
        0, 0, 9, 9,
        nullptr,
        nullptr,
        hInstance,
        nullptr
    );
    if (!g_hwndCenterDot) return 1;
    
    // 不再使用颜色键透明（会丢失PNG的alpha通道导致锯齿）。
    // 改为在 RenderCrosshair 中用 UpdateLayeredWindow + 32位ARGB位图做每像素alpha合成。
    
    // 启动置顶保持定时器（每500ms强制置顶一次，兼容全屏游戏）
    SetTimer(g_hwndCrosshair, TIMER_KEEP_TOPMOST, 500, nullptr);
    
    // 加载准心图片
    LoadCrosshairImages();
    g_centerDotVisible = GetPrivateProfileInt(
        L"Settings", L"CenterDotVisible", 0, g_configPath.c_str()) != 0;
    
    // 检查是否加载了准心
    if (g_crosshairs.empty()) {
        // 检查 resource 文件夹是否存在
        std::wstring resourceDirStr = GetResourceDir();
        fs::path resourceDir = resourceDirStr;
        if (!fs::exists(resourceDir)) {
            MessageBox(nullptr, 
                L"❌ 找不到 resource 文件夹！\n\n"
                L"程序需要以下文件结构：\n"
                L"  crosshair.exe\n"
                L"  resource\\        ← 准心图片文件夹\n"
                L"    ├── 丁字 (1).png\n"
                L"    ├── 十字 (1).png\n"
                L"    └── ...\n\n"
                L"请将 resource 文件夹复制到程序目录。",
                L"缺少 resource 文件夹", 
                MB_ICONERROR);
        } else {
            MessageBox(nullptr, 
                L"⚠️ resource 文件夹是空的！\n\n"
                L"请将准心图片（PNG/JPG）放入 resource 文件夹。",
                L"未找到准心图片", 
                MB_ICONWARNING);
        }
    } else {
        // 加载保存的配置（多图层模式：配置直接构建 g_layers）
        LoadConfig();

        // 显示准心（根据配置中的显示状态）
        if (g_bVisible) {
            ShowWindow(g_hwndCrosshair, SW_SHOW);
            SetWindowPos(g_hwndCrosshair, HWND_TOPMOST, 0, 0, 0, 0, 
                SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
            // 用 UpdateLayeredWindow 重新渲染
            RenderCrosshair();
        }
    }

    if (g_centerDotVisible) RenderCenterDot();
    
    // 创建系统托盘图标
    CreateTrayIcon(g_hwndCrosshair);
    
    // 启动即打开设置界面（任务栏可随时重新打开）。
    // 注意：必须在消息循环启动后再创建预览窗口，否则在消息泵就绪前
    // 创建子控件会导致卡死/崩溃。这里用 PostMessage 延迟到循环启动后执行。
    PostMessage(g_hwndCrosshair, WM_COMMAND, MAKEWPARAM(IDM_SHOW_SETTINGS, 0), 0);
    

    RegisterConfiguredHotkeys();
    
    // 显示通知
    g_nid.uFlags |= NIF_INFO;
    wcscpy_s(g_nid.szInfoTitle, L"屏幕准心");
    std::wstring startupTip = L"程序已启动\n" + HotkeyBindingText(g_hotkeys[HOTKEY_TOGGLE]) +
        L" 显示/隐藏准心\n单击托盘图标打开主窗口";
    wcsncpy_s(g_nid.szInfo, startupTip.c_str(), _TRUNCATE);
    g_nid.dwInfoFlags = NIIF_INFO;
    Shell_NotifyIcon(NIM_MODIFY, &g_nid);
    
    // 消息循环
    MSG msg;
    while (GetMessage(&msg, nullptr, 0, 0)) {
        TranslateMessage(&msg);
        DispatchMessage(&msg);
    }
    
    // 清理
    WaitForInteractiveRenderWorker();
    UnregisterConfiguredHotkeys();
    Shell_NotifyIcon(NIM_DELETE, &g_nid);
    // 停止GIF动画定时器
    if (g_hwndCrosshair) {
        KillTimer(g_hwndCrosshair, TIMER_GIF_ANIM);
    }
    if (g_pCurrentImage) delete g_pCurrentImage;
    for (auto& entry : g_libraryImageCache) delete entry.second;
    g_libraryImageCache.clear();
    for (auto& entry : g_previewImageCache) delete entry.second;
    g_previewImageCache.clear();
    for (auto& entry : g_interactiveImageCache) delete entry.second;
    g_interactiveImageCache.clear();
    for (auto& entry : g_compressionProjectionCache) delete entry.second;
    g_compressionProjectionCache.clear();
    g_imageContentBoundsCache.clear();
    if (g_crosshairSurfaceDC) {
        if (g_crosshairSurfaceBitmap) {
            SelectObject(g_crosshairSurfaceDC, g_crosshairSurfaceOriginal);
            DeleteObject(g_crosshairSurfaceBitmap);
        }
        DeleteDC(g_crosshairSurfaceDC);
        g_crosshairSurfaceDC = nullptr;
        g_crosshairSurfaceBitmap = nullptr;
        g_crosshairSurfaceBits = nullptr;
    }
    if (g_uiBufferDC) {
        if (g_uiBufferBitmap) {
            SelectObject(g_uiBufferDC, g_uiBufferOriginal);
            DeleteObject(g_uiBufferBitmap);
        }
        DeleteDC(g_uiBufferDC);
        g_uiBufferDC = nullptr;
        g_uiBufferBitmap = nullptr;
    }
    if (g_pixelPreviewBufferDC) {
        if (g_pixelPreviewBufferBitmap) {
            SelectObject(g_pixelPreviewBufferDC, g_pixelPreviewBufferOriginal);
            DeleteObject(g_pixelPreviewBufferBitmap);
        }
        DeleteDC(g_pixelPreviewBufferDC);
        g_pixelPreviewBufferDC = nullptr;
        g_pixelPreviewBufferBitmap = nullptr;
    }
    if (g_uiEditFont) {
        DeleteObject(g_uiEditFont);
        g_uiEditFont = nullptr;
    }
    InvalidateSettingsRenderCache();
    GdiplusShutdown(gdiplusToken);
    if (g_instanceMutex) {
        ReleaseMutex(g_instanceMutex);
        CloseHandle(g_instanceMutex);
        g_instanceMutex = nullptr;
    }
    
    return (int)msg.wParam;
}

// 窗口过程
LRESULT CALLBACK WndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    switch (msg) {
        case WM_PAINT: {
            // 准心内容通过 UpdateLayeredWindow 绘制，这里仅做空绘制以验证绘制区域
            PAINTSTRUCT ps;
            BeginPaint(hwnd, &ps);
            EndPaint(hwnd, &ps);
            return 0;
        }

        case WM_MEASUREITEM:
            if (TrayMenu::HandleMeasureItem(reinterpret_cast<MEASUREITEMSTRUCT*>(lParam))) return TRUE;
            break;

        case WM_DRAWITEM:
            if (TrayMenu::HandleDrawItem(reinterpret_cast<DRAWITEMSTRUCT*>(lParam))) return TRUE;
            break;
        
        case WM_TRAYICON: {
            if (lParam == WM_RBUTTONUP) {
                ShowContextMenu(hwnd);
            } else if (lParam == WM_LBUTTONUP || lParam == WM_LBUTTONDBLCLK || lParam == NIN_SELECT) {
                WakeMainWindow();
            }
            return 0;
        }

        case WM_SHOW_EXISTING_INSTANCE:
            WakeMainWindow();
            return 0;
        
        case WM_COMMAND: {
            int wmId = LOWORD(wParam);
            
            if (wmId == IDM_TOGGLE) {
                ToggleVisibility();
            } else if (wmId == IDM_SHOW_SETTINGS) {
                ShowPreviewWindow();
            } else if (wmId == IDM_OPEN_SETTINGS) {
                WakeMainWindow();
                SetMainPanel(UI::PanelId::Settings);
            } else if (wmId == IDM_EXIT) {
                PostQuitMessage(0);
            } else if (wmId >= IDM_CROSSHAIR_BASE && wmId < IDM_CROSSHAIR_BASE + 1000) {
                // 选择准心（多图层模式：作为新图层加入）
                int index = wmId - IDM_CROSSHAIR_BASE;
                if (index >= 0 && index < g_crosshairs.size()) {
                    AddLayerFromResource(index);
                }
            } else if (wmId >= IDM_COLOR_BASE && wmId < IDM_COLOR_BASE + 100) {
                // 选择颜色
                int colorIndex = wmId - IDM_COLOR_BASE;
                if (colorIndex >= 0 && colorIndex < g_colors.size()) {
                    SelectCurrentCrosshairColor(colorIndex, g_colors[colorIndex].color);
                }
            }
            return 0;
        }
        
        case WM_PREVIEW_SELECT: {
            // 从预览窗口选择准心：把它作为新图层加入
            int index = (int)wParam;
            if (index >= 0 && index < g_crosshairs.size()) {
                AddLayerFromResource(index);
                // 自动显示准心
                if (!g_bVisible) {
                    g_bVisible = true;
                    ShowWindow(g_hwndCrosshair, SW_SHOW);
                    SetWindowPos(g_hwndCrosshair, HWND_TOPMOST, 0, 0, 0, 0, 
                        SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
                    
                    // 刷新预览窗口以更新开关状态（无动画）
                    if (g_hwndPreview && g_bPreviewWindowVisible) {
                        InvalidateRect(g_hwndPreview, nullptr, FALSE);
                    }
                }
                
                // 刷新预览窗口以更新选中状态
                if (g_hwndPreview && g_bPreviewWindowVisible) {
                    InvalidateRect(g_hwndPreview, nullptr, FALSE);
                    UpdateWindow(g_hwndPreview);
                }
            }
            return 0;
        }
        
        case WM_HOTKEY: {
            int action = (int)wParam - HOTKEY_ID_BASE;
            if (action == HOTKEY_TOGGLE) ToggleVisibility();
            else if (action == HOTKEY_PREVIOUS_PRESET) CyclePreset(-1);
            else if (action == HOTKEY_NEXT_PRESET) CyclePreset(1);
            return 0;
        }

        case WM_INTERACTIVE_RENDER_COMPLETE:
            WaitForInteractiveRenderWorker();
            g_lastInteractiveRender = GetTickCount64();
            InvalidateMainPreview();
            if (g_interactiveRenderPending) RequestInteractiveRender(false);
            return 0;
        
        case WM_TIMER: {
            if (wParam == TIMER_INTERACTIVE_RENDER) {
                KillTimer(hwnd, TIMER_INTERACTIVE_RENDER);
                g_interactiveRenderTimerArmed = false;
                if (g_interactiveRenderPending) {
                    if (g_interactiveRenderWorkerRunning) return 0;
                    g_interactiveRenderPending = false;
                    StartInteractiveRenderWorker();
                }
            } else if (wParam == TIMER_KEEP_TOPMOST) {
                // 定期强制窗口置顶（对抗全屏游戏）
                if (!g_inSizeMove) UpdateOverlayZOrder();
            } else if (wParam == TIMER_GIF_ANIM) {
                // GIF动画帧更新
                if (g_isGifAnimation && g_pCurrentImage && g_gifFrameCount > 1) {
                    // 切换到下一帧
                    g_gifCurrentFrame = (g_gifCurrentFrame + 1) % g_gifFrameCount;
                    g_pCurrentImage->SelectActiveFrame(&g_gifFrameDimension, g_gifCurrentFrame);
                    
                    // 用 UpdateLayeredWindow 重新渲染新帧
                    RenderCrosshair();
                }
            }
            return 0;
        }
        
        case WM_DESTROY:
            // 清理定时器
            KillTimer(hwnd, TIMER_KEEP_TOPMOST);
            KillTimer(hwnd, TIMER_GIF_ANIM);
            KillTimer(hwnd, TIMER_INTERACTIVE_RENDER);
            WaitForInteractiveRenderWorker();
            PostQuitMessage(0);
            return 0;
    }
    
    return DefWindowProc(hwnd, msg, wParam, lParam);
}

LRESULT CALLBACK CenterDotWndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    if (msg == WM_NCHITTEST) return HTTRANSPARENT;
    if (msg == WM_DISPLAYCHANGE) {
        if (g_centerDotVisible) RenderCenterDot();
        return 0;
    }
    if (msg == WM_PAINT) {
        PAINTSTRUCT paint;
        BeginPaint(hwnd, &paint);
        EndPaint(hwnd, &paint);
        return 0;
    }
    return DefWindowProc(hwnd, msg, wParam, lParam);
}

// 加载准心图片
void LoadCrosshairImages() {
    std::wstring resourceDirStr = GetResourceDir();
    fs::path resourceDir = resourceDirStr;
    
    if (!fs::exists(resourceDir) || !fs::is_directory(resourceDir)) {
        MessageBox(nullptr, L"resource 文件夹不存在！", L"警告", MB_ICONWARNING);
        return;
    }
    
    std::vector<std::wstring> extensions = {L".png", L".jpg", L".jpeg", L".bmp", L".gif", L".tif", L".tiff", L".ico"};

    for (const auto& entry : fs::recursive_directory_iterator(resourceDir)) {
        if (!entry.is_regular_file()) continue;
        
        std::wstring ext = entry.path().extension().wstring();
        std::transform(ext.begin(), ext.end(), ext.begin(), ::tolower);
        
        if (std::find(extensions.begin(), extensions.end(), ext) != extensions.end()) {
            // 排除非准心图片（bg.png 用作背景，logo.png 用作图标）
            std::wstring filename = entry.path().filename().wstring();
            if (filename == L"bg.png" || filename == L"logo.png") {
                continue;
            }
            
            CrosshairInfo info;
            info.name = entry.path().stem().wstring();
            info.path = fs::absolute(entry.path()).wstring();
            info.group = GetGroupName(info.name);
            std::error_code relativeError;
            fs::path relative = fs::relative(entry.path(), resourceDir, relativeError);
            std::wstring rootFolder;
            if (!relativeError && relative.begin() != relative.end()) rootFolder = relative.begin()->wstring();
            info.custom = rootFolder == L"自定义" ||
                (rootFolder != L"默认" && info.group == L"自定义");
            if (!info.custom && info.group == L"自定义") info.group = L"战术";
            if (info.custom) {
                std::unique_ptr<Image> analysisImage(Image::FromFile(info.path.c_str()));
                info.tintable = ImageAnalysis::IsTintable(analysisImage.get());
            } else {
                info.tintable = true;
            }
            g_crosshairs.push_back(info);
        }
    }
    
    // 按分组和名称排序
    std::sort(g_crosshairs.begin(), g_crosshairs.end(), 
        [](const CrosshairInfo& a, const CrosshairInfo& b) {
            if (a.custom != b.custom) return !a.custom;
            if (a.group != b.group) return a.group < b.group;
            return a.name < b.name;
        });

    g_tabGroups = {L"默认准星", L"自定义"};
    g_currentTabIndex = std::max(0, std::min(1, g_currentTabIndex));
    g_currentSubcategoryIndex = std::max(0,
        std::min((int)g_defaultSubgroups.size() - 1, g_currentSubcategoryIndex));
}

static bool IsSupportedCrosshairImage(const fs::path& path) {
    static const std::vector<std::wstring> extensions = {
        L".png", L".jpg", L".jpeg", L".bmp", L".gif", L".tif", L".tiff", L".ico"
    };
    std::wstring extension = path.extension().wstring();
    std::transform(extension.begin(), extension.end(), extension.begin(), towlower);
    return std::find(extensions.begin(), extensions.end(), extension) != extensions.end();
}

static fs::path GetCustomResourceDirectory() {
    return fs::path(GetResourceDir()) / L"自定义";
}

static bool SameFilesystemPath(const fs::path& left, const fs::path& right) {
    std::error_code error;
    fs::path normalizedLeft = fs::weakly_canonical(left, error);
    if (error) { error.clear(); normalizedLeft = fs::absolute(left, error).lexically_normal(); }
    error.clear();
    fs::path normalizedRight = fs::weakly_canonical(right, error);
    if (error) { error.clear(); normalizedRight = fs::absolute(right, error).lexically_normal(); }
    return _wcsicmp(normalizedLeft.wstring().c_str(), normalizedRight.wstring().c_str()) == 0;
}

static fs::path MakeUniqueImportPath(const fs::path& source, const fs::path& directory) {
    fs::path destination = directory / source.filename();
    if (!fs::exists(destination) || SameFilesystemPath(source, destination)) return destination;
    const std::wstring stem = source.stem().wstring();
    const std::wstring extension = source.extension().wstring();
    for (int suffix = 2; suffix < 10000; ++suffix) {
        destination = directory / (stem + L" (" + std::to_wstring(suffix) + L")" + extension);
        if (!fs::exists(destination)) return destination;
    }
    return {};
}

static int FindCrosshairByPath(const fs::path& path) {
    for (int index = 0; index < (int)g_crosshairs.size(); ++index) {
        if (SameFilesystemPath(g_crosshairs[index].path, path)) return index;
    }
    return -1;
}

static bool ImportCustomCrosshairFiles(HWND owner, const std::vector<std::wstring>& files) {
    if (files.empty()) return false;

    fs::path destinationDirectory = GetCustomResourceDirectory();
    std::error_code error;
    fs::create_directories(destinationDirectory, error);
    if (error) {
        MessageBoxW(owner, (L"无法创建自定义准星目录：\n" + destinationDirectory.wstring()).c_str(),
            L"导入图片", MB_OK | MB_ICONERROR);
        return false;
    }

    std::vector<fs::path> importedPaths;
    std::vector<std::wstring> failures;
    for (const std::wstring& file : files) {
        fs::path source(file);
        if (!fs::is_regular_file(source, error) || error) {
            failures.push_back(source.filename().wstring() + L"：文件不存在或无法读取");
            error.clear();
            continue;
        }
        if (!IsSupportedCrosshairImage(source)) {
            failures.push_back(source.filename().wstring() + L"：不支持的图片格式");
            continue;
        }
        std::unique_ptr<Image> image(Image::FromFile(source.wstring().c_str()));
        if (!image || image->GetLastStatus() != Ok || image->GetWidth() == 0 || image->GetHeight() == 0) {
            failures.push_back(source.filename().wstring() + L"：图片文件无效");
            continue;
        }

        fs::path destination = MakeUniqueImportPath(source, destinationDirectory);
        if (destination.empty()) {
            failures.push_back(source.filename().wstring() + L"：无法生成目标文件名");
            continue;
        }
        if (!SameFilesystemPath(source, destination)) {
            error.clear();
            fs::copy_file(source, destination, fs::copy_options::none, error);
            if (error) {
                failures.push_back(source.filename().wstring() + L"：复制失败");
                continue;
            }
        }
        importedPaths.push_back(destination);
    }

    if (!importedPaths.empty()) {
        g_crosshairs.clear();
        LoadCrosshairImages();
        g_currentTabIndex = 1;
        g_libraryScroll = 0;
        g_selectedLibraryIndex = FindCrosshairByPath(importedPaths.back());
        if (g_selectedLibraryIndex < 0 && !g_crosshairs.empty()) g_selectedLibraryIndex = 0;
        if (g_hwndPreview) InvalidateRect(g_hwndPreview, nullptr, FALSE);
        if (g_hwndLibrary) InvalidateRect(g_hwndLibrary, nullptr, FALSE);
    }

    if (!failures.empty()) {
        std::wstring message = L"以下文件未能导入：\n\n";
        size_t shown = std::min<size_t>(failures.size(), 8);
        for (size_t i = 0; i < shown; ++i) message += L"• " + failures[i] + L"\n";
        if (failures.size() > shown) message += L"其余 " + std::to_wstring(failures.size() - shown) + L" 个文件也未能导入。";
        MessageBoxW(owner, message.c_str(), L"导入图片", MB_OK | MB_ICONWARNING);
    }
    return !importedPaths.empty();
}

bool ChooseAndImportCustomCrosshairs(HWND owner) {
    std::vector<wchar_t> buffer(65536, L'\0');
    const wchar_t filter[] =
        L"图片文件 (*.png;*.jpg;*.jpeg;*.bmp;*.gif;*.tif;*.tiff;*.ico)\0"
        L"*.png;*.jpg;*.jpeg;*.bmp;*.gif;*.tif;*.tiff;*.ico\0"
        L"所有文件 (*.*)\0*.*\0\0";
    OPENFILENAMEW dialog = {};
    dialog.lStructSize = sizeof(dialog);
    dialog.hwndOwner = owner;
    dialog.lpstrFilter = filter;
    dialog.lpstrFile = buffer.data();
    dialog.nMaxFile = (DWORD)buffer.size();
    dialog.Flags = OFN_ALLOWMULTISELECT | OFN_EXPLORER | OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST;
    dialog.lpstrTitle = L"导入自定义准星图片";
    if (!GetOpenFileNameW(&dialog)) return false;

    std::vector<std::wstring> files;
    const wchar_t* first = buffer.data();
    const wchar_t* next = first + wcslen(first) + 1;
    if (*next == L'\0') {
        files.emplace_back(first);
    } else {
        fs::path directory(first);
        while (*next != L'\0') {
            files.push_back((directory / next).wstring());
            next += wcslen(next) + 1;
        }
    }
    return ImportCustomCrosshairFiles(owner, files);
}

void HandleCustomCrosshairDrop(HWND owner, HDROP drop) {
    std::vector<std::wstring> files;
    UINT count = DragQueryFileW(drop, 0xFFFFFFFF, nullptr, 0);
    for (UINT index = 0; index < count; ++index) {
        UINT length = DragQueryFileW(drop, index, nullptr, 0);
        std::wstring path(length + 1, L'\0');
        DragQueryFileW(drop, index, path.data(), length + 1);
        path.resize(length);
        files.push_back(path);
    }
    DragFinish(drop);
    ImportCustomCrosshairFiles(owner, files);
}

// 获取准心分组名称
std::wstring GetGroupName(const std::wstring& name) {
    if (name.find(L"丁字") != std::wstring::npos) return L"丁字";
    if (name.find(L"十字") != std::wstring::npos) return L"十字";
    if (name.find(L"圆点") != std::wstring::npos) return L"圆点";
    if (name.find(L"小圆") != std::wstring::npos) return L"圆点";
    if (name.find(L"指示圈") != std::wstring::npos) return L"指示圈";
    if (name.find(L"战术") != std::wstring::npos || name.find(L"M145") != std::wstring::npos) 
        return L"战术";
    return L"自定义";
}

// 获取resource目录的绝对路径（使用exe目录）
std::wstring GetResourceDir() {
    // 优先使用全局变量，确保一致性
    if (!g_resourceDir.empty()) {
        return g_resourceDir;
    }

    // 使用GetModuleFileName获取exe完整路径
    wchar_t exePath[MAX_PATH];
    DWORD result = GetModuleFileNameW(nullptr, exePath, MAX_PATH);
    if (result == 0 || result == MAX_PATH) {
        // 获取失败，使用应用数据目录作为后备
        char appDataPath[MAX_PATH];
        if (SUCCEEDED(SHGetFolderPathA(NULL, CSIDL_APPDATA, NULL, 0, appDataPath))) {
            std::string pathStr = std::string(appDataPath) + "\\Crosshair\\resource";
            return std::wstring(pathStr.begin(), pathStr.end());
        }
        return L"./resource"; // 最后的回退方案
    }

    // 将exePath复制到一个可以修改的缓冲区
    wchar_t exeDir[MAX_PATH];
    wcscpy_s(exeDir, exePath);

    // 使用PathRemoveFileSpec移除文件名，只保留目录
    if (PathRemoveFileSpecW(exeDir)) {
        // 拼接resource路径
        std::wstring resourcePath = std::wstring(exeDir) + L"\\resource";
        return resourcePath;
    }

    // 如果PathRemoveFileSpec失败，手动查找最后一个斜杠
    std::wstring exePathStr = exePath;
    size_t lastSlash = exePathStr.find_last_of(L"\\/");
    if (lastSlash != std::wstring::npos) {
        exePathStr.resize(lastSlash);
        return exePathStr + L"\\resource";
    }

    // 最后的回退方案
    return L"./resource";
}

// 从 GDI+ Image 创建 HICON
HICON CreateIconFromImage(Image* img) {
    if (!img || img->GetLastStatus() != Ok) return nullptr;
    int size = std::max(1, std::max((int)img->GetWidth(), (int)img->GetHeight()));
    return CreateSizedIconFromImage(img, size);
}

HICON CreateSizedIconFromImage(Image* img, int size) {
    if (!img || img->GetLastStatus() != Ok || size <= 0) return nullptr;
    Bitmap bitmap(size, size, PixelFormat32bppARGB);
    Graphics graphics(&bitmap);
    graphics.SetCompositingMode(CompositingModeSourceCopy);
    graphics.SetCompositingQuality(CompositingQualityHighQuality);
    graphics.SetInterpolationMode(InterpolationModeHighQualityBicubic);
    graphics.SetPixelOffsetMode(PixelOffsetModeHighQuality);
    graphics.Clear(Color(0, 0, 0, 0));
    float sourceWidth = (float)std::max<UINT>(1, img->GetWidth());
    float sourceHeight = (float)std::max<UINT>(1, img->GetHeight());
    float scale = std::min(size / sourceWidth, size / sourceHeight);
    float width = sourceWidth * scale;
    float height = sourceHeight * scale;
    graphics.DrawImage(img, RectF((size - width) * 0.5f, (size - height) * 0.5f, width, height));
    HICON icon = nullptr;
    return bitmap.GetHICON(&icon) == Ok ? icon : nullptr;
}

// 创建系统托盘图标
void CreateTrayIcon(HWND hwnd) {
    g_nid.cbSize = sizeof(NOTIFYICONDATA);
    g_nid.hWnd = hwnd;
    g_nid.uID = TRAY_ID;
    g_nid.uFlags = NIF_ICON | NIF_MESSAGE | NIF_TIP;
    g_nid.uCallbackMessage = WM_TRAYICON;
    
    g_nid.hIcon = g_hAppIconSmall ? g_hAppIconSmall : LoadIcon(nullptr, IDI_APPLICATION);
    wcscpy_s(g_nid.szTip, L"Crosshair Studio - 单击打开，右键选择预设");
    
    Shell_NotifyIcon(NIM_ADD, &g_nid);
}

// 显示托盘右键菜单
void ShowContextMenu(HWND hwnd) {
    POINT pt;
    GetCursorPos(&pt);
    std::vector<std::wstring> presets = ListPresets();
    std::sort(presets.begin(), presets.end());

    UINT command = TrayMenu::Show(hwnd, pt, g_bVisible, presets, g_currentPresetName,
        IDM_TOGGLE, IDM_OPEN_SETTINGS, IDM_EXIT, IDM_PRESET_BASE);

    if (command == IDM_TOGGLE) ToggleVisibility();
    else if (command == IDM_OPEN_SETTINGS) {
        WakeMainWindow();
        SetMainPanel(UI::PanelId::Settings);
    }
    else if (command == IDM_EXIT) PostQuitMessage(0);
    else if (command >= IDM_PRESET_BASE && command < IDM_PRESET_BASE + presets.size()) {
        const std::wstring& name = presets[command - IDM_PRESET_BASE];
        if (LoadPreset(name)) {
            g_currentPresetName = name;
            g_presetManagerItems = presets;
            g_presetManagerSelection = (int)(command - IDM_PRESET_BASE);
            UpdateEditControls();
            if (g_hwndPreview) InvalidateRect(g_hwndPreview, nullptr, FALSE);
        }
    }

}

void WakeMainWindow() {
    ShowPreviewWindow();
    if (!g_hwndPreview) return;
    ShowWindow(g_hwndPreview, IsIconic(g_hwndPreview) ? SW_RESTORE : SW_SHOW);
    SetWindowPos(g_hwndPreview, HWND_TOP, 0, 0, 0, 0,
        SWP_SHOWWINDOW | SWP_NOMOVE | SWP_NOSIZE);
    BringWindowToTop(g_hwndPreview);
    SetForegroundWindow(g_hwndPreview);
    FlashWindow(g_hwndPreview, FALSE);
}

static bool ApplyPresetByName(const std::wstring& name) {
    if (!LoadPreset(name)) return false;
    g_currentPresetName = name;
    g_presetManagerItems = ListPresets();
    std::sort(g_presetManagerItems.begin(), g_presetManagerItems.end());
    g_presetManagerSelection = -1;
    for (int index = 0; index < (int)g_presetManagerItems.size(); ++index) {
        if (_wcsicmp(g_presetManagerItems[index].c_str(), name.c_str()) == 0) {
            g_presetManagerSelection = index;
            break;
        }
    }
    UpdateEditControls();
    if (g_hwndPreview) InvalidateRect(g_hwndPreview, nullptr, FALSE);
    return true;
}

void CyclePreset(int direction) {
    std::vector<std::wstring> presets = ListPresets();
    std::sort(presets.begin(), presets.end());
    if (presets.empty()) {
        NotifyUser(L"预设准星", L"当前还没有已保存的预设");
        return;
    }
    int current = -1;
    for (int index = 0; index < (int)presets.size(); ++index) {
        if (_wcsicmp(presets[index].c_str(), g_currentPresetName.c_str()) == 0) {
            current = index;
            break;
        }
    }
    int next = direction < 0
        ? (current < 0 ? (int)presets.size() - 1 : (current - 1 + (int)presets.size()) % (int)presets.size())
        : (current < 0 ? 0 : (current + 1) % (int)presets.size());
    if (ApplyPresetByName(presets[next])) {
        NotifyUser(L"预设准星", L"已应用「" + presets[next] + L"」");
    }
}

void UnregisterConfiguredHotkeys() {
    if (!g_hwndCrosshair) return;
    for (int index = 0; index < HOTKEY_ACTION_COUNT; ++index) {
        UnregisterHotKey(g_hwndCrosshair, HOTKEY_ID_BASE + index);
        g_hotkeyRegistered[index] = false;
    }
}

bool RegisterConfiguredHotkeys() {
    if (!g_hwndCrosshair) return false;
    UnregisterConfiguredHotkeys();
    bool allRegistered = true;
    for (int index = 0; index < HOTKEY_ACTION_COUNT; ++index) {
        g_hotkeyRegistered[index] = RegisterHotKey(g_hwndCrosshair, HOTKEY_ID_BASE + index,
            g_hotkeys[index].modifiers | MOD_NOREPEAT, g_hotkeys[index].virtualKey) != FALSE;
        allRegistered = allRegistered && g_hotkeyRegistered[index];
    }
    return allRegistered;
}

static bool RestoreDefaultHotkeys(HWND hwnd) {
    HotkeyBinding previous[HOTKEY_ACTION_COUNT] = {};
    for (int index = 0; index < HOTKEY_ACTION_COUNT; ++index) previous[index] = g_hotkeys[index];

    g_hotkeyCapture = -1;
    UnregisterConfiguredHotkeys();
    for (int index = 0; index < HOTKEY_ACTION_COUNT; ++index) g_hotkeys[index] = g_defaultHotkeys[index];
    if (!RegisterConfiguredHotkeys()) {
        for (int index = 0; index < HOTKEY_ACTION_COUNT; ++index) g_hotkeys[index] = previous[index];
        RegisterConfiguredHotkeys();
        MessageBoxW(hwnd, L"默认快捷键中的某个组合键已被系统或其他程序占用，已保留当前设置。",
            L"恢复默认快捷键", MB_OK | MB_ICONWARNING);
        InvalidateSettingsRenderCache();
        InvalidateRect(hwnd, nullptr, FALSE);
        return false;
    }

    SaveConfig();
    InvalidateSettingsRenderCache();
    InvalidateRect(hwnd, nullptr, FALSE);
    return true;
}

static bool IsExtendedVirtualKey(UINT virtualKey) {
    return virtualKey == VK_LEFT || virtualKey == VK_RIGHT || virtualKey == VK_UP ||
        virtualKey == VK_DOWN || virtualKey == VK_PRIOR || virtualKey == VK_NEXT ||
        virtualKey == VK_HOME || virtualKey == VK_END || virtualKey == VK_INSERT ||
        virtualKey == VK_DELETE || virtualKey == VK_DIVIDE || virtualKey == VK_NUMLOCK;
}

std::wstring HotkeyBindingText(const HotkeyBinding& binding) {
    std::wstring text;
    if (binding.modifiers & MOD_CONTROL) text += L"Ctrl + ";
    if (binding.modifiers & MOD_ALT) text += L"Alt + ";
    if (binding.modifiers & MOD_SHIFT) text += L"Shift + ";
    if (binding.modifiers & MOD_WIN) text += L"Win + ";

    if (binding.virtualKey >= 'A' && binding.virtualKey <= 'Z') {
        text.push_back((wchar_t)binding.virtualKey);
    } else if (binding.virtualKey >= '0' && binding.virtualKey <= '9') {
        text.push_back((wchar_t)binding.virtualKey);
    } else if (binding.virtualKey >= VK_F1 && binding.virtualKey <= VK_F24) {
        text += L"F" + std::to_wstring(binding.virtualKey - VK_F1 + 1);
    } else {
        UINT scanCode = MapVirtualKeyW(binding.virtualKey, MAPVK_VK_TO_VSC);
        LONG keyData = (LONG)(scanCode << 16);
        if (IsExtendedVirtualKey(binding.virtualKey)) keyData |= 1 << 24;
        wchar_t keyName[64] = {};
        if (GetKeyNameTextW(keyData, keyName, _countof(keyName)) > 0) text += keyName;
        else text += L"VK " + std::to_wstring(binding.virtualKey);
    }
    return text;
}

void CancelHotkeyCapture() {
    if (g_hotkeyCapture < 0) return;
    g_hotkeyCapture = -1;
    RegisterConfiguredHotkeys();
    InvalidateSettingsRenderCache();
    if (g_hwndPreview) InvalidateRect(g_hwndPreview, nullptr, FALSE);
}

bool HandleHotkeyCapture(HWND hwnd, WPARAM virtualKey) {
    if (g_hotkeyCapture < 0) return false;
    if (virtualKey == VK_ESCAPE) {
        CancelHotkeyCapture();
        return true;
    }
    if (virtualKey == VK_CONTROL || virtualKey == VK_LCONTROL || virtualKey == VK_RCONTROL ||
        virtualKey == VK_SHIFT || virtualKey == VK_LSHIFT || virtualKey == VK_RSHIFT ||
        virtualKey == VK_MENU || virtualKey == VK_LMENU || virtualKey == VK_RMENU ||
        virtualKey == VK_LWIN || virtualKey == VK_RWIN) return true;

    UINT modifiers = 0;
    if (GetKeyState(VK_CONTROL) & 0x8000) modifiers |= MOD_CONTROL;
    if (GetKeyState(VK_MENU) & 0x8000) modifiers |= MOD_ALT;
    if (GetKeyState(VK_SHIFT) & 0x8000) modifiers |= MOD_SHIFT;
    if ((GetKeyState(VK_LWIN) & 0x8000) || (GetKeyState(VK_RWIN) & 0x8000)) modifiers |= MOD_WIN;
    if (modifiers == 0) {
        MessageBoxW(hwnd, L"快捷键必须包含 Ctrl、Alt、Shift 或 Win 中的至少一个修饰键。",
            L"设置快捷键", MB_OK | MB_ICONINFORMATION);
        return true;
    }

    HotkeyBinding candidate = {modifiers, (UINT)virtualKey};
    for (int index = 0; index < HOTKEY_ACTION_COUNT; ++index) {
        if (index != g_hotkeyCapture && g_hotkeys[index].modifiers == candidate.modifiers &&
            g_hotkeys[index].virtualKey == candidate.virtualKey) {
            MessageBoxW(hwnd, L"这个组合键已经分配给其他功能。", L"设置快捷键",
                MB_OK | MB_ICONWARNING);
            return true;
        }
    }

    int capture = g_hotkeyCapture;
    HotkeyBinding previous = g_hotkeys[capture];
    g_hotkeys[capture] = candidate;
    g_hotkeyCapture = -1;
    if (!RegisterConfiguredHotkeys()) {
        g_hotkeys[capture] = previous;
        RegisterConfiguredHotkeys();
        MessageBoxW(hwnd, L"该组合键已被系统或其他程序占用，请选择其他组合键。",
            L"设置快捷键", MB_OK | MB_ICONWARNING);
    } else {
        SaveConfig();
    }
    InvalidateSettingsRenderCache();
    InvalidateRect(hwnd, nullptr, FALSE);
    return true;
}

// 设置准心
void SetCrosshair(int index) {
    if (index < 0 || index >= g_crosshairs.size()) return;
    
    // 删除旧图片
    if (g_pCurrentImage) {
        delete g_pCurrentImage;
        g_pCurrentImage = nullptr;
    }
    
    // 加载新图片
    g_pCurrentImage = Image::FromFile(g_crosshairs[index].path.c_str());
    
    if (!g_pCurrentImage || g_pCurrentImage->GetLastStatus() != Ok) {
        MessageBox(nullptr, L"加载图片失败！", L"错误", MB_ICONERROR);
        return;
    }
    
    g_currentIndex = index;
    
    // 停止之前的GIF动画定时器
    KillTimer(g_hwndCrosshair, TIMER_GIF_ANIM);
    g_isGifAnimation = false;
    g_gifCurrentFrame = 0;
    g_gifFrameCount = 0;
    
    // 检测是否是GIF文件并获取帧信息
    std::wstring ext = g_crosshairs[index].path;
    std::transform(ext.begin(), ext.end(), ext.begin(), ::tolower);
    if (ext.find(L".gif") != std::wstring::npos) {
        // 获取GIF帧数
        UINT frameCount = g_pCurrentImage->GetFrameDimensionsCount();
        if (frameCount > 0) {
            GUID* pDimensionIDs = new GUID[frameCount];
            g_pCurrentImage->GetFrameDimensionsList(pDimensionIDs, frameCount);
            
            // 查找时间维度
            for (UINT i = 0; i < frameCount; i++) {
                if (pDimensionIDs[i] == FrameDimensionTime) {
                    g_gifFrameCount = g_pCurrentImage->GetFrameCount(&pDimensionIDs[i]);
                    if (g_gifFrameCount > 1) {
                        g_isGifAnimation = true;
                        g_gifFrameDimension = FrameDimensionTime;
                        g_gifCurrentFrame = 0;
                        // 设置为第一帧
                        g_pCurrentImage->SelectActiveFrame(&g_gifFrameDimension, 0);
                        // 启动GIF动画定时器（每50ms更新一次，约20fps）
                        SetTimer(g_hwndCrosshair, TIMER_GIF_ANIM, 50, nullptr);
                    }
                    break;
                }
            }
            delete[] pDimensionIDs;
        }
    }
    
    // 窗口全屏定位由 RenderCrosshair 统一处理，这里不再调整窗口大小
    // 如果不是自定义准心，应用当前颜色到准心
    if (g_crosshairs[index].tintable) {
    ApplyColorToCrosshair();
    } else {
        // 自定义准心不应用颜色，直接刷新显示
        RenderCrosshair();
    }
    
    // 用 UpdateLayeredWindow 重新渲染
    RenderCrosshair();
    
    // 保存配置
    SaveConfig();
    
    // 不再显示通知，避免打扰用户
}

// 切换显示/隐藏
void ToggleVisibility() {
    g_bVisible = !g_bVisible;
    ShowWindow(g_hwndCrosshair, (g_bVisible && !g_calibrationActive) ? SW_SHOW : SW_HIDE);
    
    if (g_bVisible) {
        if (!g_calibrationActive) {
            SetWindowPos(g_hwndCrosshair, HWND_TOPMOST, 0, 0, 0, 0,
                SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
        }
        // 用 UpdateLayeredWindow 重新渲染
        RenderCrosshair();
    }
    
    // 保存配置
    SaveConfig();
    
    // 如果预览窗口打开，刷新显示（无动画）
    if (g_hwndPreview && g_bPreviewWindowVisible) {
        InvalidateRect(g_hwndPreview, nullptr, FALSE);
    }
    if (g_hwndPreview && g_calibrationActive) {
        InvalidateRect(g_hwndPreview, nullptr, FALSE);
    }
}

void RenderCenterDot() {
    if (!g_hwndCenterDot) return;
    if (!g_centerDotVisible || g_calibrationActive) {
        ShowWindow(g_hwndCenterDot, SW_HIDE);
        InvalidatePixelPreviews();
        return;
    }

    const int size = 9;
    BITMAPINFO bitmapInfo = {};
    bitmapInfo.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    bitmapInfo.bmiHeader.biWidth = size;
    bitmapInfo.bmiHeader.biHeight = -size;
    bitmapInfo.bmiHeader.biPlanes = 1;
    bitmapInfo.bmiHeader.biBitCount = 32;
    bitmapInfo.bmiHeader.biCompression = BI_RGB;
    void* bits = nullptr;
    HBITMAP bitmap = CreateDIBSection(nullptr, &bitmapInfo, DIB_RGB_COLORS, &bits, nullptr, 0);
    if (!bitmap) return;
    HDC memoryDC = CreateCompatibleDC(nullptr);
    HBITMAP original = (HBITMAP)SelectObject(memoryDC, bitmap);
    {
        Graphics graphics(memoryDC);
        graphics.SetSmoothingMode(SmoothingModeAntiAlias);
        graphics.SetCompositingMode(CompositingModeSourceCopy);
        graphics.Clear(Color(0, 0, 0, 0));
        SolidBrush halo(Color(150, 45, 0, 0));
        SolidBrush red(Color(255, 255, 32, 32));
        graphics.FillEllipse(&halo, RectF(1.0f, 1.0f, 7.0f, 7.0f));
        graphics.FillEllipse(&red, RectF(2.0f, 2.0f, 5.0f, 5.0f));
    }
    POINT destination = {
        GetSystemMetrics(SM_CXSCREEN) / 2 - size / 2,
        GetSystemMetrics(SM_CYSCREEN) / 2 - size / 2
    };
    SIZE windowSize = { size, size };
    POINT source = { 0, 0 };
    BLENDFUNCTION blend = { AC_SRC_OVER, 0, 255, AC_SRC_ALPHA };
    UpdateLayeredWindow(g_hwndCenterDot, nullptr, &destination, &windowSize,
        memoryDC, &source, 0, &blend, ULW_ALPHA);
    SelectObject(memoryDC, original);
    DeleteDC(memoryDC);
    DeleteObject(bitmap);
    ShowWindow(g_hwndCenterDot, SW_SHOWNOACTIVATE);
    if (g_centerDotVisible && g_hwndCenterDot) {
        SetWindowPos(g_hwndCenterDot, HWND_TOPMOST, 0, 0, 0, 0,
            SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE | SWP_SHOWWINDOW);
    }
}

void UpdateOverlayZOrder() {
    if (!g_calibrationActive && g_bVisible && g_hwndCrosshair && IsWindowVisible(g_hwndCrosshair)) {
        SetWindowPos(g_hwndCrosshair, HWND_TOPMOST, 0, 0, 0, 0,
            SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE | SWP_SHOWWINDOW);
    }
    if (!g_calibrationActive && g_centerDotVisible && g_hwndCenterDot && IsWindowVisible(g_hwndCenterDot)) {
        SetWindowPos(g_hwndCenterDot, HWND_TOPMOST, 0, 0, 0, 0,
            SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE | SWP_SHOWWINDOW);
    }
}

float CompressionFactor(float value) {
    float clamped = std::max(COMPRESSION_MIN, std::min(COMPRESSION_MAX, value));
    return 1.0f - clamped / 100.0f;
}

float CompressionRenderFactor(float value, float uncompressedExtent) {
    float factor = CompressionFactor(value);
    if (std::abs(factor) > 0.00001f) return factor;
    return 1.0f / std::max(1.0f, uncompressedExtent);
}

// 用 UpdateLayeredWindow 渲染准心（每像素alpha，支持旋转/缩放/偏移）
void RenderCrosshair() {
    WaitForInteractiveRenderWorker();
    RenderCrosshair(false);
}

void RenderCrosshair(bool interactive) {
    if (!interactive) WaitForInteractiveRenderWorker();
    std::vector<CrosshairLayer> layers = g_layers;
    RenderCrosshairSnapshot(layers, g_blendMode, interactive);
    if (!interactive) InvalidatePixelPreviews();
}

void RenderCrosshairSnapshot(const std::vector<CrosshairLayer>& layers, int blendMode, bool interactive) {
    if (!g_hwndCrosshair) return;
    if (!g_bVisible && !g_calibrationActive) return;

    int screenW = GetSystemMetrics(SM_CXSCREEN);
    int screenH = GetSystemMetrics(SM_CYSCREEN);
    std::vector<int> order;
    for (int i = 0; i < (int)layers.size(); ++i) order.push_back(i);
    if (blendMode == BLEND_LAYER) {
        std::stable_sort(order.begin(), order.end(),
            [&](int a, int b) { return layers[a].layer < layers[b].layer; });
    }

    int minX = 1000000000;
    int minY = 1000000000;
    int maxX = -1000000000;
    int maxY = -1000000000;
    bool hasVisibleLayer = false;
    int visibleLayerCount = 0;
    int visibleLayerIndex = -1;
    for (int index : order) {
        if (index < 0 || index >= (int)layers.size()) continue;
        const CrosshairLayer& layer = layers[index];
        if (!layer.visible || !layer.img) continue;
        hasVisibleLayer = true;
        visibleLayerCount++;
        visibleLayerIndex = index;
        float sw = std::max(1.0f, layer.img->GetWidth() * layer.scale);
        float sh = std::max(1.0f, layer.img->GetHeight() * layer.scale);
        float radians = layer.rotation * 3.1415926535f / 180.0f;
        float rotatedW = std::abs(sw * std::cos(radians)) + std::abs(sh * std::sin(radians));
        float rotatedH = std::abs(sw * std::sin(radians)) + std::abs(sh * std::cos(radians));
        float horizontalFactor = CompressionFactor(layer.horizontalCompression);
        float verticalFactor = CompressionFactor(layer.verticalCompression);
        float renderHorizontal = CompressionRenderFactor(layer.horizontalCompression, rotatedW);
        float renderVertical = CompressionRenderFactor(layer.verticalCompression, rotatedH);
        bool horizontalLine = std::abs(horizontalFactor) <= 0.00001f;
        bool verticalLine = std::abs(verticalFactor) <= 0.00001f;
        ImageContentBounds content = (horizontalLine || verticalLine)
            ? ImageContentBounds{0, 0, (int)layer.img->GetWidth(), (int)layer.img->GetHeight()}
            : GetImageContentBounds(layer.path, layer.img);
        float centerX = screenW / 2.0f + layer.offsetX * horizontalFactor;
        float centerY = screenH / 2.0f + layer.offsetY * verticalFactor;
        float localX[2] = {
            (content.left - layer.img->GetWidth() / 2.0f) * layer.scale,
            (content.right - layer.img->GetWidth() / 2.0f) * layer.scale
        };
        float localY[2] = {
            (content.top - layer.img->GetHeight() / 2.0f) * layer.scale,
            (content.bottom - layer.img->GetHeight() / 2.0f) * layer.scale
        };
        float cosine = std::cos(radians);
        float sine = std::sin(radians);
        for (float x : localX) {
            for (float y : localY) {
                float rotatedX = x * cosine - y * sine;
                float rotatedY = x * sine + y * cosine;
                float transformedX = centerX + rotatedX * renderHorizontal;
                float transformedY = centerY + rotatedY * renderVertical;
                minX = std::min(minX, (int)std::floor(transformedX) - 3);
                minY = std::min(minY, (int)std::floor(transformedY) - 3);
                maxX = std::max(maxX, (int)std::ceil(transformedX) + 3);
                maxY = std::max(maxY, (int)std::ceil(transformedY) + 3);
            }
        }
    }
    if (!hasVisibleLayer) {
        minX = screenW / 2;
        minY = screenH / 2;
        maxX = minX + 1;
        maxY = minY + 1;
    } else {
        minX = std::max(0, minX);
        minY = std::max(0, minY);
        maxX = std::min(screenW, maxX);
        maxY = std::min(screenH, maxY);
        if (maxX <= minX || maxY <= minY) {
            minX = screenW / 2;
            minY = screenH / 2;
            maxX = minX + 1;
            maxY = minY + 1;
        }
    }
    int bw = std::max(1, maxX - minX);
    int bh = std::max(1, maxY - minY);

    std::lock_guard<std::mutex> surfaceLock(g_crosshairSurfaceMutex);
    if (!EnsureCrosshairSurface(bw, bh)) return;
    unsigned char* pixels = static_cast<unsigned char*>(g_crosshairSurfaceBits);
    size_t stride = (size_t)g_crosshairSurfaceWidth * 4;
    for (int y = 0; y < bh; ++y) memset(pixels + y * stride, 0, (size_t)bw * 4);

    {
        Graphics g(g_crosshairSurfaceDC);
        g.SetClip(Rect(0, 0, bw, bh));
        g.SetSmoothingMode(interactive ? SmoothingModeHighSpeed : SmoothingModeHighQuality);
        g.SetInterpolationMode(interactive ? InterpolationModeBilinear : InterpolationModeHighQualityBicubic);
        g.SetPixelOffsetMode(interactive ? PixelOffsetModeHighSpeed : PixelOffsetModeHighQuality);

        int cx = screenW / 2 - minX;
        int cy = screenH / 2 - minY;
        for (int idx : order) {
            if (idx < 0 || idx >= (int)layers.size()) continue;
            const CrosshairLayer& L = layers[idx];
            if (!L.visible || !L.img) continue;

            int iw = L.img->GetWidth();
            int ih = L.img->GetHeight();
            int sw = (int)(iw * L.scale);
            int sh = (int)(ih * L.scale);
            if (sw < 1) sw = 1;
            if (sh < 1) sh = 1;
            float radians = L.rotation * 3.1415926535f / 180.0f;
            float rotatedW = std::abs(sw * std::cos(radians)) + std::abs(sh * std::sin(radians));
            float rotatedH = std::abs(sw * std::sin(radians)) + std::abs(sh * std::cos(radians));
            float horizontalFactor = CompressionFactor(L.horizontalCompression);
            float verticalFactor = CompressionFactor(L.verticalCompression);
            float renderHorizontal = CompressionRenderFactor(L.horizontalCompression, rotatedW);
            float renderVertical = CompressionRenderFactor(L.verticalCompression, rotatedH);
            bool horizontalLine = std::abs(horizontalFactor) <= 0.00001f;
            bool verticalLine = std::abs(verticalFactor) <= 0.00001f;
            Image* drawImage = L.img;
            bool usingInteractiveProxy = false;
            if (horizontalLine || verticalLine) {
                Image* projectionSource = GetPreviewImage(L.path, L.img);
                Bitmap* projection = GetCompressionProjectionImage(
                    L.path, projectionSource, horizontalLine, verticalLine);
                if (projection) drawImage = projection;
            } else if (interactive) {
                drawImage = GetInteractiveImage(L.path, L.img);
                usingInteractiveProxy = drawImage != L.img;
            }
            ImageContentBounds content = GetImageContentBounds(L.path, L.img);

            // 透明度：用 ColorMatrix 缩放 alpha 通道（不影响原图像素）
            ColorMatrix cm;
            memset(&cm, 0, sizeof(ColorMatrix));
            cm.m[0][0] = cm.m[1][1] = cm.m[2][2] = 1.0f;
            cm.m[3][3] = (float)L.opacity / 100.0f;
            cm.m[4][4] = 1.0f;
            ImageAttributes attr;
            attr.SetColorMatrix(&cm);

            Matrix transform;
            if (L.rotation != 0.0f) transform.Rotate(L.rotation, MatrixOrderAppend);
            transform.Scale(renderHorizontal, renderVertical, MatrixOrderAppend);
            transform.Translate(cx + L.offsetX * horizontalFactor,
                cy + L.offsetY * verticalFactor, MatrixOrderAppend);
            g.SetTransform(&transform);

            RectF destination;
            RectF source;
            if (horizontalLine || verticalLine) {
                destination = RectF(-iw * L.scale / 2.0f, -ih * L.scale / 2.0f,
                    iw * L.scale, ih * L.scale);
                source = RectF(0, 0, (REAL)drawImage->GetWidth(), (REAL)drawImage->GetHeight());
            } else {
                destination = RectF(
                    (content.left - iw / 2.0f) * L.scale,
                    (content.top - ih / 2.0f) * L.scale,
                    (content.right - content.left) * L.scale,
                    (content.bottom - content.top) * L.scale);
                source = usingInteractiveProxy
                    ? RectF(0, 0, (REAL)drawImage->GetWidth(), (REAL)drawImage->GetHeight())
                    : RectF((REAL)content.left, (REAL)content.top,
                        (REAL)(content.right - content.left), (REAL)(content.bottom - content.top));
            }
            if (!L.tintable) {
                g.DrawImage(drawImage, destination, source, UnitPixel, &attr);
            } else {
                DrawColoredImageRegion(g, drawImage, destination, source,
                    L.tintColor, (float)L.opacity / 100.0f);
            }
            g.ResetTransform();
        }
    }

    POINT ptDst = { minX, minY };
    SIZE size = { bw, bh };
    POINT ptSrc = { 0, 0 };
    BLENDFUNCTION bf = { AC_SRC_OVER, 0, 255, AC_SRC_ALPHA };
    if (!g_calibrationActive && g_bVisible) {
        UpdateLayeredWindow(g_hwndCrosshair, nullptr, &ptDst, &size,
            g_crosshairSurfaceDC, &ptSrc, 0, &bf, ULW_ALPHA);
    }
    g_crosshairSurfaceContentWidth = bw;
    g_crosshairSurfaceContentHeight = bh;
    g_crosshairSurfaceScreenX = minX;
    g_crosshairSurfaceScreenY = minY;

    if (!interactive) {
        g_singleLayerSurfaceValid = (visibleLayerCount == 1 && visibleLayerIndex >= 0);
        if (g_singleLayerSurfaceValid) {
            g_surfaceOffsetX = layers[visibleLayerIndex].offsetX;
            g_surfaceOffsetY = layers[visibleLayerIndex].offsetY;
        }
    }

    if (!g_calibrationActive && g_centerDotVisible && g_hwndCenterDot) {
        SetWindowPos(g_hwndCenterDot, HWND_TOPMOST, 0, 0, 0, 0,
            SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE | SWP_SHOWWINDOW);
    }
}

bool TryMoveSingleLayerSurface() {
    if (g_calibrationActive || !g_singleLayerSurfaceValid || !g_hwndCrosshair || !g_bVisible) return false;
    int visibleIndex = -1;
    int visibleCount = 0;
    for (int i = 0; i < (int)g_layers.size(); ++i) {
        if (g_layers[i].visible && g_layers[i].img) { visibleIndex = i; visibleCount++; }
    }
    if (visibleCount != 1 || visibleIndex < 0) {
        g_singleLayerSurfaceValid = false;
        return false;
    }
    int rawDeltaX = g_layers[visibleIndex].offsetX - g_surfaceOffsetX;
    int rawDeltaY = g_layers[visibleIndex].offsetY - g_surfaceOffsetY;
    int deltaX = (int)std::round(rawDeltaX * CompressionFactor(g_layers[visibleIndex].horizontalCompression));
    int deltaY = (int)std::round(rawDeltaY * CompressionFactor(g_layers[visibleIndex].verticalCompression));
    RECT windowRect;
    if (!GetWindowRect(g_hwndCrosshair, &windowRect)) return false;
    SetWindowPos(g_hwndCrosshair, HWND_TOPMOST, windowRect.left + deltaX, windowRect.top + deltaY,
        0, 0, SWP_NOSIZE | SWP_NOACTIVATE | SWP_SHOWWINDOW);
    g_surfaceOffsetX += deltaX;
    g_surfaceOffsetY += deltaY;
    if (g_centerDotVisible && g_hwndCenterDot) {
        SetWindowPos(g_hwndCenterDot, HWND_TOPMOST, 0, 0, 0, 0,
            SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE | SWP_SHOWWINDOW);
    }
    return true;
}

// 窗口居中（同时应用偏移并重新渲染）
void CenterWindow(HWND hwnd) {
    RenderCrosshair();
}

// ===== Responsive main editor =====
struct MainLayout {
    RECT content;
    RECT preview;
    RECT parameterPanel;
    RECT previewSplitter;
    RECT visibilityToggle;
    RECT centerDotToggle;
    RECT blend[2];
    RECT layerArea;
    RECT colorPicker;
    int colorX = 0;
    int colorY = 0;
    int rowY[8] = {};
    int labelX = 0;
    int trackX = 0;
    int trackW = 0;
    int minusX = 0;
    int editX = 0;
    int plusX = 0;
    int resetX = 0;
};

static bool PtIn(const RECT& rect, int x, int y) {
    return x >= rect.left && x < rect.right && y >= rect.top && y < rect.bottom;
}

MainLayout GetMainLayout(HWND hwnd) {
    UI::ShellLayout shell = UI::GetShellLayout(hwnd);
    int width = shell.content.right - shell.content.left;
    int height = shell.content.bottom - shell.content.top;
    int maxPreviewWidth = std::max(280, width - 18 - 460);
    int leftW = std::max(260, std::min(g_embeddedPreviewWidth, maxPreviewWidth));
    int rightX = shell.content.left + leftW + 18;
    int rightEdge = shell.content.right;

    MainLayout layout;
    layout.content = shell.content;
    layout.visibilityToggle = { shell.header.right - 194, 22, shell.header.right - 140, 50 };
    layout.centerDotToggle = { shell.header.right - 74, 22, shell.header.right - 20, 50 };
    int previewBottom = shell.content.bottom - 226;
    layout.preview = { shell.content.left, shell.content.top, shell.content.left + leftW,
        std::max((int)shell.content.top + 240, previewBottom) };
    layout.previewSplitter = {layout.preview.right + 5, shell.content.top,
        layout.preview.right + 13, shell.content.bottom};
    layout.layerArea = { shell.content.left, layout.preview.bottom + 38,
        shell.content.left + leftW, layout.preview.bottom + 112 };
    layout.blend[0] = { shell.content.left, layout.layerArea.bottom + 36,
        shell.content.left + (leftW - 10) / 2, layout.layerArea.bottom + 70 };
    layout.blend[1] = { layout.blend[0].right + 10, layout.blend[0].top,
        shell.content.left + leftW, layout.blend[0].bottom };

    layout.colorX = rightX + 100;
    layout.colorY = shell.content.top + 8;
    int pickerLeft = layout.colorX + (int)g_colors.size() * (COLOR_SWATCH_SIZE + COLOR_SWATCH_GAP) + 4;
    layout.colorPicker = {pickerLeft, layout.colorY - 3, pickerLeft + COLOR_PICKER_WIDTH,
        layout.colorY + COLOR_SWATCH_SIZE + 3};
    layout.labelX = rightX + 14;
    layout.parameterPanel = { rightX, shell.content.top + 52, rightEdge, shell.content.top + 376 };
    for (int i = 0; i < 8; ++i) layout.rowY[i] = shell.content.top + 73 + i * 39;
    layout.minusX = rightEdge - 210;
    layout.editX = rightEdge - 174;
    layout.plusX = rightEdge - 106;
    layout.resetX = rightEdge - 66;
    layout.trackX = rightX + 120;
    layout.trackW = std::max(120, layout.minusX - 16 - layout.trackX);
    return layout;
}

void LayoutMainEditControls(HWND hwnd) {
    MainLayout layout = GetMainLayout(hwnd);
    HWND edits[8] = { g_hEditScale, g_hEditOffsetX, g_hEditOffsetY, g_hEditRotation,
        g_hEditHorizontalCompression, g_hEditVerticalCompression, g_hEditOpacity, g_hEditLayer };
    for (int i = 0; i < 8; ++i) {
        if (!edits[i]) continue;
        ShowWindow(edits[i], g_activePanel == UI::PanelId::Editor ? SW_SHOW : SW_HIDE);
        if (g_activePanel == UI::PanelId::Editor) {
            MoveWindow(edits[i], layout.editX, layout.rowY[i] - 11, 58, 22, FALSE);
        }
    }
    if (g_hEditPresetName) {
        if (g_activePanel == UI::PanelId::Presets) {
            UI::ShellLayout shell = UI::GetShellLayout(hwnd);
            MoveWindow(g_hEditPresetName, shell.content.left, shell.content.top + 48,
                std::max(180L, shell.content.right - shell.content.left), 28, FALSE);
            ShowWindow(g_hEditPresetName, SW_SHOW);
        } else {
            ShowWindow(g_hEditPresetName, SW_HIDE);
        }
    }
}

static void RefreshVisibleEditControls() {
    HWND edits[] = {g_hEditScale, g_hEditOffsetX, g_hEditOffsetY, g_hEditRotation,
        g_hEditHorizontalCompression, g_hEditVerticalCompression, g_hEditOpacity,
        g_hEditLayer, g_hEditPresetName};
    for (HWND edit : edits) {
        if (!edit || !IsWindowVisible(edit)) continue;
        RedrawWindow(edit, nullptr, nullptr,
            RDW_INVALIDATE | RDW_ERASE | RDW_FRAME | RDW_UPDATENOW);
    }
}

void DrawPixelAccurateCanvas(Graphics& graphics, const RECT& viewport, bool drawSurface = true) {
    int width = viewport.right - viewport.left;
    int height = viewport.bottom - viewport.top;
    if (width < 1 || height < 1) return;

    SolidBrush canvas(Color(255, 14, 17, 19));
    graphics.FillRectangle(&canvas, viewport.left, viewport.top, width, height);
    GraphicsState clipState = graphics.Save();
    graphics.SetClip(Rect(viewport.left, viewport.top, width, height));

    const int screenW = GetSystemMetrics(SM_CXSCREEN);
    const int screenH = GetSystemMetrics(SM_CYSCREEN);
    const int viewCenterX = viewport.left + width / 2;
    const int viewCenterY = viewport.top + height / 2;
    const int screenOriginX = viewCenterX - screenW / 2;
    const int screenOriginY = viewCenterY - screenH / 2;

    Pen fineGrid(Color(255, 31, 36, 39), 1.0f);
    int firstScreenX = std::max(0, screenW / 2 - width / 2);
    firstScreenX -= firstScreenX % 100;
    for (int sx = firstScreenX; sx <= screenW && screenOriginX + sx < viewport.right; sx += 100) {
        int x = screenOriginX + sx;
        if (x >= viewport.left) graphics.DrawLine(&fineGrid, x, viewport.top, x, viewport.bottom);
    }
    int firstScreenY = std::max(0, screenH / 2 - height / 2);
    firstScreenY -= firstScreenY % 100;
    for (int sy = firstScreenY; sy <= screenH && screenOriginY + sy < viewport.bottom; sy += 100) {
        int y = screenOriginY + sy;
        if (y >= viewport.top) graphics.DrawLine(&fineGrid, viewport.left, y, viewport.right, y);
    }

    Pen screenBorder(Color(255, 74, 82, 86), 1.0f);
    graphics.DrawRectangle(&screenBorder, screenOriginX, screenOriginY, screenW - 1, screenH - 1);
    Pen axis(Color(255, 58, 66, 70), 1.0f);
    graphics.DrawLine(&axis, viewCenterX, viewport.top, viewCenterX, viewport.bottom);
    graphics.DrawLine(&axis, viewport.left, viewCenterY, viewport.right, viewCenterY);

    if (drawSurface && (g_bVisible || g_calibrationActive) && g_hwndCrosshair) {
        std::unique_lock<std::mutex> surfaceLock(g_crosshairSurfaceMutex, std::try_to_lock);
        if (surfaceLock.owns_lock() && g_crosshairSurfaceDC &&
            g_crosshairSurfaceContentWidth > 0 && g_crosshairSurfaceContentHeight > 0) {
            int destinationX = screenOriginX + g_crosshairSurfaceScreenX;
            int destinationY = screenOriginY + g_crosshairSurfaceScreenY;
            graphics.Flush(FlushIntentionSync);
            HDC target = graphics.GetHDC();
            int savedDC = SaveDC(target);
            IntersectClipRect(target, viewport.left, viewport.top, viewport.right, viewport.bottom);
            BLENDFUNCTION blend = {AC_SRC_OVER, 0, 255, AC_SRC_ALPHA};
            AlphaBlend(target, destinationX, destinationY,
                g_crosshairSurfaceContentWidth, g_crosshairSurfaceContentHeight,
                g_crosshairSurfaceDC, 0, 0,
                g_crosshairSurfaceContentWidth, g_crosshairSurfaceContentHeight, blend);
            RestoreDC(target, savedDC);
            graphics.ReleaseHDC(target);
        }
    }

    if (drawSurface && g_centerDotVisible) {
        SolidBrush halo(Color(150, 45, 0, 0));
        SolidBrush red(Color(255, 255, 32, 32));
        graphics.FillEllipse(&halo, RectF((REAL)viewCenterX - 3.5f, (REAL)viewCenterY - 3.5f, 7.0f, 7.0f));
        graphics.FillEllipse(&red, RectF((REAL)viewCenterX - 2.5f, (REAL)viewCenterY - 2.5f, 5.0f, 5.0f));
    }
    graphics.Restore(clipState);
}

void DrawPreviewPanel(Graphics& graphics, const RECT& bounds, bool drawLayers = true) {
    int x = bounds.left, y = bounds.top;
    int w = bounds.right - bounds.left, h = bounds.bottom - bounds.top;
    GraphicsPath panel;
    UI::RoundedRect(panel, (float)x, (float)y, (float)w, (float)h, (float)UI::RADIUS);
    SolidBrush panelBrush(UI::SURFACE);
    Pen border(UI::BORDER, 1.0f);
    graphics.FillPath(&panelBrush, &panel);
    graphics.DrawPath(&border, &panel);
    Font label(UI::FONT, 9, FontStyleBold);
    SolidBrush muted(UI::TEXT_MUTED);
    graphics.DrawString(L"实时预览", -1, &label, PointF((float)(x + 14), (float)(y + 12)), &muted);
    std::wstring status = L"1:1 中心裁切";
    Font statusFont(UI::FONT, 8, FontStyleRegular);
    StringFormat right; right.SetAlignment(StringAlignmentFar);
    RectF statusRect((REAL)x + 90, (REAL)y + 11, (REAL)w - 104, 20.0f);
    graphics.DrawString(status.c_str(), -1, &statusFont, statusRect, &right, &muted);
    RECT canvas = {x + 8, y + 38, bounds.right - 8, bounds.bottom - 8};
    DrawPixelAccurateCanvas(graphics, canvas, drawLayers);
}

void DrawCommandButton(Graphics& graphics, const RECT& rect, const wchar_t* label, bool accent = false) {
    GraphicsPath path;
    UI::RoundedRect(path, (float)rect.left, (float)rect.top, (float)(rect.right - rect.left),
        (float)(rect.bottom - rect.top), (float)UI::RADIUS);
    SolidBrush background(accent ? UI::ACCENT : UI::SURFACE_ALT);
    Pen border(accent ? UI::ACCENT : UI::BORDER, 1.0f);
    graphics.FillPath(&background, &path);
    graphics.DrawPath(&border, &path);
    Font font(UI::FONT, 9, FontStyleBold);
    SolidBrush textBrush(accent ? Color(255, 8, 32, 24) : UI::TEXT);
    StringFormat format; format.SetAlignment(StringAlignmentCenter); format.SetLineAlignment(StringAlignmentCenter);
    RectF textRect((float)rect.left, (float)rect.top, (float)(rect.right - rect.left), (float)(rect.bottom - rect.top));
    graphics.DrawString(label, -1, &font, textRect, &format, &textBrush);
}

void DrawIconCommandButton(Graphics& graphics, const RECT& rect, UI::IconId icon,
    const wchar_t* label = nullptr, bool accent = false, bool danger = false) {
    GraphicsPath path;
    UI::RoundedRect(path, (float)rect.left, (float)rect.top,
        (float)(rect.right - rect.left), (float)(rect.bottom - rect.top), (float)UI::RADIUS);
    Color background = accent ? UI::ACCENT : UI::SURFACE_ALT;
    if (danger) background = Color(UI::IsLightTheme() ? 28 : 42, UI::DANGER.GetR(), UI::DANGER.GetG(), UI::DANGER.GetB());
    SolidBrush fill(background);
    Pen border(accent ? UI::ACCENT : danger ? UI::DANGER : UI::BORDER, 1.0f);
    graphics.FillPath(&fill, &path);
    graphics.DrawPath(&border, &path);
    Color foreground = accent ? Color(255, 6, 31, 26) : danger ? UI::DANGER : UI::TEXT;
    RECT iconRect = rect;
    if (label && label[0]) {
        iconRect.right = std::min(rect.right, rect.left + 38);
        Font font(UI::FONT, 9, FontStyleBold);
        SolidBrush textBrush(foreground);
        StringFormat format;
        format.SetLineAlignment(StringAlignmentCenter);
        RectF textRect((REAL)rect.left + 36, (REAL)rect.top,
            (REAL)(rect.right - rect.left - 42), (REAL)(rect.bottom - rect.top));
        graphics.DrawString(label, -1, &font, textRect, &format, &textBrush);
    }
    UI::DrawIcon(graphics, icon, iconRect, foreground, 1.7f);
}

const wchar_t* ParameterLabel(int row) {
    static const wchar_t* labels[8] = {L"大小", L"水平偏移", L"垂直偏移", L"旋转",
        L"水平压缩", L"垂直压缩", L"透明度", L"层级"};
    return row >= 0 && row < 8 ? labels[row] : L"";
}

float ParameterFill(int row) {
    if (row == 0) return (g_crosshairScale - SCALE_MIN) / (SCALE_MAX - SCALE_MIN);
    if (row == 1) return (float)(g_offsetX - OFFSET_MIN) / (OFFSET_MAX - OFFSET_MIN);
    if (row == 2) return (float)(g_offsetY - OFFSET_MIN) / (OFFSET_MAX - OFFSET_MIN);
    if (row == 3) return (g_crosshairRotation - ROT_MIN) / (ROT_MAX - ROT_MIN);
    if (row == 4) return (g_horizontalCompression - COMPRESSION_MIN) / (COMPRESSION_MAX - COMPRESSION_MIN);
    if (row == 5) return (g_verticalCompression - COMPRESSION_MIN) / (COMPRESSION_MAX - COMPRESSION_MIN);
    if (row == 6) return (float)g_crosshairOpacity / 100.0f;
    return (float)g_crosshairLayer / 99.0f;
}

void DrawFastParameterRow(Graphics& graphics, const MainLayout& layout, int row, bool clearRow) {
    if (row < 0 || row >= 8) return;
    if (clearRow) {
        SolidBrush surface(UI::SURFACE);
        graphics.FillRectangle(&surface, layout.parameterPanel.left + 1, layout.rowY[row] - 18,
            layout.parameterPanel.right - layout.parameterPanel.left - 2, 36);
    }
    Font rowFont(UI::FONT, 10, FontStyleBold);
    SolidBrush label(row == 7 && g_blendMode != BLEND_LAYER ? UI::TEXT_MUTED : UI::TEXT);
    graphics.DrawString(ParameterLabel(row), -1, &rowFont,
        PointF((float)layout.labelX, (float)(layout.rowY[row] - 9)), &label);
    DrawSliderControl(graphics, layout.trackX, layout.rowY[row] - 2,
        layout.trackW, ParameterFill(row));
    RECT minus = {layout.minusX, layout.rowY[row] - 12, layout.minusX + 24, layout.rowY[row] + 12};
    RECT plus = {layout.plusX, layout.rowY[row] - 12, layout.plusX + 24, layout.rowY[row] + 12};
    DrawIconCommandButton(graphics, minus, UI::IconId::Remove);
    DrawIconCommandButton(graphics, plus, UI::IconId::Add);
    if (row == 0 || row == 2 || row == 3 || row == 4 || row == 5) {
        RECT reset = {layout.resetX - 5, layout.rowY[row] - 12,
            layout.resetX + 20, layout.rowY[row] + 12};
        UI::DrawIcon(graphics, UI::IconId::Reset, reset, UI::TEXT_MUTED, 1.4f);
    }
}

void DrawFastParameterPanel(Graphics& graphics, const MainLayout& layout) {
    SolidBrush clear(UI::BG);
    graphics.FillRectangle(&clear, (INT)layout.parameterPanel.left - 2, (INT)layout.parameterPanel.top - 2,
        (INT)(layout.parameterPanel.right - layout.parameterPanel.left + 4),
        (INT)(layout.parameterPanel.bottom - layout.parameterPanel.top + 4));
    GraphicsPath path;
    UI::RoundedRect(path, (float)layout.parameterPanel.left, (float)layout.parameterPanel.top,
        (float)(layout.parameterPanel.right-layout.parameterPanel.left),
        (float)(layout.parameterPanel.bottom-layout.parameterPanel.top), 6);
    SolidBrush panel(UI::SURFACE); Pen border(UI::BORDER, 1.0f);
    graphics.FillPath(&panel, &path); graphics.DrawPath(&border, &path);
    for (int row = 0; row < 8; ++row) DrawFastParameterRow(graphics, layout, row, false);
}

void DrawModernMain(Graphics& graphics, HWND hwnd) {
    RECT client; GetClientRect(hwnd, &client);
    MainLayout layout = GetMainLayout(hwnd);
    UI::ShellLayout shell = UI::GetShellLayout(hwnd);
    UI::DrawWindowBackground(graphics, client);
    SolidBrush header(UI::ChromeColor(UI::TOPBAR)); graphics.FillRectangle(&header, (INT)shell.header.left, (INT)shell.header.top,
        (INT)(shell.header.right - shell.header.left), (INT)(shell.header.bottom - shell.header.top));
    Pen divider(UI::BORDER, 1.0f); graphics.DrawLine(&divider, (INT)shell.header.left,
        (INT)shell.header.bottom - 1, (INT)shell.header.right, (INT)shell.header.bottom - 1);
    UI::DrawSidebar(graphics, shell, g_activePanel);
    Font title(UI::FONT, 16, FontStyleBold); SolidBrush text(UI::TEXT);
    graphics.DrawString(UI::PanelTitle(UI::PanelId::Editor), -1, &title,
        PointF((REAL)shell.header.left + 22, 17), &text);
    Font sub(UI::FONT, 8, FontStyleRegular); SolidBrush muted(UI::TEXT_MUTED);
    graphics.DrawString(L"屏幕显示", -1, &sub,
        PointF((REAL)layout.visibilityToggle.left - 72, 29), &muted);
    graphics.DrawString(L"中心点", -1, &sub,
        PointF((REAL)layout.centerDotToggle.left - 54, 29), &muted);

    GraphicsPath toggle; int tw = layout.visibilityToggle.right - layout.visibilityToggle.left;
    int th = layout.visibilityToggle.bottom - layout.visibilityToggle.top;
    toggle.AddArc(layout.visibilityToggle.left, layout.visibilityToggle.top, th, th, 90, 180);
    toggle.AddArc(layout.visibilityToggle.right - th, layout.visibilityToggle.top, th, th, 270, 180);
    toggle.CloseFigure(); SolidBrush toggleBg(g_bVisible ? UI::ACCENT : UI::SURFACE_ALT);
    graphics.FillPath(&toggleBg, &toggle);
    int knobX = g_bVisible ? layout.visibilityToggle.right - th + 4 : layout.visibilityToggle.left + 4;
    SolidBrush knob(UI::TEXT); graphics.FillEllipse(&knob, knobX, layout.visibilityToggle.top + 4, th - 8, th - 8);

    GraphicsPath dotToggle;
    int dotTw = layout.centerDotToggle.right - layout.centerDotToggle.left;
    int dotTh = layout.centerDotToggle.bottom - layout.centerDotToggle.top;
    dotToggle.AddArc(layout.centerDotToggle.left, layout.centerDotToggle.top, dotTh, dotTh, 90, 180);
    dotToggle.AddArc(layout.centerDotToggle.right - dotTh, layout.centerDotToggle.top, dotTh, dotTh, 270, 180);
    dotToggle.CloseFigure();
    SolidBrush dotToggleBg(g_centerDotVisible ? Color(255, 230, 62, 62) : UI::SURFACE_ALT);
    graphics.FillPath(&dotToggleBg, &dotToggle);
    int dotKnobX = g_centerDotVisible ? layout.centerDotToggle.right - dotTh + 4 : layout.centerDotToggle.left + 4;
    graphics.FillEllipse(&knob, dotKnobX, layout.centerDotToggle.top + 4, dotTh - 8, dotTh - 8);

    DrawPreviewPanel(graphics, layout.preview, !g_bPixelPreviewVisible);
    SolidBrush splitter(g_draggingPreviewSplitter ? UI::ACCENT : UI::BORDER);
    int splitterX = (layout.previewSplitter.left + layout.previewSplitter.right) / 2;
    graphics.FillRectangle(&splitter, splitterX - 1, layout.previewSplitter.top,
        2, layout.previewSplitter.bottom - layout.previewSplitter.top);
    UI::SectionLabel(graphics, L"图层", nullptr, layout.layerArea.left, layout.layerArea.top - 25);
    int layerX = layout.layerArea.left;
    for (int i = 0; i < (int)g_layers.size(); ++i) {
        RECT card = { layerX, layout.layerArea.top, layerX + 60, layout.layerArea.bottom };
        if (card.right > layout.layerArea.right - 46) break;
        GraphicsPath p; UI::RoundedRect(p, (float)card.left, (float)card.top, 60, (float)(card.bottom-card.top), 5);
        SolidBrush bg(i == g_selectedLayer ? UI::SURFACE_ALT : UI::SURFACE);
        Pen bp(i == g_selectedLayer ? UI::ACCENT : UI::BORDER, i == g_selectedLayer ? 1.5f : 1.0f);
        graphics.FillPath(&bg, &p); graphics.DrawPath(&bp, &p);
        CrosshairLayer& layer = g_layers[i];
        if (layer.img) {
            Image* previewImage=GetPreviewImage(layer.path,layer.img);if(!previewImage){layerX+=66;continue;}
            int iw=previewImage->GetWidth(), ih=previewImage->GetHeight(); float s=std::min(38.0f/iw, 34.0f/ih);
            int dw=std::max(1,(int)(iw*s)), dh=std::max(1,(int)(ih*s)); int dx=card.left+(60-dw)/2, dy=card.top+20+(34-dh)/2;
            if (!layer.tintable) graphics.DrawImage(previewImage,dx,dy,dw,dh); else DrawColoredImage(graphics,previewImage,dx,dy,dw,dh,layer.tintColor);
        }
        Font small(UI::FONT, 7, FontStyleBold); SolidBrush state(layer.visible?UI::ACCENT:UI::TEXT_MUTED);
        graphics.DrawString(layer.visible?L"ON":L"OFF",-1,&small,PointF((float)(card.left+5),(float)(card.top+3)),&state);
        RECT deleteRect = {card.right - 29, card.top + 1, card.right - 2, card.top + 28};
        UI::DrawIcon(graphics, UI::IconId::Delete, deleteRect, UI::TEXT_MUTED, 1.7f);
        layerX += 66;
    }
    RECT add = { layout.layerArea.right - 40, layout.layerArea.top + 20, layout.layerArea.right, layout.layerArea.top + 60 };
    DrawIconCommandButton(graphics, add, UI::IconId::Add);

    UI::SectionLabel(graphics, L"叠加方式", nullptr, layout.blend[0].left, layout.blend[0].top - 25);
    DrawCommandButton(graphics, layout.blend[0], L"自然融合", g_blendMode == BLEND_NATURAL);
    DrawCommandButton(graphics, layout.blend[1], L"层级覆盖", g_blendMode == BLEND_LAYER);

    int rightX = layout.parameterPanel.left;
    UI::SectionLabel(graphics, L"颜色", nullptr, rightX, layout.content.top + 10);
    for (int i=0;i<(int)g_colors.size();++i) {
        int x=layout.colorX+i*(COLOR_SWATCH_SIZE+COLOR_SWATCH_GAP); SolidBrush cb(g_colors[i].color);
        graphics.FillEllipse(&cb,x,layout.colorY,COLOR_SWATCH_SIZE,COLOR_SWATCH_SIZE);
        Pen cp(i==g_currentColorIndex?UI::ACCENT:UI::BORDER,i==g_currentColorIndex?2.0f:1.0f);
        graphics.DrawEllipse(&cp,x-1,layout.colorY-1,COLOR_SWATCH_SIZE+2,COLOR_SWATCH_SIZE+2);
    }
    GraphicsPath pickerPath;
    UI::RoundedRect(pickerPath, (float)layout.colorPicker.left, (float)layout.colorPicker.top,
        (float)(layout.colorPicker.right - layout.colorPicker.left),
        (float)(layout.colorPicker.bottom - layout.colorPicker.top), 5.0f);
    SolidBrush pickerFill(UI::SURFACE_ALT);
    Pen pickerBorder(g_currentColorIndex < 0 ? UI::ACCENT : UI::BORDER,
        g_currentColorIndex < 0 ? 1.5f : 1.0f);
    graphics.FillPath(&pickerFill, &pickerPath);
    graphics.DrawPath(&pickerBorder, &pickerPath);
    RECT paletteIcon = {layout.colorPicker.left + 3, layout.colorPicker.top + 2,
        layout.colorPicker.left + 27, layout.colorPicker.bottom - 2};
    UI::DrawIcon(graphics, UI::IconId::Palette, paletteIcon, UI::TEXT, 1.45f);
    SolidBrush currentColor(g_currentCrosshairColor);
    Pen currentColorBorder(UI::BORDER, 1.0f);
    graphics.FillEllipse(&currentColor, layout.colorPicker.right - 15, layout.colorPicker.top + 9, 8, 8);
    graphics.DrawEllipse(&currentColorBorder, layout.colorPicker.right - 15, layout.colorPicker.top + 9, 8, 8);
    UI::SectionLabel(graphics, L"参数", nullptr, rightX, layout.content.top + 29);
    DrawFastParameterPanel(graphics, layout);
}

void UpdateInteractiveEditControl(int row) {
    HWND edits[8] = {g_hEditScale, g_hEditOffsetX, g_hEditOffsetY, g_hEditRotation,
        g_hEditHorizontalCompression, g_hEditVerticalCompression, g_hEditOpacity, g_hEditLayer};
    if (row < 0 || row >= 8 || !edits[row]) return;
    wchar_t value[32] = {};
    if (row == 0) swprintf(value, 32, L"%.1f", g_crosshairScale * 100.0f);
    else if (row == 1) swprintf(value, 32, L"%+d", g_offsetX);
    else if (row == 2) swprintf(value, 32, L"%+d", g_offsetY);
    else if (row == 3) swprintf(value, 32, L"%.1f", g_crosshairRotation);
    else if (row == 4) swprintf(value, 32, L"%.1f", g_horizontalCompression);
    else if (row == 5) swprintf(value, 32, L"%.1f", g_verticalCompression);
    else if (row == 6) swprintf(value, 32, L"%d", g_crosshairOpacity);
    else swprintf(value, 32, L"%d", g_crosshairLayer);
    g_bUpdatingEdits = true;
    SetWindowText(edits[row], value);
    g_bUpdatingEdits = false;
}

void UpdateInteractiveValue(HWND hwnd, int row, int mouseX, const MainLayout& layout) {
    float value = (float)(mouseX - layout.trackX) / (float)layout.trackW;
    value = std::max(0.0f, std::min(1.0f, value));
    if (row == 0) g_crosshairScale = std::round((SCALE_MIN + value * (SCALE_MAX - SCALE_MIN)) * 1000.0f) / 1000.0f;
    else if (row == 1) g_offsetX = (int)(OFFSET_MIN + value * (OFFSET_MAX - OFFSET_MIN));
    else if (row == 2) g_offsetY = (int)(OFFSET_MIN + value * (OFFSET_MAX - OFFSET_MIN));
    else if (row == 3) g_crosshairRotation = std::round((ROT_MIN + value * (ROT_MAX - ROT_MIN)) * 10.0f) / 10.0f;
    else if (row == 4) g_horizontalCompression = std::round(
        (COMPRESSION_MIN + value * (COMPRESSION_MAX - COMPRESSION_MIN)) * 10.0f) / 10.0f;
    else if (row == 5) g_verticalCompression = std::round(
        (COMPRESSION_MIN + value * (COMPRESSION_MAX - COMPRESSION_MIN)) * 10.0f) / 10.0f;
    else if (row == 6) g_crosshairOpacity = (int)(value * 100.0f);
    else if (row == 7) g_crosshairLayer = (int)(value * 99.0f);
    SyncSelectedLayerFromGlobals();
    UpdateInteractiveEditControl(row);
    RECT rowRect = {layout.parameterPanel.left + 1, layout.rowY[row] - 18,
        layout.parameterPanel.right - 1, layout.rowY[row] + 18};
    RedrawWindow(hwnd, &rowRect, nullptr, RDW_INVALIDATE | RDW_UPDATENOW | RDW_NOERASE);
    if ((row == 1 || row == 2) && TryMoveSingleLayerSurface()) {
        InvalidatePixelPreviews();
    } else {
        RequestInteractiveRender(false);
    }
}

bool HandleParameterEdit(HWND from) {
    if (!from || g_bUpdatingEdits) return false;
    wchar_t buffer[64] = {};
    if (GetWindowText(from, buffer, 64) <= 0) return false;
    if (from == g_hEditScale) ApplyScale((float)_wtof(buffer) / 100.0f);
    else if (from == g_hEditOffsetX) ApplyOffset(_wtoi(buffer), g_offsetY);
    else if (from == g_hEditOffsetY) ApplyOffset(g_offsetX, _wtoi(buffer));
    else if (from == g_hEditRotation) ApplyRotation((float)_wtof(buffer));
    else if (from == g_hEditHorizontalCompression) ApplyHorizontalCompression((float)_wtof(buffer));
    else if (from == g_hEditVerticalCompression) ApplyVerticalCompression((float)_wtof(buffer));
    else if (from == g_hEditOpacity) ApplyOpacity(_wtoi(buffer));
    else if (from == g_hEditLayer) ApplyLayer(_wtoi(buffer));
    else return false;
    return true;
}

void SetMainPanel(UI::PanelId panel) {
    if (g_hotkeyCapture >= 0 && panel != UI::PanelId::Settings) CancelHotkeyCapture();
    if (panel == UI::PanelId::Calibration && !g_calibrationActive) {
        g_calibrationActive = true;
        g_bPixelPreviewVisible = true;
        ShowWindow(g_hwndCrosshair, SW_HIDE);
        ShowWindow(g_hwndCenterDot, SW_HIDE);
        RenderCrosshair(false);
    } else if (panel == UI::PanelId::Editor && g_calibrationActive) {
        CloseCalibrationWindow();
    }
    g_activePanel = panel;
    if (panel == UI::PanelId::Settings) InvalidateSettingsRenderCache();
    if (panel == UI::PanelId::Presets) RefreshPresetManager();
    if (panel == UI::PanelId::Editor) UpdateEditControls();
    if (g_hwndPreview) {
        LayoutMainEditControls(g_hwndPreview);
        InvalidateRect(g_hwndPreview, nullptr, FALSE);
        RefreshVisibleEditControls();
        SetFocus(g_hwndPreview);
    }
}

LRESULT CALLBACK ModernMainWndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    switch (msg) {
        case WM_PAINT: {
            PAINTSTRUCT paint;
            HDC dc = BeginPaint(hwnd, &paint);
            RECT client; GetClientRect(hwnd, &client);
            if (EnsureUIBackBuffer(dc, client.right, client.bottom)) {
                Graphics graphics(g_uiBufferDC);
                graphics.SetSmoothingMode(g_inSizeMove ? SmoothingModeHighSpeed : SmoothingModeHighQuality);
                graphics.SetInterpolationMode(g_inSizeMove ? InterpolationModeBilinear : InterpolationModeHighQualityBicubic);
                graphics.SetTextRenderingHint(TextRenderingHintClearTypeGridFit);
                if (g_activePanel == UI::PanelId::Editor) {
                    MainLayout layout = GetMainLayout(hwnd);
                    bool parameterOnly = paint.rcPaint.left >= layout.parameterPanel.left - 2 &&
                        paint.rcPaint.top >= layout.parameterPanel.top - 2 &&
                        paint.rcPaint.right <= layout.parameterPanel.right + 2 &&
                        paint.rcPaint.bottom <= layout.parameterPanel.bottom + 2;
                    bool previewOnly = paint.rcPaint.left >= layout.preview.left - 2 &&
                        paint.rcPaint.top >= layout.preview.top - 2 &&
                        paint.rcPaint.right <= layout.preview.right + 2 &&
                        paint.rcPaint.bottom <= layout.preview.bottom + 2;
                    int parameterRow = -1;
                    if (parameterOnly && paint.rcPaint.bottom - paint.rcPaint.top <= 42) {
                        int paintCenter = (paint.rcPaint.top + paint.rcPaint.bottom) / 2;
                        for (int row = 0; row < 8; ++row) {
                            if (std::abs(paintCenter - layout.rowY[row]) <= 20) {
                                parameterRow = row;
                                break;
                            }
                        }
                    }
                    if (parameterRow >= 0) DrawFastParameterRow(graphics, layout, parameterRow, true);
                    else if (parameterOnly) DrawFastParameterPanel(graphics, layout);
                    else if (previewOnly) DrawPreviewPanel(graphics, layout.preview, true);
                    else DrawModernMain(graphics, hwnd);
                } else if (g_activePanel == UI::PanelId::Settings) {
                    GraphicsState settingsPaint = graphics.Save();
                    graphics.SetClip(Rect(paint.rcPaint.left, paint.rcPaint.top,
                        paint.rcPaint.right - paint.rcPaint.left,
                        paint.rcPaint.bottom - paint.rcPaint.top), CombineModeReplace);
                    DrawSettingsPanel(graphics, hwnd);
                    graphics.Restore(settingsPaint);
                } else {
                    DrawApplicationShell(graphics, hwnd);
                }
                DrawInteractionFeedback(graphics);
                BitBlt(dc, paint.rcPaint.left, paint.rcPaint.top,
                    paint.rcPaint.right - paint.rcPaint.left, paint.rcPaint.bottom - paint.rcPaint.top,
                    g_uiBufferDC, paint.rcPaint.left, paint.rcPaint.top, SRCCOPY);
            }
            EndPaint(hwnd, &paint);
            return 0;
        }
        case WM_ERASEBKGND:
            return 1;
        case WM_SETCURSOR: {
            POINT point = {};
            GetCursorPos(&point);
            ScreenToClient(hwnd, &point);
            if (g_calibrationFullscreen && g_activePanel == UI::PanelId::Calibration) {
                RECT parameterTitle = {g_fullscreenParameterPanel.left, g_fullscreenParameterPanel.top,
                    g_fullscreenParameterPanel.right, g_fullscreenParameterPanel.top + 40};
                RECT layerTitle = {g_fullscreenLayerPanel.left, g_fullscreenLayerPanel.top,
                    g_fullscreenLayerPanel.right, g_fullscreenLayerPanel.top + 40};
                RECT addTitle = {g_fullscreenAddPanel.left, g_fullscreenAddPanel.top,
                    g_fullscreenAddPanel.right, g_fullscreenAddPanel.top + 40};
                if ((g_fullscreenParameterPanelVisible && PtIn(parameterTitle, point.x, point.y)) ||
                    (g_fullscreenLayerPanelVisible && PtIn(layerTitle, point.x, point.y)) ||
                    (g_fullscreenAddPanelVisible && PtIn(addTitle, point.x, point.y))) {
                    SetCursor(LoadCursor(nullptr, IDC_SIZEALL));
                    return TRUE;
                }
            }
            if (g_activePanel == UI::PanelId::Editor &&
                PtIn(GetMainLayout(hwnd).previewSplitter, point.x, point.y)) {
                SetCursor(LoadCursor(nullptr, IDC_SIZEWE));
                return TRUE;
            }
            break;
        }
        case WM_CTLCOLOREDIT: {
            HDC dc = (HDC)wParam;
            SetTextColor(dc, RGB(UI::TEXT.GetR(), UI::TEXT.GetG(), UI::TEXT.GetB()));
            SetBkColor(dc, RGB(UI::SURFACE_ALT.GetR(), UI::SURFACE_ALT.GetG(), UI::SURFACE_ALT.GetB()));
            SetBkMode(dc, OPAQUE);
            if (!g_uiEditBrush) {
                g_uiEditBrush = CreateSolidBrush(RGB(UI::SURFACE_ALT.GetR(),
                    UI::SURFACE_ALT.GetG(), UI::SURFACE_ALT.GetB()));
            }
            return (LRESULT)g_uiEditBrush;
        }
        case WM_SIZE:
            LayoutMainEditControls(hwnd);
            RefreshVisibleEditControls();
            if (g_activePanel == UI::PanelId::Settings) InvalidateSettingsRenderCache();
            if (!g_inSizeMove) InvalidateRect(hwnd, nullptr, FALSE);
            return 0;
        case WM_ENTERSIZEMOVE:
            g_inSizeMove = true;
            return 0;
        case WM_EXITSIZEMOVE:
            g_inSizeMove = false;
            LayoutMainEditControls(hwnd);
            RedrawWindow(hwnd, nullptr, nullptr, RDW_INVALIDATE | RDW_UPDATENOW | RDW_NOERASE);
            RefreshVisibleEditControls();
            UpdateOverlayZOrder();
            return 0;
        case WM_GETMINMAXINFO: {
            MINMAXINFO* info = (MINMAXINFO*)lParam;
            info->ptMinTrackSize.x = 980;
            info->ptMinTrackSize.y = 680;
            return 0;
        }
        case WM_COMMAND: {
            int event = HIWORD(wParam);
            if ((event == EN_CHANGE || event == EN_KILLFOCUS) && !g_bUpdatingEdits) {
                HWND from = (HWND)lParam;
                if (from == g_hEditPresetName) {
                    int length = GetWindowTextLength(from);
                    std::wstring value(length + 1, L'\0');
                    GetWindowText(from, &value[0], length + 1);
                    value.resize(length);
                    g_currentPresetName = value;
                    return 0;
                }
                if (event == EN_KILLFOCUS) {
                    HandleParameterEdit(from);
                    UpdateEditControls();
                }
                return 0;
            }
            return 0;
        }
        case WM_LBUTTONDOWN: {
            int x = GET_X_LPARAM(lParam), y = GET_Y_LPARAM(lParam);
            BeginInteractionFeedback(hwnd, x, y);
            if (g_calibrationFullscreen) {
                SetFocus(hwnd);
                HandleCalibrationMouseDown(hwnd, x, y);
                return 0;
            }
            UI::ShellLayout shell = UI::GetShellLayout(hwnd);
            for (int i = 0; i < 4; ++i) {
                if (PtIn(shell.nav[i], x, y)) {
                    SetMainPanel(static_cast<UI::PanelId>(i));
                    return 0;
                }
            }
            if (PtIn(shell.settings, x, y)) {
                SetMainPanel(UI::PanelId::Settings);
                return 0;
            }
            if (g_activePanel == UI::PanelId::Calibration) {
                HandleCalibrationMouseDown(hwnd, x, y);
                return 0;
            }
            if (g_activePanel == UI::PanelId::Library) {
                if (HandleLibraryCategoryClick(hwnd, x, y)) return 0;
                if (HandleLibraryImportClick(hwnd, x, y)) return 0;
                int index = HitLibraryItem(hwnd, x, y);
                if (index >= 0) {
                    g_selectedLibraryIndex = index;
                    AddLayerFromResource(index);
                    InvalidateRect(hwnd, nullptr, FALSE);
                }
                return 0;
            }
            if (g_activePanel == UI::PanelId::Presets) {
                int listTop = shell.content.top + 94;
                int listBottom = shell.content.bottom - 62;
                if (y >= listTop && y < listBottom) {
                    int index = g_presetManagerScroll + (y - listTop) / 46;
                    if (index >= 0 && index < (int)g_presetManagerItems.size()) {
                        g_presetManagerSelection = index;
                        g_currentPresetName = g_presetManagerItems[index];
                        g_bUpdatingEdits = true;
                        SetWindowText(g_hEditPresetName, g_currentPresetName.c_str());
                        g_bUpdatingEdits = false;
                        InvalidateRect(hwnd, nullptr, FALSE);
                    }
                    return 0;
                }
                int gap = 10;
                int buttonW = (shell.content.right - shell.content.left - gap * 3) / 4;
                int buttonY = shell.content.bottom - 44;
                for (int i = 0; i < 4; ++i) {
                    RECT button = {shell.content.left + i * (buttonW + gap), buttonY,
                        shell.content.left + i * (buttonW + gap) + buttonW, shell.content.bottom};
                    if (!PtIn(button, x, y)) continue;
                    std::wstring name = g_currentPresetName;
                    size_t first = name.find_first_not_of(L" \t\r\n");
                    size_t last = name.find_last_not_of(L" \t\r\n");
                    name = first == std::wstring::npos ? L"" : name.substr(first, last - first + 1);
                    if (i == 0) {
                        if (name.empty()) MessageBox(hwnd, L"请输入预设名称。", L"预设管理", MB_OK | MB_ICONINFORMATION);
                        else { SavePreset(name); g_currentPresetName = name; RefreshPresetManager(); }
                    } else if (i == 1) {
                        std::wstring target = g_presetManagerSelection >= 0
                            ? g_presetManagerItems[g_presetManagerSelection] : name;
                        if (!target.empty() && LoadPreset(target)) {
                            g_currentPresetName = target;
                            UpdateEditControls();
                        }
                    } else if (i == 2) {
                        if (g_presetManagerSelection >= 0 && !name.empty()) {
                            RenamePreset(g_presetManagerItems[g_presetManagerSelection], name);
                            g_currentPresetName = name;
                            RefreshPresetManager();
                        }
                    } else if (g_presetManagerSelection >= 0) {
                        std::wstring target = g_presetManagerItems[g_presetManagerSelection];
                        if (MessageBox(hwnd, (L"删除预设「" + target + L"」？").c_str(),
                            L"确认删除", MB_YESNO | MB_ICONQUESTION) == IDYES) {
                            DeletePreset(target);
                            g_presetManagerSelection = -1;
                            RefreshPresetManager();
                        }
                    }
                    InvalidateRect(hwnd, nullptr, FALSE);
                    return 0;
                }
                return 0;
            }
            if (g_activePanel == UI::PanelId::Settings) {
                HandleSettingsMouseDown(hwnd, x, y);
                return 0;
            }
            MainLayout layout = GetMainLayout(hwnd);
            SetFocus(hwnd);
            if (PtIn(layout.previewSplitter, x, y)) {
                g_draggingPreviewSplitter = true;
                SetCapture(hwnd);
                return 0;
            }
            if (PtIn(layout.visibilityToggle, x, y)) { ToggleVisibility(); InvalidateRect(hwnd,nullptr,FALSE); return 0; }
            if (PtIn(layout.centerDotToggle, x, y)) {
                g_centerDotVisible = !g_centerDotVisible;
                RenderCenterDot();
                SaveConfig();
                InvalidateRect(hwnd, &layout.centerDotToggle, FALSE);
                InvalidatePixelPreviews();
                return 0;
            }

            for(int i=0;i<(int)g_colors.size();++i){ RECT color={layout.colorX+i*(COLOR_SWATCH_SIZE+COLOR_SWATCH_GAP)-3,layout.colorY-3,
                    layout.colorX+i*(COLOR_SWATCH_SIZE+COLOR_SWATCH_GAP)+COLOR_SWATCH_SIZE+3,layout.colorY+COLOR_SWATCH_SIZE+3};
                if(PtIn(color,x,y)){ if(g_selectedLayer>=0&&g_selectedLayer<(int)g_layers.size()&&g_layers[g_selectedLayer].tintable){SelectCurrentCrosshairColor(i, g_colors[i].color);}
                    InvalidateRect(hwnd,nullptr,FALSE);return 0;}}
            if (PtIn(layout.colorPicker, x, y)) {
                ChooseCurrentCrosshairColor(hwnd);
                InvalidateRect(hwnd, nullptr, FALSE);
                return 0;
            }

            for(int i=0;i<2;++i) if(PtIn(layout.blend[i],x,y)){g_blendMode=i;SyncGlobalsFromSelectedLayer();UpdateEditControls();
                RequestInteractiveRender(true);SaveConfig();InvalidateRect(hwnd,nullptr,FALSE);return 0;}

            int layerX=layout.layerArea.left;
            for(int i=0;i<(int)g_layers.size();++i){RECT card={layerX,layout.layerArea.top,layerX+60,layout.layerArea.bottom};
                if(card.right>layout.layerArea.right-46)break;if(PtIn(card,x,y)){if(x>=card.right-29&&y<card.top+29){RemoveLayerAt(i);}
                    else if(y<card.top+22){g_layers[i].visible=!g_layers[i].visible;RequestInteractiveRender(true);SaveConfig();}
                    else{g_selectedLayer=i;SyncGlobalsFromSelectedLayer();UpdateEditControls();RequestInteractiveRender(true);}InvalidateRect(hwnd,nullptr,FALSE);return 0;}layerX+=66;}
            RECT add={layout.layerArea.right-40,layout.layerArea.top+20,layout.layerArea.right,layout.layerArea.top+60};
            if(PtIn(add,x,y)){AddLayerFromResource(g_selectedLibraryIndex);InvalidateRect(hwnd,nullptr,FALSE);return 0;}

            for(int row=0;row<8;++row){
                RECT minus={layout.minusX,layout.rowY[row]-12,layout.minusX+24,layout.rowY[row]+12};
                RECT plus={layout.plusX,layout.rowY[row]-12,layout.plusX+24,layout.rowY[row]+12};
                if(PtIn(minus,x,y)||PtIn(plus,x,y)){int direction=PtIn(plus,x,y)?1:-1;
                    if(row==0)ApplyScale(g_crosshairScale+direction*STEP_SCALE_FINE);else if(row==1)ApplyOffset(g_offsetX+direction,g_offsetY);
                    else if(row==2)ApplyOffset(g_offsetX,g_offsetY+direction);else if(row==3)ApplyRotation(g_crosshairRotation+direction*STEP_ROT_FINE);
                    else if(row==4)ApplyHorizontalCompression(g_horizontalCompression+direction*STEP_COMPRESSION_FINE);
                    else if(row==5)ApplyVerticalCompression(g_verticalCompression+direction*STEP_COMPRESSION_FINE);
                    else if(row==6)ApplyOpacity(g_crosshairOpacity+direction);else if(row==7)ApplyLayer(g_crosshairLayer+direction);
                    InvalidateRect(hwnd,nullptr,FALSE);return 0;}
                RECT track={layout.trackX,layout.rowY[row]-12,layout.trackX+layout.trackW,layout.rowY[row]+12};
                if(PtIn(track,x,y)){g_isDraggingScaleSlider=row==0;g_isDraggingOffsetXSlider=row==1;g_isDraggingOffsetYSlider=row==2;
                    g_isDraggingRotationSlider=row==3;g_isDraggingHorizontalCompressionSlider=row==4;
                    g_isDraggingVerticalCompressionSlider=row==5;g_isDraggingOpacitySlider=row==6;g_isDraggingLayerSlider=row==7;
                    SetCapture(hwnd);UpdateInteractiveValue(hwnd,row,x,layout);return 0;}
                if((row==0||row==2||row==3||row==4||row==5)&&x>=layout.resetX-5&&x<=layout.resetX+20&&y>=layout.rowY[row]-12&&y<=layout.rowY[row]+12){
                    if(row==0)ApplyScale(1.0f);else if(row==2)ApplyOffset(0,0);else if(row==3)ApplyRotation(0);
                    else if(row==4)ApplyHorizontalCompression(0);else ApplyVerticalCompression(0);
                    InvalidateRect(hwnd,nullptr,FALSE);return 0;}
            }
            return 0;
        }
        case WM_MOUSEMOVE: {
            UpdateInteractionHover(hwnd, GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam));
            if (g_activePanel == UI::PanelId::Settings && HandleSettingsMouseMove(
                hwnd, GET_X_LPARAM(lParam))) return 0;
            if (g_activePanel == UI::PanelId::Calibration && HandleCalibrationMouseMove(
                hwnd, GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam))) return 0;
            if (g_draggingPreviewSplitter) {
                RECT client = {};
                GetClientRect(hwnd, &client);
                UI::ShellLayout shell = UI::GetShellLayout(hwnd);
                int maxPreviewWidth = std::max(280,
                    (int)(shell.content.right - shell.content.left) - 18 - 460);
                g_embeddedPreviewWidth = std::max(260,
                    std::min((int)(GET_X_LPARAM(lParam) - shell.content.left), maxPreviewWidth));
                LayoutMainEditControls(hwnd);
                RedrawWindow(hwnd, nullptr, nullptr, RDW_INVALIDATE | RDW_UPDATENOW | RDW_NOERASE);
                return 0;
            }
            int row=-1;
            if(g_isDraggingScaleSlider)row=0;else if(g_isDraggingOffsetXSlider)row=1;else if(g_isDraggingOffsetYSlider)row=2;
            else if(g_isDraggingRotationSlider)row=3;else if(g_isDraggingHorizontalCompressionSlider)row=4;
            else if(g_isDraggingVerticalCompressionSlider)row=5;else if(g_isDraggingOpacitySlider)row=6;else if(g_isDraggingLayerSlider)row=7;
            if(row>=0){MainLayout layout=GetMainLayout(hwnd);UpdateInteractiveValue(hwnd,row,GET_X_LPARAM(lParam),layout);return 0;}
            return 0;
        }
        case WM_LBUTTONUP:
            EndInteractionFeedback(hwnd, GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam));
            if (HandleSettingsMouseUp(hwnd)) return 0;
            if (g_activePanel == UI::PanelId::Calibration && HandleCalibrationMouseUp(hwnd)) return 0;
            if (g_draggingPreviewSplitter) {
                g_draggingPreviewSplitter = false;
                if (GetCapture() == hwnd) ReleaseCapture();
                SaveConfig();
                InvalidateRect(hwnd, nullptr, FALSE);
                return 0;
            }
            if(GetCapture()==hwnd){bool movedSurface=(g_isDraggingOffsetXSlider||g_isDraggingOffsetYSlider)&&g_singleLayerSurfaceValid;
                g_isDraggingScaleSlider=g_isDraggingOffsetXSlider=g_isDraggingOffsetYSlider=false;
                g_isDraggingRotationSlider=g_isDraggingHorizontalCompressionSlider=g_isDraggingVerticalCompressionSlider=false;
                g_isDraggingOpacitySlider=g_isDraggingLayerSlider=false;ReleaseCapture();
                if(!movedSurface)RequestInteractiveRender(true);else InvalidateMainPreview();UpdateEditControls();SaveConfig();}
            return 0;
        case WM_MOUSELEAVE:
            ClearInteractionHover(hwnd);
            return 0;
        case WM_TIMER:
            if (wParam == TIMER_SETTINGS_SCROLL) {
                constexpr float durationMs = 220.0f;
                float elapsed = (float)(GetTickCount64() - g_settingsScrollAnimationStarted);
                float progress = std::max(0.0f, std::min(1.0f, elapsed / durationMs));
                float remaining = 1.0f - progress;
                float eased = 1.0f - remaining * remaining * remaining;
                g_settingsScroll = g_settingsScrollStart +
                    (g_settingsScrollTarget - g_settingsScrollStart) * eased;
                if (progress >= 1.0f) {
                    g_settingsScroll = g_settingsScrollTarget;
                    KillTimer(hwnd, TIMER_SETTINGS_SCROLL);
                }
                UI::ShellLayout shell = UI::GetShellLayout(hwnd);
                RECT viewport = {shell.content.left, shell.content.top + 52,
                    shell.content.right, shell.content.bottom};
                InvalidateRect(hwnd, &viewport, FALSE);
                if (progress >= 1.0f) {
                    RECT navigation = {shell.content.left, shell.content.top,
                        shell.content.right, shell.content.top + 42};
                    InvalidateRect(hwnd, &navigation, FALSE);
                }
                return 0;
            }
            if (wParam == TIMER_UI_FEEDBACK) {
                if (GetTickCount64() - g_interactionPulseStarted >= 180) {
                    KillTimer(hwnd, TIMER_UI_FEEDBACK);
                    g_interactionPulseActive = false;
                }
                InvalidateRect(hwnd, &g_interactionPulseRect, FALSE);
                return 0;
            }
            break;
        case WM_RBUTTONDOWN:
            if (g_activePanel == UI::PanelId::Library) {
                int index = HitLibraryItem(hwnd, GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam));
                if (index >= 0 && IsCustomCrosshair(index) &&
                    MessageBox(hwnd, L"从资源库中删除这张自定义图片？", L"删除资源",
                        MB_YESNO | MB_ICONQUESTION) == IDYES) {
                    DeleteCustomCrosshair(index);
                    InvalidateRect(hwnd, nullptr, FALSE);
                }
                return 0;
            }
            break;
        case WM_MOUSEWHEEL:
            if (g_activePanel == UI::PanelId::Calibration) {
                HandleCalibrationMouseWheel(hwnd, GET_WHEEL_DELTA_WPARAM(wParam));
                return 0;
            }
            if (g_activePanel == UI::PanelId::Library) {
                g_libraryScroll = std::max(0, g_libraryScroll +
                    (GET_WHEEL_DELTA_WPARAM(wParam) < 0 ? 1 : -1));
                InvalidateRect(hwnd, nullptr, FALSE);
                return 0;
            }
            if (g_activePanel == UI::PanelId::Presets) {
                g_presetManagerScroll = std::max(0, g_presetManagerScroll +
                    (GET_WHEEL_DELTA_WPARAM(wParam) < 0 ? 1 : -1));
                InvalidateRect(hwnd, nullptr, FALSE);
                return 0;
            }
            if (g_activePanel == UI::PanelId::Settings) {
                float delta = (float)GET_WHEEL_DELTA_WPARAM(wParam);
                ClearInteractionHover(hwnd);
                ScrollSettingsTo(hwnd, g_settingsScrollTarget - delta * 0.75f);
                return 0;
            }
            break;
        case WM_CAPTURECHANGED:
            g_calibrationDraggingRow = -1;
            g_fullscreenDraggingPanel = 0;
            g_settingsDragging = -1;
            if (g_hasInteractionPress) {
                RECT pressed = g_interactionPressedRect;
                g_hasInteractionPress = false;
                InvalidateRect(hwnd, &pressed, FALSE);
            }
            if (g_draggingPreviewSplitter) {
                g_draggingPreviewSplitter = false;
                InvalidateRect(hwnd, nullptr, FALSE);
            }
            return 0;
        case WM_DROPFILES:
            if (g_activePanel == UI::PanelId::Library && g_currentTabIndex == 1) {
                HandleCustomCrosshairDrop(hwnd, (HDROP)wParam);
            } else {
                DragFinish((HDROP)wParam);
                MessageBoxW(hwnd, L"请先打开“资源库”的“自定义”分类，再拖入图片。",
                    L"导入图片", MB_OK | MB_ICONINFORMATION);
            }
            return 0;
        case WM_KEYDOWN:
            if (HandleHotkeyCapture(hwnd, wParam)) return 0;
            if(wParam==VK_RETURN){SetFocus(hwnd);return 0;}
            if (wParam == VK_F11 && g_calibrationActive) { ToggleCalibrationFullscreen(); return 0; }
            if (wParam == VK_ESCAPE) {
                if (g_calibrationFullscreen) ToggleCalibrationFullscreen();
                else if (g_activePanel != UI::PanelId::Editor) SetMainPanel(UI::PanelId::Editor);
                else HidePreviewWindow();
                return 0;
            }
            break;
        case WM_SYSKEYDOWN:
            if (HandleHotkeyCapture(hwnd, wParam)) return 0;
            if (wParam == VK_RETURN && (GetKeyState(VK_MENU) & 0x8000) && g_calibrationActive) {
                ToggleCalibrationFullscreen();
                return 0;
            }
            break;
        case WM_ACTIVATE:
            if (LOWORD(wParam) == WA_INACTIVE && g_hotkeyCapture >= 0) CancelHotkeyCapture();
            break;
        case WM_CLOSE:
            if (g_closeMainPanelExits) PostQuitMessage(0);
            else HidePreviewWindow();
            return 0;
        case WM_DESTROY:
            KillTimer(hwnd, TIMER_UI_FEEDBACK);
            KillTimer(hwnd, TIMER_SETTINGS_SCROLL);
            if (g_uiEditBrush) { DeleteObject(g_uiEditBrush); g_uiEditBrush = nullptr; }
            g_hwndPreview=nullptr;g_bPreviewWindowVisible=false;
            return 0;
    }
    return DefWindowProc(hwnd,msg,wParam,lParam);
}

struct CalibrationLayout {
    RECT viewport = {};
    RECT layerPanel = {};
    RECT parameterPanel = {};
    RECT addPanel = {};
    RECT fullscreenButton = {};
    RECT libraryButton = {};
    RECT presetButton = {};
    RECT addLayerButton = {};
    RECT fullscreenToolbar = {};
    RECT parameterToggle = {};
    RECT layerToggle = {};
    RECT addToggle = {};
    RECT exitFullscreenButton = {};
    RECT parameterTitleBar = {};
    RECT layerTitleBar = {};
    RECT addTitleBar = {};
    RECT parameterCloseButton = {};
    RECT layerCloseButton = {};
    RECT addCloseButton = {};
    int rowY[8] = {};
    int trackX = 0;
    int trackW = 0;
    int minusX = 0;
    int valueX = 0;
    int plusX = 0;
    int layerTop = 0;
    int layerRows = 0;
    int addGridTop = 0;
    int addItemWidth = 0;
    int addItemHeight = 0;
    int addColumns = 0;
    int addRows = 0;
};

static void ClampFullscreenPanel(RECT& panel, const RECT& client) {
    int width = std::max(1L, panel.right - panel.left);
    int height = std::max(1L, panel.bottom - panel.top);
    int minLeft = client.left + 8;
    int maxLeft = std::max(minLeft, (int)client.right - width - 8);
    int minTop = client.top + 66;
    int maxTop = std::max(minTop, (int)client.bottom - height - 8);
    panel.left = std::max(minLeft, std::min(maxLeft, (int)panel.left));
    panel.top = std::max(minTop, std::min(maxTop, (int)panel.top));
    panel.right = panel.left + width;
    panel.bottom = panel.top + height;
}

static void EnsureFullscreenPanelLayout(const RECT& client) {
    int clientWidth = std::max(640L, client.right - client.left);
    int clientHeight = std::max(480L, client.bottom - client.top);
    int panelHeight = std::min(500, std::max(420, clientHeight - 92));
    int parameterWidth = std::min(390, std::max(340, clientWidth - 32));
    int layerWidth = std::min(260, std::max(220, clientWidth - 32));
    if (!g_fullscreenPanelLayoutInitialized) {
        g_fullscreenParameterPanel = {client.right - parameterWidth - 16, 76,
            client.right - 16, 76 + panelHeight};
        g_fullscreenLayerPanel = {g_fullscreenParameterPanel.left - layerWidth - 12, 76,
            g_fullscreenParameterPanel.left - 12, 76 + panelHeight};
        int addWidth = std::min(590, std::max(360, clientWidth - 64));
        int addHeight = std::min(480, std::max(330, clientHeight - 130));
        int addLeft = client.left + (clientWidth - addWidth) / 2;
        int addTop = client.top + (clientHeight - addHeight) / 2;
        g_fullscreenAddPanel = {addLeft, addTop, addLeft + addWidth, addTop + addHeight};
        g_fullscreenPanelLayoutInitialized = true;
    }
    ClampFullscreenPanel(g_fullscreenParameterPanel, client);
    ClampFullscreenPanel(g_fullscreenLayerPanel, client);
    ClampFullscreenPanel(g_fullscreenAddPanel, client);
}

CalibrationLayout GetCalibrationLayout(HWND hwnd) {
    RECT client = {};
    GetClientRect(hwnd, &client);
    CalibrationLayout layout;
    if (g_calibrationFullscreen) {
        layout.viewport = client;
        EnsureFullscreenPanelLayout(client);
        layout.fullscreenToolbar = {16, 14, std::min(client.right - 16, 612L), 58};
        layout.parameterToggle = {26, 20, 156, 52};
        layout.layerToggle = {164, 20, 294, 52};
        layout.addToggle = {302, 20, 432, 52};
        layout.exitFullscreenButton = {440, 20, 602, 52};
        if (g_fullscreenParameterPanelVisible) layout.parameterPanel = g_fullscreenParameterPanel;
        if (g_fullscreenLayerPanelVisible) layout.layerPanel = g_fullscreenLayerPanel;
        if (g_fullscreenAddPanelVisible) layout.addPanel = g_fullscreenAddPanel;

        if (g_fullscreenParameterPanelVisible) {
            layout.parameterTitleBar = {layout.parameterPanel.left, layout.parameterPanel.top,
                layout.parameterPanel.right, layout.parameterPanel.top + 40};
            layout.parameterCloseButton = {layout.parameterPanel.right - 34,
                layout.parameterPanel.top + 7, layout.parameterPanel.right - 8,
                layout.parameterPanel.top + 33};
            int panelWidth = layout.parameterPanel.right - layout.parameterPanel.left;
            int panelHeight = layout.parameterPanel.bottom - layout.parameterPanel.top;
            int rowGap = std::max(40, std::min(50, (panelHeight - 112) / 7));
            layout.trackX = layout.parameterPanel.left + 104;
            layout.trackW = std::max(80, panelWidth - 104 - 122);
            layout.minusX = layout.trackX + layout.trackW + 7;
            layout.valueX = layout.minusX + 29;
            layout.plusX = layout.valueX + 62;
            for (int row = 0; row < 8; ++row) {
                layout.rowY[row] = layout.parameterPanel.top + 88 + row * rowGap;
            }
        }
        if (g_fullscreenLayerPanelVisible) {
            layout.layerTitleBar = {layout.layerPanel.left, layout.layerPanel.top,
                layout.layerPanel.right, layout.layerPanel.top + 40};
            layout.layerCloseButton = {layout.layerPanel.right - 34, layout.layerPanel.top + 7,
                layout.layerPanel.right - 8, layout.layerPanel.top + 33};
            layout.addLayerButton = {layout.layerPanel.left + 12, layout.layerPanel.bottom - 44,
                layout.layerPanel.right - 12, layout.layerPanel.bottom - 10};
            layout.layerTop = layout.layerPanel.top + 74;
            layout.layerRows = std::max(1,
                (int)(layout.addLayerButton.top - layout.layerTop - 6) / 54);
        }
        if (g_fullscreenAddPanelVisible) {
            layout.addTitleBar = {layout.addPanel.left, layout.addPanel.top,
                layout.addPanel.right, layout.addPanel.top + 40};
            layout.addCloseButton = {layout.addPanel.right - 34, layout.addPanel.top + 7,
                layout.addPanel.right - 8, layout.addPanel.top + 33};
            int contentWidth = layout.addPanel.right - layout.addPanel.left - 24;
            layout.addColumns = contentWidth >= 500 ? 4 : contentWidth >= 360 ? 3 : 2;
            layout.addItemWidth = std::max(86, (contentWidth - (layout.addColumns - 1) * 10) /
                std::max(1, layout.addColumns));
            layout.addItemHeight = 92;
            layout.addGridTop = layout.addPanel.top + 52;
            layout.addRows = std::max(1, (int)
                (layout.addPanel.bottom - layout.addGridTop - 12) / (layout.addItemHeight + 10));
        }
        return layout;
    }
    UI::ShellLayout shell = UI::GetShellLayout(hwnd);
    const int leftWidth = 220;
    const int rightWidth = 350;
    layout.layerPanel = {shell.content.left, shell.content.top,
        shell.content.left + leftWidth, shell.content.bottom};
    layout.parameterPanel = {shell.content.right - rightWidth, shell.content.top,
        shell.content.right, shell.content.bottom};
    layout.viewport = {layout.layerPanel.right + 12, shell.content.top,
        layout.parameterPanel.left - 12, shell.content.bottom};
    layout.viewport.top = shell.content.top;
    layout.fullscreenButton = {shell.header.right - 154, 18, shell.header.right - 20, 54};
    layout.addLayerButton = {layout.layerPanel.left + 14, layout.layerPanel.bottom - 48,
        layout.layerPanel.right - 14, layout.layerPanel.bottom - 14};
    layout.layerTop = layout.layerPanel.top + 50;
    layout.layerRows = std::max(1,
        (int)(layout.addLayerButton.top - layout.layerTop - 8) / 54);
    int panelWidth = layout.parameterPanel.right - layout.parameterPanel.left;
    layout.trackX = layout.parameterPanel.left + 108;
    layout.trackW = std::max(88, panelWidth - 108 - 126);
    layout.minusX = layout.trackX + layout.trackW + 8;
    layout.valueX = layout.minusX + 30;
    layout.plusX = layout.valueX + 64;
    for (int row = 0; row < 8; ++row) layout.rowY[row] = layout.parameterPanel.top + 76 + row * 54;
    return layout;
}

std::wstring CalibrationParameterValue(int row) {
    wchar_t value[32] = {};
    if (row == 0) swprintf(value, 32, L"%.1f", g_crosshairScale * 100.0f);
    else if (row == 1) swprintf(value, 32, L"%+d", g_offsetX);
    else if (row == 2) swprintf(value, 32, L"%+d", g_offsetY);
    else if (row == 3) swprintf(value, 32, L"%.1f°", g_crosshairRotation);
    else if (row == 4) swprintf(value, 32, L"%.1f", g_horizontalCompression);
    else if (row == 5) swprintf(value, 32, L"%.1f", g_verticalCompression);
    else if (row == 6) swprintf(value, 32, L"%d", g_crosshairOpacity);
    else swprintf(value, 32, L"%d", g_crosshairLayer);
    return value;
}

void DrawCalibrationPanel(Graphics& graphics, const RECT& rect) {
    GraphicsPath path;
    UI::RoundedRect(path, (REAL)rect.left, (REAL)rect.top,
        (REAL)(rect.right - rect.left), (REAL)(rect.bottom - rect.top), (REAL)UI::RADIUS);
    SolidBrush surface(UI::SURFACE);
    Pen border(UI::BORDER, 1.0f);
    graphics.FillPath(&surface, &path);
    graphics.DrawPath(&border, &path);
}

static void DrawFullscreenPanelFrame(Graphics& graphics, const RECT& panel,
    const RECT& closeButton, UI::IconId icon, const wchar_t* title) {
    DrawCalibrationPanel(graphics, panel);
    SolidBrush titleBackground(UI::ChromeColor(UI::SURFACE_ALT, 244));
    graphics.FillRectangle(&titleBackground, panel.left + 1, panel.top + 1,
        panel.right - panel.left - 2, 39);
    Pen divider(UI::BORDER, 1.0f);
    graphics.DrawLine(&divider, (INT)panel.left + 1, (INT)panel.top + 40,
        (INT)panel.right - 1, (INT)panel.top + 40);
    RECT iconRect = {panel.left + 10, panel.top + 8, panel.left + 34, panel.top + 32};
    UI::DrawIcon(graphics, icon, iconRect, UI::ACCENT, 1.7f);
    Font titleFont(UI::FONT, 9, FontStyleBold);
    SolidBrush text(UI::TEXT);
    graphics.DrawString(title, -1, &titleFont,
        PointF((REAL)panel.left + 40, (REAL)panel.top + 11), &text);
    DrawIconCommandButton(graphics, closeButton, UI::IconId::Close);
}

static void DrawFullscreenCalibrationToolbar(Graphics& graphics, const CalibrationLayout& layout) {
    DrawCalibrationPanel(graphics, layout.fullscreenToolbar);
    DrawIconCommandButton(graphics, layout.parameterToggle, UI::IconId::Editor,
        L"图像参数", g_fullscreenParameterPanelVisible);
    DrawIconCommandButton(graphics, layout.layerToggle, UI::IconId::Calibration,
        L"参考图片", g_fullscreenLayerPanelVisible);
    DrawIconCommandButton(graphics, layout.addToggle, UI::IconId::Add,
        L"添加图片", g_fullscreenAddPanelVisible);
    DrawIconCommandButton(graphics, layout.exitFullscreenButton, UI::IconId::Fullscreen,
        L"退出全屏");
}

static RECT FullscreenAddItemRect(const CalibrationLayout& layout, int slot) {
    int column = slot % std::max(1, layout.addColumns);
    int row = slot / std::max(1, layout.addColumns);
    int left = layout.addPanel.left + 12 + column * (layout.addItemWidth + 10);
    int top = layout.addGridTop + row * (layout.addItemHeight + 10);
    return {left, top, left + layout.addItemWidth, top + layout.addItemHeight};
}

static void DrawFullscreenAddPanel(Graphics& graphics, const CalibrationLayout& layout) {
    if (!g_fullscreenAddPanelVisible || layout.addColumns <= 0) return;
    DrawFullscreenPanelFrame(graphics, layout.addPanel, layout.addCloseButton,
        UI::IconId::Add, L"添加参考图片");
    int totalRows = ((int)g_crosshairs.size() + layout.addColumns - 1) / layout.addColumns;
    int maxScroll = std::max(0, totalRows - layout.addRows);
    g_fullscreenAddScroll = std::max(0, std::min(g_fullscreenAddScroll, maxScroll));
    int first = g_fullscreenAddScroll * layout.addColumns;
    int visibleSlots = layout.addRows * layout.addColumns;
    Font nameFont(UI::FONT, 8, FontStyleRegular);
    SolidBrush text(UI::TEXT), muted(UI::TEXT_MUTED);
    for (int slot = 0; slot < visibleSlots; ++slot) {
        int index = first + slot;
        if (index >= (int)g_crosshairs.size()) break;
        RECT card = FullscreenAddItemRect(layout, slot);
        GraphicsPath cardPath;
        UI::RoundedRect(cardPath, (REAL)card.left, (REAL)card.top,
            (REAL)(card.right - card.left), (REAL)(card.bottom - card.top), 5.0f);
        SolidBrush cardFill(index == g_selectedLibraryIndex ? UI::SURFACE_ALT : UI::BG);
        Pen cardBorder(index == g_selectedLibraryIndex ? UI::ACCENT : UI::BORDER,
            index == g_selectedLibraryIndex ? 1.5f : 1.0f);
        graphics.FillPath(&cardFill, &cardPath);
        graphics.DrawPath(&cardBorder, &cardPath);
        Image* image = GetPreviewImage(g_crosshairs[index].path,
            GetLibraryImage(g_crosshairs[index].path));
        if (image) {
            REAL iw = (REAL)std::max<UINT>(1, image->GetWidth());
            REAL ih = (REAL)std::max<UINT>(1, image->GetHeight());
            REAL limit = (REAL)std::min(52, layout.addItemWidth - 18);
            REAL scale = std::min(limit / iw, limit / ih);
            REAL dw = iw * scale, dh = ih * scale;
            graphics.DrawImage(image, RectF((REAL)(card.left + card.right) * 0.5f - dw * 0.5f,
                (REAL)card.top + 8 + (limit - dh) * 0.5f, dw, dh));
        }
        StringFormat nameFormat;
        nameFormat.SetAlignment(StringAlignmentCenter);
        nameFormat.SetTrimming(StringTrimmingEllipsisCharacter);
        RectF nameRect((REAL)card.left + 5, (REAL)card.bottom - 27,
            (REAL)(card.right - card.left - 10), 20.0f);
        graphics.DrawString(g_crosshairs[index].name.c_str(), -1, &nameFont,
            nameRect, &nameFormat, &text);
    }
    if (g_crosshairs.empty()) {
        Font emptyFont(UI::FONT, 9, FontStyleRegular);
        graphics.DrawString(L"资源库中暂无可添加图片", -1, &emptyFont,
            PointF((REAL)layout.addPanel.left + 18, (REAL)layout.addGridTop + 8), &muted);
    }
}

void DrawCalibrationWindow(Graphics& graphics, HWND hwnd) {
    RECT client = {};
    GetClientRect(hwnd, &client);
    CalibrationLayout layout = GetCalibrationLayout(hwnd);
    UI::DrawWindowBackground(graphics, client);
    if (g_calibrationFullscreen) {
        DrawPixelAccurateCanvas(graphics, layout.viewport, true);
        DrawFullscreenCalibrationToolbar(graphics, layout);
        if (g_fullscreenLayerPanelVisible) {
            DrawFullscreenPanelFrame(graphics, layout.layerPanel, layout.layerCloseButton,
                UI::IconId::Calibration, L"参考图片");
        }
        if (g_fullscreenParameterPanelVisible) {
            DrawFullscreenPanelFrame(graphics, layout.parameterPanel, layout.parameterCloseButton,
                UI::IconId::Editor, L"图像参数");
        }
    } else {
        UI::ShellLayout shell = UI::GetShellLayout(hwnd);
        SolidBrush header(UI::ChromeColor(UI::TOPBAR));
        graphics.FillRectangle(&header, (INT)shell.header.left, (INT)shell.header.top,
            (INT)(shell.header.right - shell.header.left), (INT)(shell.header.bottom - shell.header.top));
        Pen headerBorder(UI::BORDER, 1.0f);
        graphics.DrawLine(&headerBorder, (INT)shell.header.left, (INT)shell.header.bottom - 1,
            (INT)shell.header.right, (INT)shell.header.bottom - 1);
        UI::DrawSidebar(graphics, shell, g_activePanel);
        Font title(UI::FONT, 15, FontStyleBold);
        SolidBrush titleText(UI::TEXT);
        graphics.DrawString(UI::PanelTitle(UI::PanelId::Calibration), -1, &title,
            PointF((REAL)shell.header.left + 22, 17), &titleText);
        Font badgeFont(UI::FONT, 8, FontStyleBold);
        RECT safeBadge = {shell.header.left + 168, 20, shell.header.left + 292, 46};
        GraphicsPath safePath;
        UI::RoundedRect(safePath, (REAL)safeBadge.left, (REAL)safeBadge.top,
            (REAL)(safeBadge.right - safeBadge.left), (REAL)(safeBadge.bottom - safeBadge.top), 5.0f);
        SolidBrush safeBackground(Color(255, 61, 29, 31));
        SolidBrush safeBrush(Color(255, 255, 126, 126));
        graphics.FillPath(&safeBackground, &safePath);
        StringFormat safeCenter;
        safeCenter.SetAlignment(StringAlignmentCenter);
        safeCenter.SetLineAlignment(StringAlignmentCenter);
        RectF safeRect((REAL)safeBadge.left, (REAL)safeBadge.top,
            (REAL)(safeBadge.right - safeBadge.left), (REAL)(safeBadge.bottom - safeBadge.top));
        graphics.DrawString(L"真实准星已关闭", -1, &badgeFont, safeRect, &safeCenter, &safeBrush);
        DrawIconCommandButton(graphics, layout.fullscreenButton, UI::IconId::Fullscreen,
            L"全屏校准", true);

        DrawCalibrationPanel(graphics, layout.layerPanel);
        DrawCalibrationPanel(graphics, layout.parameterPanel);
        DrawPixelAccurateCanvas(graphics, layout.viewport, true);
        Pen viewportBorder(UI::BORDER, 1.0f);
        graphics.DrawRectangle(&viewportBorder, (INT)layout.viewport.left, (INT)layout.viewport.top,
            (INT)(layout.viewport.right - layout.viewport.left - 1),
            (INT)(layout.viewport.bottom - layout.viewport.top - 1));
    }

    Font section(UI::FONT, 10, FontStyleBold);
    Font stateFont(UI::FONT, 8, FontStyleBold);
    SolidBrush text(UI::TEXT);
    SolidBrush muted(UI::TEXT_MUTED);
    if (g_calibrationFullscreen && g_fullscreenLayerPanelVisible) {
        graphics.DrawString(L"显示图层", -1, &section,
            PointF((REAL)layout.layerPanel.left + 14, (REAL)layout.layerPanel.top + 48), &text);
    } else if (!g_calibrationFullscreen) {
        graphics.DrawString(L"参考图片", -1, &section,
            PointF((REAL)layout.layerPanel.left + 14, (REAL)layout.layerPanel.top + 14), &text);
    }
    int visibleCount = 0;
    for (const auto& layer : g_layers) if (layer.visible) ++visibleCount;
    std::wstring countText = std::to_wstring(visibleCount) + L" / " + std::to_wstring(g_layers.size());
    StringFormat right;
    right.SetAlignment(StringAlignmentFar);
    int layerHeadingY = g_calibrationFullscreen ? layout.layerPanel.top + 50 : layout.layerPanel.top + 16;
    RectF countRect((REAL)layout.layerPanel.left + 100, (REAL)layerHeadingY,
        (REAL)(layout.layerPanel.right - layout.layerPanel.left - 114), 20.0f);
    if (!g_calibrationFullscreen || g_fullscreenLayerPanelVisible) {
        graphics.DrawString(countText.c_str(), -1, &stateFont, countRect, &right, &muted);
    }

    int maxScroll = std::max(0, (int)g_layers.size() - layout.layerRows);
    g_calibrationLayerScroll = std::max(0, std::min(g_calibrationLayerScroll, maxScroll));
    for (int slot = 0; slot < layout.layerRows &&
        (!g_calibrationFullscreen || g_fullscreenLayerPanelVisible); ++slot) {
        int index = g_calibrationLayerScroll + slot;
        if (index >= (int)g_layers.size()) break;
        const CrosshairLayer& layer = g_layers[index];
        RECT row = {layout.layerPanel.left + 10, layout.layerTop + slot * 54,
            layout.layerPanel.right - 10, layout.layerTop + slot * 54 + 46};
        GraphicsPath rowPath;
        UI::RoundedRect(rowPath, (REAL)row.left, (REAL)row.top,
            (REAL)(row.right - row.left), (REAL)(row.bottom - row.top), 5.0f);
        SolidBrush rowBrush(index == g_selectedLayer ? UI::SURFACE_ALT : UI::BG);
        Pen rowBorder(index == g_selectedLayer ? UI::ACCENT : UI::BORDER, 1.0f);
        graphics.FillPath(&rowBrush, &rowPath);
        graphics.DrawPath(&rowBorder, &rowPath);
        RECT checkbox = {row.left + 10, row.top + 13, row.left + 28, row.top + 31};
        SolidBrush checkboxBrush(layer.visible ? UI::ACCENT : UI::SURFACE_ALT);
        graphics.FillRectangle(&checkboxBrush, checkbox.left, checkbox.top, 18, 18);
        Pen checkboxBorder(layer.visible ? UI::ACCENT : UI::TEXT_MUTED, 1.0f);
        graphics.DrawRectangle(&checkboxBorder, checkbox.left, checkbox.top, 17, 17);
        if (layer.visible) {
            Pen checkPen(Color(255, 8, 32, 24), 2.0f);
            graphics.DrawLine(&checkPen, (INT)checkbox.left + 4, (INT)checkbox.top + 9,
                (INT)checkbox.left + 8, (INT)checkbox.top + 13);
            graphics.DrawLine(&checkPen, (INT)checkbox.left + 8, (INT)checkbox.top + 13,
                (INT)checkbox.left + 15, (INT)checkbox.top + 5);
        }
        Image* thumbnail = GetPreviewImage(layer.path, layer.img);
        if (thumbnail) {
            REAL iw = (REAL)thumbnail->GetWidth();
            REAL ih = (REAL)thumbnail->GetHeight();
            REAL scale = std::min(32.0f / std::max(1.0f, iw), 32.0f / std::max(1.0f, ih));
            REAL dw = iw * scale, dh = ih * scale;
            graphics.DrawImage(thumbnail, RectF((REAL)row.left + 38 + (32 - dw) / 2,
                (REAL)row.top + 7 + (32 - dh) / 2, dw, dh));
        }
        Font nameFont(UI::FONT, 8, index == g_selectedLayer ? FontStyleBold : FontStyleRegular);
        StringFormat trim;
        trim.SetTrimming(StringTrimmingEllipsisCharacter);
        trim.SetLineAlignment(StringAlignmentCenter);
        RectF nameRect((REAL)row.left + 76, (REAL)row.top, (REAL)(row.right - row.left - 86), 46.0f);
        graphics.DrawString(layer.name.c_str(), -1, &nameFont, nameRect, &trim, &text);
    }
    if (!g_calibrationFullscreen || g_fullscreenLayerPanelVisible) {
        DrawIconCommandButton(graphics, layout.addLayerButton, UI::IconId::Add, L"添加参考图片");
    }

    std::wstring parameterTitle = L"图像参数";
    if (g_selectedLayer >= 0 && g_selectedLayer < (int)g_layers.size()) {
        parameterTitle += L"  ·  " + g_layers[g_selectedLayer].name;
    }
    int parameterTitleY = g_calibrationFullscreen ? layout.parameterPanel.top + 46 : layout.parameterPanel.top + 14;
    RectF parameterTitleRect((REAL)layout.parameterPanel.left + 14,
        (REAL)parameterTitleY,
        (REAL)(layout.parameterPanel.right - layout.parameterPanel.left - 28), 24.0f);
    StringFormat titleTrim;
    titleTrim.SetTrimming(StringTrimmingEllipsisCharacter);
    if (!g_calibrationFullscreen || g_fullscreenParameterPanelVisible) {
        graphics.DrawString(parameterTitle.c_str(), -1, &section, parameterTitleRect, &titleTrim, &text);
    }

    for (int row = 0; row < 8 &&
        (!g_calibrationFullscreen || g_fullscreenParameterPanelVisible); ++row) {
        int y = layout.rowY[row];
        Font labelFont(UI::FONT, 9, FontStyleRegular);
        graphics.DrawString(ParameterLabel(row), -1, &labelFont,
            PointF((REAL)layout.parameterPanel.left + 14, (REAL)y - 10), &text);
        DrawSliderControl(graphics, layout.trackX, y - 2, layout.trackW, ParameterFill(row));
        RECT minus = {layout.minusX, y - 13, layout.minusX + 24, y + 13};
        RECT value = {layout.valueX, y - 13, layout.valueX + 58, y + 13};
        RECT plus = {layout.plusX, y - 13, layout.plusX + 24, y + 13};
        DrawIconCommandButton(graphics, minus, UI::IconId::Remove);
        DrawIconCommandButton(graphics, plus, UI::IconId::Add);
        SolidBrush valueBrush(UI::SURFACE_ALT);
        Pen valueBorder(UI::BORDER, 1.0f);
        graphics.FillRectangle(&valueBrush, (INT)value.left, (INT)value.top,
            (INT)(value.right - value.left), (INT)(value.bottom - value.top));
        graphics.DrawRectangle(&valueBorder, (INT)value.left, (INT)value.top,
            (INT)(value.right - value.left - 1), (INT)(value.bottom - value.top - 1));
        Font valueFont(UI::FONT, 8, FontStyleBold);
        StringFormat centered;
        centered.SetAlignment(StringAlignmentCenter);
        centered.SetLineAlignment(StringAlignmentCenter);
        RectF valueRect((REAL)value.left, (REAL)value.top,
            (REAL)(value.right - value.left), (REAL)(value.bottom - value.top));
        std::wstring displayValue = CalibrationParameterValue(row);
        graphics.DrawString(displayValue.c_str(), -1, &valueFont, valueRect, &centered, &text);
    }
    if (g_calibrationFullscreen) DrawFullscreenAddPanel(graphics, layout);
}

void UpdateCalibrationParameter(HWND hwnd, int row, int mouseX) {
    CalibrationLayout layout = GetCalibrationLayout(hwnd);
    float normalized = (float)(mouseX - layout.trackX) / (float)std::max(1, layout.trackW);
    normalized = std::max(0.0f, std::min(1.0f, normalized));
    if (row == 0) g_crosshairScale = std::round((SCALE_MIN + normalized * (SCALE_MAX - SCALE_MIN)) * 1000.0f) / 1000.0f;
    else if (row == 1) g_offsetX = (int)std::round(OFFSET_MIN + normalized * (OFFSET_MAX - OFFSET_MIN));
    else if (row == 2) g_offsetY = (int)std::round(OFFSET_MIN + normalized * (OFFSET_MAX - OFFSET_MIN));
    else if (row == 3) g_crosshairRotation = std::round((ROT_MIN + normalized * (ROT_MAX - ROT_MIN)) * 10.0f) / 10.0f;
    else if (row == 4) g_horizontalCompression = std::round((COMPRESSION_MIN + normalized * (COMPRESSION_MAX - COMPRESSION_MIN)) * 10.0f) / 10.0f;
    else if (row == 5) g_verticalCompression = std::round((COMPRESSION_MIN + normalized * (COMPRESSION_MAX - COMPRESSION_MIN)) * 10.0f) / 10.0f;
    else if (row == 6) g_crosshairOpacity = (int)std::round(normalized * 100.0f);
    else if (row == 7) g_crosshairLayer = (int)std::round(normalized * 99.0f);
    SyncSelectedLayerFromGlobals();
    UpdateInteractiveEditControl(row);
    RequestInteractiveRender(false);
    InvalidateRect(hwnd, nullptr, FALSE);
}

void StepCalibrationParameter(int row, int direction) {
    if (row == 0) ApplyScale(g_crosshairScale + direction * STEP_SCALE_FINE);
    else if (row == 1) ApplyOffset(g_offsetX + direction, g_offsetY);
    else if (row == 2) ApplyOffset(g_offsetX, g_offsetY + direction);
    else if (row == 3) ApplyRotation(g_crosshairRotation + direction * STEP_ROT_FINE);
    else if (row == 4) ApplyHorizontalCompression(g_horizontalCompression + direction * STEP_COMPRESSION_FINE);
    else if (row == 5) ApplyVerticalCompression(g_verticalCompression + direction * STEP_COMPRESSION_FINE);
    else if (row == 6) ApplyOpacity(g_crosshairOpacity + direction);
    else if (row == 7) ApplyLayer(g_crosshairLayer + direction);
}

static RECT* FullscreenPanelById(int panelId) {
    if (panelId == 1) return &g_fullscreenParameterPanel;
    if (panelId == 2) return &g_fullscreenLayerPanel;
    if (panelId == 3) return &g_fullscreenAddPanel;
    return nullptr;
}

static void BeginFullscreenPanelDrag(HWND hwnd, int panelId, const RECT& panel, int x, int y) {
    g_fullscreenDraggingPanel = panelId;
    g_fullscreenPanelDragOffset = {x - panel.left, y - panel.top};
    SetCapture(hwnd);
}

bool HandleCalibrationMouseDown(HWND hwnd, int x, int y) {
    CalibrationLayout layout = GetCalibrationLayout(hwnd);
    if (g_calibrationFullscreen) {
        if (PtIn(layout.parameterToggle, x, y)) {
            g_fullscreenParameterPanelVisible = !g_fullscreenParameterPanelVisible;
            InvalidateRect(hwnd, nullptr, FALSE);
            return true;
        }
        if (PtIn(layout.layerToggle, x, y)) {
            g_fullscreenLayerPanelVisible = !g_fullscreenLayerPanelVisible;
            InvalidateRect(hwnd, nullptr, FALSE);
            return true;
        }
        if (PtIn(layout.addToggle, x, y)) {
            g_fullscreenAddPanelVisible = !g_fullscreenAddPanelVisible;
            InvalidateRect(hwnd, nullptr, FALSE);
            return true;
        }
        if (PtIn(layout.exitFullscreenButton, x, y)) {
            ToggleCalibrationFullscreen();
            return true;
        }
        if (g_fullscreenAddPanelVisible) {
            if (PtIn(layout.addCloseButton, x, y)) {
                g_fullscreenAddPanelVisible = false;
                InvalidateRect(hwnd, nullptr, FALSE);
                return true;
            }
            if (PtIn(layout.addTitleBar, x, y)) {
                BeginFullscreenPanelDrag(hwnd, 3, layout.addPanel, x, y);
                return true;
            }
            if (PtIn(layout.addPanel, x, y)) {
                int first = g_fullscreenAddScroll * std::max(1, layout.addColumns);
                int visibleSlots = layout.addRows * layout.addColumns;
                for (int slot = 0; slot < visibleSlots; ++slot) {
                    int index = first + slot;
                    if (index >= (int)g_crosshairs.size()) break;
                    if (!PtIn(FullscreenAddItemRect(layout, slot), x, y)) continue;
                    g_selectedLibraryIndex = index;
                    AddLayerFromResource(index);
                    InvalidateRect(hwnd, nullptr, FALSE);
                    return true;
                }
                return true;
            }
        }
        if (g_fullscreenLayerPanelVisible) {
            if (PtIn(layout.layerCloseButton, x, y)) {
                g_fullscreenLayerPanelVisible = false;
                InvalidateRect(hwnd, nullptr, FALSE);
                return true;
            }
            if (PtIn(layout.layerTitleBar, x, y)) {
                BeginFullscreenPanelDrag(hwnd, 2, layout.layerPanel, x, y);
                return true;
            }
        }
        if (g_fullscreenParameterPanelVisible) {
            if (PtIn(layout.parameterCloseButton, x, y)) {
                g_fullscreenParameterPanelVisible = false;
                InvalidateRect(hwnd, nullptr, FALSE);
                return true;
            }
            if (PtIn(layout.parameterTitleBar, x, y)) {
                BeginFullscreenPanelDrag(hwnd, 1, layout.parameterPanel, x, y);
                return true;
            }
        }
    }
    if (PtIn(layout.fullscreenButton, x, y)) {
        ToggleCalibrationFullscreen();
        return true;
    }
    if (PtIn(layout.addLayerButton, x, y)) {
        if (g_calibrationFullscreen) {
            g_fullscreenAddPanelVisible = true;
            InvalidateRect(hwnd, nullptr, FALSE);
        } else {
            SetMainPanel(UI::PanelId::Library);
        }
        return true;
    }
    for (int slot = 0; slot < layout.layerRows &&
        (!g_calibrationFullscreen || g_fullscreenLayerPanelVisible); ++slot) {
        int index = g_calibrationLayerScroll + slot;
        if (index >= (int)g_layers.size()) break;
        RECT rowRect = {layout.layerPanel.left + 10, layout.layerTop + slot * 54,
            layout.layerPanel.right - 10, layout.layerTop + slot * 54 + 46};
        if (!PtIn(rowRect, x, y)) continue;
        if (x < rowRect.left + 34) {
            g_layers[index].visible = !g_layers[index].visible;
            RequestInteractiveRender(true);
            SaveConfig();
        } else {
            g_selectedLayer = index;
            SyncGlobalsFromSelectedLayer();
            UpdateEditControls();
        }
        InvalidateRect(hwnd, nullptr, FALSE);
        return true;
    }
    for (int row = 0; row < 8 &&
        (!g_calibrationFullscreen || g_fullscreenParameterPanelVisible); ++row) {
        RECT track = {layout.trackX, layout.rowY[row] - 14,
            layout.trackX + layout.trackW, layout.rowY[row] + 14};
        RECT minus = {layout.minusX, layout.rowY[row] - 14,
            layout.minusX + 24, layout.rowY[row] + 14};
        RECT plus = {layout.plusX, layout.rowY[row] - 14,
            layout.plusX + 24, layout.rowY[row] + 14};
        if (PtIn(minus, x, y) || PtIn(plus, x, y)) {
            StepCalibrationParameter(row, PtIn(plus, x, y) ? 1 : -1);
            InvalidateRect(hwnd, nullptr, FALSE);
            return true;
        }
        if (PtIn(track, x, y)) {
            g_calibrationDraggingRow = row;
            SetCapture(hwnd);
            UpdateCalibrationParameter(hwnd, row, x);
            return true;
        }
    }
    return g_calibrationFullscreen;
}

bool HandleCalibrationMouseMove(HWND hwnd, int x, int y) {
    if (g_fullscreenDraggingPanel > 0) {
        RECT* panel = FullscreenPanelById(g_fullscreenDraggingPanel);
        if (!panel) return false;
        int width = panel->right - panel->left;
        int height = panel->bottom - panel->top;
        panel->left = x - g_fullscreenPanelDragOffset.x;
        panel->top = y - g_fullscreenPanelDragOffset.y;
        panel->right = panel->left + width;
        panel->bottom = panel->top + height;
        RECT client = {};
        GetClientRect(hwnd, &client);
        ClampFullscreenPanel(*panel, client);
        InvalidateRect(hwnd, nullptr, FALSE);
        return true;
    }
    if (g_calibrationDraggingRow < 0) return false;
    UpdateCalibrationParameter(hwnd, g_calibrationDraggingRow, x);
    return true;
}

bool HandleCalibrationMouseUp(HWND hwnd) {
    if (g_fullscreenDraggingPanel > 0) {
        g_fullscreenDraggingPanel = 0;
        if (GetCapture() == hwnd) ReleaseCapture();
        InvalidateRect(hwnd, nullptr, FALSE);
        return true;
    }
    if (g_calibrationDraggingRow < 0) return false;
    g_calibrationDraggingRow = -1;
    if (GetCapture() == hwnd) ReleaseCapture();
    RequestInteractiveRender(true);
    UpdateEditControls();
    SaveConfig();
    InvalidateRect(hwnd, nullptr, FALSE);
    return true;
}

bool HandleCalibrationMouseWheel(HWND hwnd, int delta) {
    CalibrationLayout layout = GetCalibrationLayout(hwnd);
    if (g_calibrationFullscreen) {
        POINT point = {};
        GetCursorPos(&point);
        ScreenToClient(hwnd, &point);
        if (g_fullscreenAddPanelVisible && PtIn(layout.addPanel, point.x, point.y)) {
            int totalRows = ((int)g_crosshairs.size() + std::max(1, layout.addColumns) - 1) /
                std::max(1, layout.addColumns);
            int maxScroll = std::max(0, totalRows - layout.addRows);
            g_fullscreenAddScroll = std::max(0, std::min(maxScroll,
                g_fullscreenAddScroll + (delta < 0 ? 1 : -1)));
            InvalidateRect(hwnd, &layout.addPanel, FALSE);
            return true;
        }
        if (!g_fullscreenLayerPanelVisible || !PtIn(layout.layerPanel, point.x, point.y)) return true;
    }
    int maxScroll = std::max(0, (int)g_layers.size() - layout.layerRows);
    g_calibrationLayerScroll = std::max(0, std::min(maxScroll,
        g_calibrationLayerScroll + (delta < 0 ? 1 : -1)));
    InvalidateRect(hwnd, &layout.layerPanel, FALSE);
    return true;
}

void ToggleCalibrationFullscreen() {
    if (!g_hwndPreview || !g_calibrationActive) return;
    if (!g_calibrationFullscreen) {
        GetWindowRect(g_hwndPreview, &g_mainWindowedRect);
        g_mainWindowedStyle = (DWORD)GetWindowLongPtr(g_hwndPreview, GWL_STYLE);
        g_calibrationFullscreen = true;
        g_fullscreenParameterPanelVisible = true;
        g_fullscreenLayerPanelVisible = true;
        g_fullscreenAddPanelVisible = false;
        g_fullscreenPanelLayoutInitialized = false;
        g_fullscreenDraggingPanel = 0;
        g_fullscreenAddScroll = 0;
        LayoutMainEditControls(g_hwndPreview);
        SetWindowLongPtr(g_hwndPreview, GWL_STYLE, WS_POPUP | WS_VISIBLE);
        MONITORINFO monitorInfo = {sizeof(MONITORINFO)};
        HMONITOR monitor = MonitorFromWindow(g_hwndPreview, MONITOR_DEFAULTTONEAREST);
        GetMonitorInfo(monitor, &monitorInfo);
        RECT monitorRect = monitorInfo.rcMonitor;
        SetWindowPos(g_hwndPreview, HWND_TOPMOST,
            monitorRect.left, monitorRect.top,
            monitorRect.right - monitorRect.left, monitorRect.bottom - monitorRect.top,
            SWP_FRAMECHANGED | SWP_SHOWWINDOW);
    } else {
        g_calibrationFullscreen = false;
        g_fullscreenAddPanelVisible = false;
        g_fullscreenDraggingPanel = 0;
        if (GetCapture() == g_hwndPreview) ReleaseCapture();
        SetWindowLongPtr(g_hwndPreview, GWL_STYLE,
            g_mainWindowedStyle ? g_mainWindowedStyle : WS_OVERLAPPEDWINDOW);
        RECT rect = g_mainWindowedRect;
        SetWindowPos(g_hwndPreview, HWND_NOTOPMOST, rect.left, rect.top,
            std::max(980L, rect.right - rect.left), std::max(680L, rect.bottom - rect.top),
            SWP_FRAMECHANGED | SWP_SHOWWINDOW);
        LayoutMainEditControls(g_hwndPreview);
    }
    InvalidateRect(g_hwndPreview, nullptr, FALSE);
}

LRESULT CALLBACK PixelPreviewWndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    switch (msg) {
        case WM_PAINT: {
            PAINTSTRUCT paint = {};
            HDC dc = BeginPaint(hwnd, &paint);
            RECT client = {};
            GetClientRect(hwnd, &client);
            if (EnsurePixelPreviewBackBuffer(dc, client.right, client.bottom)) {
                Graphics graphics(g_pixelPreviewBufferDC);
                graphics.SetSmoothingMode(SmoothingModeHighQuality);
                graphics.SetInterpolationMode(InterpolationModeHighQualityBicubic);
                graphics.SetTextRenderingHint(TextRenderingHintClearTypeGridFit);
                DrawCalibrationWindow(graphics, hwnd);
                graphics.Flush(FlushIntentionSync);
                BitBlt(dc, paint.rcPaint.left, paint.rcPaint.top,
                    paint.rcPaint.right - paint.rcPaint.left, paint.rcPaint.bottom - paint.rcPaint.top,
                    g_pixelPreviewBufferDC, paint.rcPaint.left, paint.rcPaint.top, SRCCOPY);
            }
            EndPaint(hwnd, &paint);
            return 0;
        }
        case WM_ERASEBKGND:
            return 1;
        case WM_SIZE:
            InvalidateRect(hwnd, nullptr, FALSE);
            return 0;
        case WM_GETMINMAXINFO: {
            if (!g_calibrationFullscreen) {
                MINMAXINFO* info = (MINMAXINFO*)lParam;
                info->ptMinTrackSize.x = 1040;
                info->ptMinTrackSize.y = 680;
            }
            return 0;
        }
        case WM_LBUTTONDOWN: {
            int x = GET_X_LPARAM(lParam), y = GET_Y_LPARAM(lParam);
            if (g_calibrationFullscreen) {
                HandleCalibrationMouseDown(hwnd, x, y);
                return 0;
            }
            CalibrationLayout layout = GetCalibrationLayout(hwnd);
            if (PtIn(layout.fullscreenButton, x, y)) { ToggleCalibrationFullscreen(); return 0; }
            if (PtIn(layout.libraryButton, x, y) || PtIn(layout.addLayerButton, x, y)) {
                ShowLibraryWindow();
                return 0;
            }
            if (PtIn(layout.presetButton, x, y)) { ShowPresetManagerWindow(); return 0; }
            for (int slot = 0; slot < layout.layerRows; ++slot) {
                int index = g_calibrationLayerScroll + slot;
                if (index >= (int)g_layers.size()) break;
                RECT rowRect = {layout.layerPanel.left + 10, layout.layerTop + slot * 54,
                    layout.layerPanel.right - 10, layout.layerTop + slot * 54 + 46};
                if (!PtIn(rowRect, x, y)) continue;
                if (x < rowRect.left + 34) {
                    g_layers[index].visible = !g_layers[index].visible;
                    RequestInteractiveRender(true);
                    SaveConfig();
                } else {
                    g_selectedLayer = index;
                    SyncGlobalsFromSelectedLayer();
                    UpdateEditControls();
                }
                InvalidateRect(hwnd, nullptr, FALSE);
                if (g_hwndPreview) InvalidateRect(g_hwndPreview, nullptr, FALSE);
                return 0;
            }
            for (int row = 0; row < 8; ++row) {
                RECT track = {layout.trackX, layout.rowY[row] - 14,
                    layout.trackX + layout.trackW, layout.rowY[row] + 14};
                RECT minus = {layout.minusX, layout.rowY[row] - 14,
                    layout.minusX + 24, layout.rowY[row] + 14};
                RECT plus = {layout.plusX, layout.rowY[row] - 14,
                    layout.plusX + 24, layout.rowY[row] + 14};
                if (PtIn(minus, x, y) || PtIn(plus, x, y)) {
                    StepCalibrationParameter(row, PtIn(plus, x, y) ? 1 : -1);
                    InvalidateRect(hwnd, nullptr, FALSE);
                    return 0;
                }
                if (PtIn(track, x, y)) {
                    g_calibrationDraggingRow = row;
                    SetCapture(hwnd);
                    UpdateCalibrationParameter(hwnd, row, x);
                    return 0;
                }
            }
            return 0;
        }
        case WM_MOUSEMOVE:
            if (HandleCalibrationMouseMove(hwnd, GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam))) return 0;
            return 0;
        case WM_LBUTTONUP:
            HandleCalibrationMouseUp(hwnd);
            return 0;
        case WM_CAPTURECHANGED:
            g_calibrationDraggingRow = -1;
            g_fullscreenDraggingPanel = 0;
            return 0;
        case WM_MOUSEWHEEL:
            HandleCalibrationMouseWheel(hwnd, GET_WHEEL_DELTA_WPARAM(wParam));
            return 0;
        case WM_KEYDOWN:
            if (wParam == VK_F11) { ToggleCalibrationFullscreen(); return 0; }
            if (wParam == VK_ESCAPE) {
                if (g_calibrationFullscreen) ToggleCalibrationFullscreen();
                else CloseCalibrationWindow();
                return 0;
            }
            break;
        case WM_SYSKEYDOWN:
            if (wParam == VK_RETURN && (GetKeyState(VK_MENU) & 0x8000)) {
                ToggleCalibrationFullscreen();
                return 0;
            }
            break;
        case WM_CLOSE:
            CloseCalibrationWindow();
            return 0;
        case WM_DESTROY:
            g_hwndPixelPreview = nullptr;
            g_bPixelPreviewVisible = false;
            g_calibrationActive = false;
            g_calibrationFullscreen = false;
            return 0;
    }
    return DefWindowProc(hwnd, msg, wParam, lParam);
}

struct LibraryLayout {
    RECT content = {};
    RECT primaryTabs = {};
    RECT secondaryTabs = {};
    RECT importButton = {};
    RECT dropZone = {};
    int gridTop = 0;
};

static LibraryLayout GetLibraryLayout(HWND hwnd) {
    RECT client = {};
    GetClientRect(hwnd, &client);
    bool integrated = hwnd == g_hwndPreview;
    UI::ShellLayout shell = UI::GetShellLayout(hwnd);
    LibraryLayout layout;
    layout.content = integrated ? shell.content : RECT{24, 66, client.right - 24, client.bottom - 20};
    int primaryTop = integrated ? shell.header.bottom + 4 : layout.content.top + 48;
    layout.primaryTabs = {layout.content.left, primaryTop,
        layout.content.right, primaryTop + 40};
    if (g_currentTabIndex == 0) {
        layout.secondaryTabs = {layout.content.left, layout.primaryTabs.bottom + 8,
            layout.content.right, layout.primaryTabs.bottom + 42};
        layout.gridTop = layout.secondaryTabs.bottom + 16;
    } else {
        int toolbarTop = layout.primaryTabs.bottom + 14;
        int buttonWidth = std::min(168, std::max(136, (int)(layout.content.right - layout.content.left) / 4));
        layout.importButton = {layout.content.left, toolbarTop,
            layout.content.left + buttonWidth, toolbarTop + 42};
        layout.dropZone = {layout.importButton.right + 12, toolbarTop,
            layout.content.right, toolbarTop + 42};
        layout.gridTop = layout.importButton.bottom + 16;
    }
    return layout;
}

static bool LibraryItemMatches(int index) {
    if (index < 0 || index >= (int)g_crosshairs.size()) return false;
    const CrosshairInfo& item = g_crosshairs[index];
    if (g_currentTabIndex == 1) return item.custom;
    if (item.custom || g_currentSubcategoryIndex < 0 ||
        g_currentSubcategoryIndex >= (int)g_defaultSubgroups.size()) return false;
    return item.group == g_defaultSubgroups[g_currentSubcategoryIndex];
}

bool HandleLibraryCategoryClick(HWND hwnd, int x, int y) {
    LibraryLayout layout = GetLibraryLayout(hwnd);
    if (PtIn(layout.primaryTabs, x, y)) {
        int width = std::max(1L, layout.primaryTabs.right - layout.primaryTabs.left);
        int index = std::min(1, std::max(0, (int)((x - layout.primaryTabs.left) * 2 / width)));
        g_currentTabIndex = index;
        g_libraryScroll = 0;
        InvalidateRect(hwnd, nullptr, FALSE);
        return true;
    }
    if (g_currentTabIndex == 0 && PtIn(layout.secondaryTabs, x, y)) {
        int count = (int)g_defaultSubgroups.size();
        int width = std::max(1L, layout.secondaryTabs.right - layout.secondaryTabs.left);
        int index = std::min(count - 1, std::max(0,
            (int)((x - layout.secondaryTabs.left) * count / width)));
        g_currentSubcategoryIndex = index;
        g_libraryScroll = 0;
        InvalidateRect(hwnd, nullptr, FALSE);
        return true;
    }
    return false;
}

bool HandleLibraryImportClick(HWND hwnd, int x, int y) {
    if (g_currentTabIndex != 1) return false;
    LibraryLayout layout = GetLibraryLayout(hwnd);
    if (!PtIn(layout.importButton, x, y)) return false;
    ChooseAndImportCustomCrosshairs(hwnd);
    return true;
}

void PaintLibraryWindow(Graphics& graphics, HWND hwnd) {
    RECT client = {};
    GetClientRect(hwnd, &client);
    bool integrated = hwnd == g_hwndPreview;
    UI::ShellLayout shell = UI::GetShellLayout(hwnd);
    LibraryLayout layout = GetLibraryLayout(hwnd);
    UI::DrawWindowBackground(graphics, client);
    if (integrated) {
        SolidBrush header(UI::ChromeColor(UI::TOPBAR));
        graphics.FillRectangle(&header, shell.header.left, 0,
            shell.header.right - shell.header.left, shell.header.bottom);
        Pen headerLine(UI::BORDER, 1);
        graphics.DrawLine(&headerLine, (INT)shell.header.left, (INT)shell.header.bottom - 1,
            (INT)shell.header.right, (INT)shell.header.bottom - 1);
        UI::DrawSidebar(graphics, shell, g_activePanel);
    }
    Font title(UI::FONT, 18, FontStyleBold);
    SolidBrush text(UI::TEXT), muted(UI::TEXT_MUTED);
    graphics.DrawString(L"资源库", -1, &title,
        PointF((REAL)(integrated ? shell.header.left + 22 : 24), 18), &text);
    if (integrated) {
        Font hint(UI::FONT, 8, FontStyleRegular);
        graphics.DrawString(L"单击添加为新图层，右键删除自定义资源", -1, &hint,
            PointF((REAL)shell.header.left + 170, 27), &muted);
    }

    int primaryWidth = (layout.primaryTabs.right - layout.primaryTabs.left) / 2;
    for (int i = 0; i < 2; ++i) {
        RECT tab = {layout.primaryTabs.left + i * primaryWidth, layout.primaryTabs.top,
            i == 1 ? layout.primaryTabs.right : layout.primaryTabs.left + (i + 1) * primaryWidth,
            layout.primaryTabs.bottom};
        if (i == g_currentTabIndex) {
            SolidBrush selected(UI::SURFACE_ALT), accent(UI::ACCENT);
            graphics.FillRectangle(&selected, (INT)tab.left, (INT)tab.top,
                (INT)(tab.right - tab.left), (INT)(tab.bottom - tab.top));
            graphics.FillRectangle(&accent, (INT)tab.left, (INT)tab.bottom - 2,
                (INT)(tab.right - tab.left), 2);
        }
        Font font(UI::FONT, 9, i == g_currentTabIndex ? FontStyleBold : FontStyleRegular);
        SolidBrush brush(i == g_currentTabIndex ? UI::TEXT : UI::TEXT_MUTED);
        StringFormat format; format.SetAlignment(StringAlignmentCenter); format.SetLineAlignment(StringAlignmentCenter);
        graphics.DrawString(g_tabGroups[i].c_str(), -1, &font,
            RectF((REAL)tab.left, (REAL)tab.top, (REAL)(tab.right - tab.left), (REAL)(tab.bottom - tab.top)),
            &format, &brush);
    }
    Pen line(UI::BORDER, 1);
    graphics.DrawLine(&line, (INT)layout.primaryTabs.left, (INT)layout.primaryTabs.bottom,
        (INT)layout.primaryTabs.right, (INT)layout.primaryTabs.bottom);

    if (g_currentTabIndex == 0) {
        int count = (int)g_defaultSubgroups.size();
        int tabWidth = (layout.secondaryTabs.right - layout.secondaryTabs.left) / count;
        for (int i = 0; i < count; ++i) {
            RECT tab = {layout.secondaryTabs.left + i * tabWidth, layout.secondaryTabs.top,
                i == count - 1 ? layout.secondaryTabs.right : layout.secondaryTabs.left + (i + 1) * tabWidth,
                layout.secondaryTabs.bottom};
            bool selected = i == g_currentSubcategoryIndex;
            if (selected) { SolidBrush fill(UI::ACCENT_SOFT); graphics.FillRectangle(&fill,
                (INT)tab.left, (INT)tab.top, (INT)(tab.right - tab.left), (INT)(tab.bottom - tab.top)); }
            Font font(UI::FONT, 8, selected ? FontStyleBold : FontStyleRegular);
            SolidBrush brush(selected ? UI::ACCENT : UI::TEXT_MUTED);
            StringFormat format; format.SetAlignment(StringAlignmentCenter); format.SetLineAlignment(StringAlignmentCenter);
            graphics.DrawString(g_defaultSubgroups[i].c_str(), -1, &font,
                RectF((REAL)tab.left, (REAL)tab.top, (REAL)(tab.right - tab.left), (REAL)(tab.bottom - tab.top)),
                &format, &brush);
        }
    } else {
        DrawIconCommandButton(graphics, layout.importButton, UI::IconId::Import, L"导入图片", true);

        GraphicsPath dropPath;
        UI::RoundedRect(dropPath, (REAL)layout.dropZone.left, (REAL)layout.dropZone.top,
            (REAL)(layout.dropZone.right - layout.dropZone.left),
            (REAL)(layout.dropZone.bottom - layout.dropZone.top), 6.0f);
        SolidBrush dropFill(UI::ChromeColor(UI::SURFACE, 176));
        Pen dropBorder(UI::BORDER, 1.0f);
        dropBorder.SetDashStyle(DashStyleDash);
        graphics.FillPath(&dropFill, &dropPath);
        graphics.DrawPath(&dropBorder, &dropPath);
        RECT dropIcon = {layout.dropZone.left + 12, layout.dropZone.top + 9,
            layout.dropZone.left + 36, layout.dropZone.bottom - 9};
        UI::DrawIcon(graphics, UI::IconId::Import, dropIcon, UI::TEXT_MUTED, 1.5f);
        Font dropFont(UI::FONT, 8, FontStyleRegular);
        SolidBrush dropText(UI::TEXT_MUTED);
        StringFormat dropFormat;
        dropFormat.SetLineAlignment(StringAlignmentCenter);
        graphics.DrawString(L"将图片拖放到此处，可一次导入多张", -1, &dropFont,
            RectF((REAL)layout.dropZone.left + 44, (REAL)layout.dropZone.top,
                (REAL)(layout.dropZone.right - layout.dropZone.left - 54),
                (REAL)(layout.dropZone.bottom - layout.dropZone.top)), &dropFormat, &dropText);
    }

    int available = layout.content.right - layout.content.left;
    int columns = std::max(2, available / 152), gap = 12;
    int itemWidth = (available - gap * (columns - 1)) / columns, itemHeight = 112;
    int visibleRows = std::max(1, (int)(layout.content.bottom - layout.gridTop) / (itemHeight + gap));
    int totalItems = 0;
    for (int i = 0; i < (int)g_crosshairs.size(); ++i) if (LibraryItemMatches(i)) ++totalItems;
    int maxScroll = std::max(0, (totalItems + columns - 1) / columns - visibleRows);
    g_libraryScroll = std::max(0, std::min(g_libraryScroll, maxScroll));
    int item = 0;
    for (int i = 0; i < (int)g_crosshairs.size(); ++i) {
        if (!LibraryItemMatches(i)) continue;
        int logicalRow = item / columns, column = item % columns, row = logicalRow - g_libraryScroll;
        ++item;
        if (row < 0 || row >= visibleRows) continue;
        RECT card = {layout.content.left + column * (itemWidth + gap), layout.gridTop + row * (itemHeight + gap),
            layout.content.left + column * (itemWidth + gap) + itemWidth,
            layout.gridTop + row * (itemHeight + gap) + itemHeight};
        GraphicsPath cardPath;
        UI::RoundedRect(cardPath, (REAL)card.left, (REAL)card.top, (REAL)itemWidth, (REAL)itemHeight, 6.0f);
        bool selected = i == g_selectedLibraryIndex;
        SolidBrush fill(selected ? UI::SURFACE_ALT : UI::SURFACE);
        Pen border(selected ? UI::ACCENT : UI::BORDER, selected ? 1.5f : 1.0f);
        graphics.FillPath(&fill, &cardPath); graphics.DrawPath(&border, &cardPath);
        Image* image = GetPreviewImage(g_crosshairs[i].path, GetLibraryImage(g_crosshairs[i].path));
        if (image) {
            int iw = image->GetWidth(), ih = image->GetHeight();
            float scale = std::min((float)(itemWidth - 28) / iw, 62.0f / ih);
            int dw = std::max(1, (int)(iw * scale)), dh = std::max(1, (int)(ih * scale));
            int dx = card.left + (itemWidth - dw) / 2, dy = card.top + 10 + (62 - dh) / 2;
            if (g_crosshairs[i].tintable) DrawColoredImage(graphics, image, dx, dy, dw, dh,
                g_currentCrosshairColor);
            else graphics.DrawImage(image, dx, dy, dw, dh);
        }
        std::wstring name = g_crosshairs[i].name;
        if (name.length() > 14) { name.resize(13); name += L"…"; }
        Font nameFont(UI::FONT, 8, FontStyleBold); SolidBrush nameBrush(UI::TEXT);
        StringFormat nameFormat; nameFormat.SetAlignment(StringAlignmentCenter);
        graphics.DrawString(name.c_str(), -1, &nameFont,
            RectF((REAL)card.left, (REAL)(card.bottom - 28), (REAL)itemWidth, 20), &nameFormat, &nameBrush);
    }
}

int HitLibraryItem(HWND hwnd, int x, int y) {
    LibraryLayout layout = GetLibraryLayout(hwnd);
    int available = layout.content.right - layout.content.left;
    int columns = std::max(2, available / 152), gap = 12;
    int itemWidth = (available - gap * (columns - 1)) / columns, itemHeight = 112, item = 0;
    for (int i = 0; i < (int)g_crosshairs.size(); ++i) {
        if (!LibraryItemMatches(i)) continue;
        int row = item / columns - g_libraryScroll, column = item % columns;
        RECT card = {layout.content.left + column * (itemWidth + gap), layout.gridTop + row * (itemHeight + gap),
            layout.content.left + column * (itemWidth + gap) + itemWidth,
            layout.gridTop + row * (itemHeight + gap) + itemHeight};
        if (PtIn(card, x, y)) return i;
        ++item;
    }
    return -1;
}

LRESULT CALLBACK LibraryWndProc(HWND hwnd,UINT msg,WPARAM wParam,LPARAM lParam){switch(msg){
    case WM_CREATE:DragAcceptFiles(hwnd,TRUE);return 0;
    case WM_PAINT:{PAINTSTRUCT ps;HDC dc=BeginPaint(hwnd,&ps);RECT client;GetClientRect(hwnd,&client);if(EnsureUIBackBuffer(dc,client.right,client.bottom)){Graphics g(g_uiBufferDC);g.SetSmoothingMode(g_inSizeMove?SmoothingModeHighSpeed:SmoothingModeHighQuality);g.SetInterpolationMode(g_inSizeMove?InterpolationModeBilinear:InterpolationModeHighQualityBicubic);g.SetTextRenderingHint(TextRenderingHintClearTypeGridFit);PaintLibraryWindow(g,hwnd);BitBlt(dc,ps.rcPaint.left,ps.rcPaint.top,ps.rcPaint.right-ps.rcPaint.left,ps.rcPaint.bottom-ps.rcPaint.top,g_uiBufferDC,ps.rcPaint.left,ps.rcPaint.top,SRCCOPY);}EndPaint(hwnd,&ps);return 0;}
    case WM_ERASEBKGND:return 1;
    case WM_ENTERSIZEMOVE:g_inSizeMove=true;return 0;
    case WM_EXITSIZEMOVE:g_inSizeMove=false;RedrawWindow(hwnd,nullptr,nullptr,RDW_INVALIDATE|RDW_UPDATENOW|RDW_NOERASE);UpdateOverlayZOrder();return 0;
    case WM_GETMINMAXINFO:{MINMAXINFO* m=(MINMAXINFO*)lParam;m->ptMinTrackSize.x=620;m->ptMinTrackSize.y=420;return 0;}
    case WM_LBUTTONDOWN:{int x=GET_X_LPARAM(lParam),y=GET_Y_LPARAM(lParam);if(HandleLibraryCategoryClick(hwnd,x,y))return 0;if(HandleLibraryImportClick(hwnd,x,y))return 0;int index=HitLibraryItem(hwnd,x,y);if(index>=0){g_selectedLibraryIndex=index;SendMessage(g_hwndCrosshair,WM_PREVIEW_SELECT,index,0);InvalidateRect(hwnd,nullptr,FALSE);}return 0;}
    case WM_DROPFILES:if(g_currentTabIndex==1)HandleCustomCrosshairDrop(hwnd,(HDROP)wParam);else{DragFinish((HDROP)wParam);MessageBoxW(hwnd,L"请先切换到“自定义”分类，再拖入图片。",L"导入图片",MB_OK|MB_ICONINFORMATION);}return 0;
    case WM_RBUTTONDOWN:{int index=HitLibraryItem(hwnd,GET_X_LPARAM(lParam),GET_Y_LPARAM(lParam));if(index>=0&&IsCustomCrosshair(index)){g_rightClickedCrosshairIndex=index;DeleteCustomCrosshair(index);InvalidateRect(hwnd,nullptr,FALSE);}return 0;}
    case WM_CLOSE:ShowWindow(hwnd,SW_HIDE);return 0;
    case WM_DESTROY:g_hwndLibrary=nullptr;return 0;}return DefWindowProc(hwnd,msg,wParam,lParam);}

void ShowLibraryWindow(){
    ShowPreviewWindow();
    SetMainPanel(UI::PanelId::Library);
}

void RefreshPresetManager(){g_presetManagerItems=ListPresets();std::sort(g_presetManagerItems.begin(),g_presetManagerItems.end());
    if(g_presetManagerSelection>=(int)g_presetManagerItems.size())g_presetManagerSelection=(int)g_presetManagerItems.size()-1;
    if(g_presetManagerSelection<0&&!g_presetManagerItems.empty())g_presetManagerSelection=0;
    if(g_presetManagerSelection>=0){g_currentPresetName=g_presetManagerItems[g_presetManagerSelection];if(g_hPresetManagerEdit)SetWindowText(g_hPresetManagerEdit,g_currentPresetName.c_str());if(g_hEditPresetName){g_bUpdatingEdits=true;SetWindowText(g_hEditPresetName,g_currentPresetName.c_str());g_bUpdatingEdits=false;}}
    if(g_hwndPresetManager)InvalidateRect(g_hwndPresetManager,nullptr,FALSE);}

std::wstring PresetManagerName(){if(!g_hPresetManagerEdit)return L"";int length=GetWindowTextLength(g_hPresetManagerEdit);std::wstring value(length+1,L'\0');GetWindowText(g_hPresetManagerEdit,&value[0],length+1);value.resize(length);
    size_t first=value.find_first_not_of(L" \t\r\n"),last=value.find_last_not_of(L" \t\r\n");return first==std::wstring::npos?L"":value.substr(first,last-first+1);}

void PaintPresetManager(Graphics& graphics,HWND hwnd){RECT client;GetClientRect(hwnd,&client);bool integrated=hwnd==g_hwndPreview;UI::ShellLayout shell=UI::GetShellLayout(hwnd);RECT content=integrated?shell.content:RECT{24,66,client.right-24,client.bottom-20};UI::DrawWindowBackground(graphics,client);
    if(integrated){SolidBrush header(UI::ChromeColor(UI::TOPBAR));graphics.FillRectangle(&header,(INT)shell.header.left,0,(INT)(shell.header.right-shell.header.left),(INT)shell.header.bottom);Pen hl(UI::BORDER,1);graphics.DrawLine(&hl,(INT)shell.header.left,(INT)shell.header.bottom-1,(INT)shell.header.right,(INT)shell.header.bottom-1);UI::DrawSidebar(graphics,shell,g_activePanel);}
    Font title(UI::FONT,18,FontStyleBold);SolidBrush text(UI::TEXT);graphics.DrawString(L"预设管理",-1,&title,PointF((REAL)(integrated?shell.header.left+22:24),18),&text);SolidBrush muted(UI::TEXT_MUTED);
    UI::SectionLabel(graphics,L"名称",L"新建或重命名",content.left,content.top+6);
    int listTop=content.top+94,listBottom=content.bottom-62;GraphicsPath panel;UI::RoundedRect(panel,(REAL)content.left,(float)listTop,(REAL)(content.right-content.left),(float)(listBottom-listTop),6);SolidBrush surface(UI::SURFACE);Pen border(UI::BORDER,1);graphics.FillPath(&surface,&panel);graphics.DrawPath(&border,&panel);
    int visible=std::max(1,(listBottom-listTop)/46);g_presetManagerScroll=std::max(0,std::min(g_presetManagerScroll,std::max(0,(int)g_presetManagerItems.size()-visible)));
    for(int row=0;row<visible;++row){int index=g_presetManagerScroll+row;if(index>=(int)g_presetManagerItems.size())break;RECT rr={content.left+1,listTop+row*46,content.right-1,listTop+(row+1)*46};if(index==g_presetManagerSelection){SolidBrush selected(UI::SURFACE_ALT);graphics.FillRectangle(&selected,(INT)rr.left,(INT)rr.top,(INT)(rr.right-rr.left),(INT)(rr.bottom-rr.top));SolidBrush accent(UI::ACCENT);graphics.FillRectangle(&accent,(INT)rr.left,(INT)rr.top,3,(INT)(rr.bottom-rr.top));}
        Font name(UI::FONT,10,index==g_presetManagerSelection?FontStyleBold:FontStyleRegular);SolidBrush nb(index==g_presetManagerSelection?UI::TEXT:UI::TEXT_MUTED);graphics.DrawString(g_presetManagerItems[index].c_str(),-1,&name,PointF((REAL)content.left+16,(float)(rr.top+11)),&nb);
        std::wstring path=g_presetsDir+L"\\"+g_presetManagerItems[index]+L".ini";int layers=GetPrivateProfileInt(L"Settings",L"LayerCount",1,path.c_str());std::wstring info=std::to_wstring(layers)+L" 个图层";Font inf(UI::FONT,8,FontStyleRegular);graphics.DrawString(info.c_str(),-1,&inf,PointF((float)(content.right-104),(float)(rr.top+13)),&muted);}
    int gap=10,buttonW=(content.right-content.left-gap*3)/4,buttonY=content.bottom-44;const wchar_t* labels[4]={L"保存当前",L"应用",L"重命名",L"删除"};const UI::IconId icons[4]={UI::IconId::Save,UI::IconId::Apply,UI::IconId::Rename,UI::IconId::Delete};for(int i=0;i<4;++i){RECT b={content.left+i*(buttonW+gap),buttonY,content.left+i*(buttonW+gap)+buttonW,content.bottom};DrawIconCommandButton(graphics,b,icons[i],labels[i],i==0,i==3);}}

void LayoutPresetManager(HWND hwnd){if(!g_hPresetManagerEdit)return;RECT client;GetClientRect(hwnd,&client);MoveWindow(g_hPresetManagerEdit,24,86,std::max(120,(int)client.right-48),24,!g_inSizeMove);}

LRESULT CALLBACK PresetManagerWndProc(HWND hwnd,UINT msg,WPARAM wParam,LPARAM lParam){switch(msg){
    case WM_CREATE:g_hPresetManagerEdit=CreateWindowEx(0,L"EDIT",L"",WS_CHILD|WS_VISIBLE|WS_BORDER|ES_AUTOHSCROLL,24,86,400,24,hwnd,(HMENU)5001,g_hInst,nullptr);if(g_uiEditFont)SendMessage(g_hPresetManagerEdit,WM_SETFONT,(WPARAM)g_uiEditFont,TRUE);RefreshPresetManager();return 0;
    case WM_SIZE:LayoutPresetManager(hwnd);if(!g_inSizeMove)InvalidateRect(hwnd,nullptr,FALSE);return 0;
    case WM_ENTERSIZEMOVE:g_inSizeMove=true;return 0;
    case WM_EXITSIZEMOVE:g_inSizeMove=false;LayoutPresetManager(hwnd);RedrawWindow(hwnd,nullptr,nullptr,RDW_INVALIDATE|RDW_UPDATENOW|RDW_NOERASE);UpdateOverlayZOrder();return 0;
    case WM_PAINT:{PAINTSTRUCT ps;HDC dc=BeginPaint(hwnd,&ps);RECT client;GetClientRect(hwnd,&client);if(EnsureUIBackBuffer(dc,client.right,client.bottom)){Graphics g(g_uiBufferDC);g.SetSmoothingMode(g_inSizeMove?SmoothingModeHighSpeed:SmoothingModeHighQuality);g.SetTextRenderingHint(TextRenderingHintClearTypeGridFit);PaintPresetManager(g,hwnd);BitBlt(dc,ps.rcPaint.left,ps.rcPaint.top,ps.rcPaint.right-ps.rcPaint.left,ps.rcPaint.bottom-ps.rcPaint.top,g_uiBufferDC,ps.rcPaint.left,ps.rcPaint.top,SRCCOPY);}EndPaint(hwnd,&ps);return 0;}
    case WM_ERASEBKGND:return 1;
    case WM_CTLCOLOREDIT:{HDC dc=(HDC)wParam;SetTextColor(dc,RGB(240,243,245));SetBkColor(dc,RGB(30,34,37));static HBRUSH brush=CreateSolidBrush(RGB(30,34,37));return(LRESULT)brush;}
    case WM_GETMINMAXINFO:{MINMAXINFO* m=(MINMAXINFO*)lParam;m->ptMinTrackSize.x=480;m->ptMinTrackSize.y=400;return 0;}
    case WM_MOUSEWHEEL:{int delta=GET_WHEEL_DELTA_WPARAM(wParam);g_presetManagerScroll=std::max(0,g_presetManagerScroll+(delta<0?1:-1));InvalidateRect(hwnd,nullptr,FALSE);return 0;}
    case WM_LBUTTONDOWN:{RECT client;GetClientRect(hwnd,&client);int x=GET_X_LPARAM(lParam),y=GET_Y_LPARAM(lParam),listTop=116,listBottom=client.bottom-78;if(y>=listTop&&y<listBottom){int index=g_presetManagerScroll+(y-listTop)/46;if(index>=0&&index<(int)g_presetManagerItems.size()){g_presetManagerSelection=index;SetWindowText(g_hPresetManagerEdit,g_presetManagerItems[index].c_str());InvalidateRect(hwnd,nullptr,FALSE);}return 0;}int gap=8,bw=(client.right-48-gap*3)/4,by=client.bottom-58;for(int i=0;i<4;++i){RECT b={24+i*(bw+gap),by,24+i*(bw+gap)+bw,client.bottom-22};if(!PtIn(b,x,y))continue;std::wstring name=PresetManagerName();if(i==0){if(name.empty()){MessageBox(hwnd,L"请输入预设名称。",L"预设管理",MB_OK|MB_ICONINFORMATION);return 0;}SavePreset(name);g_currentPresetName=name;RefreshPresetManager();}
            else if(i==1){std::wstring target=g_presetManagerSelection>=0?g_presetManagerItems[g_presetManagerSelection]:name;if(!target.empty()&&LoadPreset(target)){g_currentPresetName=target;UpdateEditControls();InvalidateRect(g_hwndPreview,nullptr,FALSE);}}
            else if(i==2){if(g_presetManagerSelection>=0&&!name.empty()){std::wstring old=g_presetManagerItems[g_presetManagerSelection];RenamePreset(old,name);g_currentPresetName=name;RefreshPresetManager();}}
            else if(i==3){if(g_presetManagerSelection>=0){std::wstring target=g_presetManagerItems[g_presetManagerSelection];if(MessageBox(hwnd,(L"删除预设「"+target+L"」？").c_str(),L"确认删除",MB_YESNO|MB_ICONQUESTION)==IDYES){DeletePreset(target);g_presetManagerSelection=-1;RefreshPresetManager();}}}return 0;}return 0;}
    case WM_CLOSE:ShowWindow(hwnd,SW_HIDE);return 0;
    case WM_DESTROY:g_hPresetManagerEdit=nullptr;g_hwndPresetManager=nullptr;return 0;}return DefWindowProc(hwnd,msg,wParam,lParam);}

void ShowPresetManagerWindow(){
    ShowPreviewWindow();
    SetMainPanel(UI::PanelId::Presets);
}

struct SettingsLayout {
    RECT navigation = {};
    RECT navigationTabs[3] = {};
    RECT viewport = {};
    RECT closeBehavior[2] = {};
    RECT hotkeyBoxes[HOTKEY_ACTION_COUNT] = {};
    RECT restoreHotkeys = {};
    RECT themeCards[10] = {};
    RECT colorButtons[4] = {};
    RECT chooseBackground = {};
    RECT clearBackground = {};
    RECT opacityTrack = {};
    RECT blurTrack = {};
    int generalSectionY = 0;
    int closeItemY = 0;
    int shortcutSectionY = 0;
    int themeSectionY = 0;
    int presetThemeY = 0;
    int customSectionY = 0;
    int colorSectionY = 0;
    int backgroundSectionY = 0;
    int maxScroll = 0;
};

constexpr int SETTINGS_CONTENT_HEIGHT = 1016;

static SettingsLayout GetSettingsLayout(HWND hwnd, float scrollOverride = -1.0f) {
    UI::ShellLayout shell = UI::GetShellLayout(hwnd);
    SettingsLayout layout;
    int contentWidth = shell.content.right - shell.content.left;
    int gap = 10;
    layout.navigation = {shell.content.left, shell.content.top,
        shell.content.right, shell.content.top + 42};
    int navigationWidth = (layout.navigation.right - layout.navigation.left) / 3;
    for (int index = 0; index < 3; ++index) {
        layout.navigationTabs[index] = {layout.navigation.left + index * navigationWidth,
            layout.navigation.top, index == 2 ? layout.navigation.right
                : layout.navigation.left + (index + 1) * navigationWidth,
            layout.navigation.bottom};
    }
    layout.viewport = {shell.content.left, layout.navigation.bottom + 10,
        shell.content.right, shell.content.bottom};
    layout.maxScroll = std::max(0, SETTINGS_CONTENT_HEIGHT -
        (int)(layout.viewport.bottom - layout.viewport.top));
    float effectiveScroll = scrollOverride >= 0.0f ? scrollOverride : g_settingsScroll;
    int base = layout.viewport.top - (int)std::round(std::max(0.0f,
        std::min((float)layout.maxScroll, effectiveScroll)));

    layout.generalSectionY = base + 12;
    layout.closeItemY = base + 54;
    int choiceTop = base + 82;
    layout.closeBehavior[0] = {shell.content.left, choiceTop,
        shell.content.right, choiceTop + 50};
    layout.closeBehavior[1] = {shell.content.left, choiceTop + 58,
        shell.content.right, choiceTop + 108};

    layout.shortcutSectionY = base + 242;
    for (int index = 0; index < HOTKEY_ACTION_COUNT; ++index) {
        int top = layout.shortcutSectionY + 42 + index * 58;
        layout.hotkeyBoxes[index] = {shell.content.left, top, shell.content.right, top + 50};
    }
    layout.restoreHotkeys = {shell.content.right - 166, layout.shortcutSectionY + 222,
        shell.content.right, layout.shortcutSectionY + 258};

    layout.themeSectionY = base + 548;
    layout.presetThemeY = layout.themeSectionY + 42;
    int cardWidth = std::max(112, (contentWidth - gap * 4) / 5);
    int cardTop = layout.themeSectionY + 68;
    for (int i = 0; i < UI::PresetThemeCount(); ++i) {
        int column = i % 5, row = i / 5;
        int left = shell.content.left + column * (cardWidth + gap);
        layout.themeCards[i] = {left, cardTop + row * 58, left + cardWidth, cardTop + row * 58 + 50};
    }
    layout.customSectionY = layout.themeSectionY + 220;
    layout.colorSectionY = layout.themeSectionY + 258;
    int colorWidth = std::max(120, (contentWidth - gap * 3) / 4);
    for (int i = 0; i < 4; ++i) {
        int left = shell.content.left + i * (colorWidth + gap);
        layout.colorButtons[i] = {left, layout.colorSectionY + 28, left + colorWidth, layout.colorSectionY + 68};
    }
    layout.backgroundSectionY = layout.themeSectionY + 362;
    layout.chooseBackground = {shell.content.left, layout.backgroundSectionY + 28,
        shell.content.left + 150, layout.backgroundSectionY + 64};
    layout.clearBackground = {shell.content.left + 160, layout.backgroundSectionY + 28,
        shell.content.left + 278, layout.backgroundSectionY + 64};
    int trackLeft = shell.content.left + 400;
    int trackRight = std::max(trackLeft + 180, (int)shell.content.right - 74);
    layout.opacityTrack = {trackLeft, layout.backgroundSectionY + 30, trackRight, layout.backgroundSectionY + 52};
    layout.blurTrack = {trackLeft, layout.backgroundSectionY + 70, trackRight, layout.backgroundSectionY + 92};
    return layout;
}

static void ScrollSettingsTo(HWND hwnd, float target, bool animate) {
    SettingsLayout layout = GetSettingsLayout(hwnd);
    g_settingsScrollTarget = std::max(0.0f, std::min((float)layout.maxScroll, target));
    if (!animate) {
        g_settingsScroll = g_settingsScrollTarget;
        KillTimer(hwnd, TIMER_SETTINGS_SCROLL);
        InvalidateRect(hwnd, &layout.viewport, FALSE);
        return;
    }
    g_settingsScrollStart = g_settingsScroll;
    g_settingsScrollAnimationStarted = GetTickCount64();
    SetTimer(hwnd, TIMER_SETTINGS_SCROLL, 16, nullptr);
}

static void ApplyWindowAppearance(HWND hwnd) {
    InvalidateSettingsRenderCache();
    HBRUSH replacement = CreateSolidBrush(RGB(UI::SURFACE_ALT.GetR(),
        UI::SURFACE_ALT.GetG(), UI::SURFACE_ALT.GetB()));
    if (g_uiEditBrush) DeleteObject(g_uiEditBrush);
    g_uiEditBrush = replacement;
    BOOL darkMode = UI::IsLightTheme() ? FALSE : TRUE;
    DwmSetWindowAttribute(hwnd, 20, &darkMode, sizeof(darkMode));
    RedrawWindow(hwnd, nullptr, nullptr, RDW_INVALIDATE | RDW_UPDATENOW | RDW_NOERASE);
    RefreshVisibleEditControls();
}

static bool ChooseThemeColor(HWND hwnd, int colorIndex) {
    Color colors[4] = {UI::CustomTopColor(), UI::CustomSidebarColor(),
        UI::CustomBodyColor(), UI::CustomTextColor()};
    static COLORREF customPalette[16] = {};
    CHOOSECOLORW chooser = {};
    chooser.lStructSize = sizeof(chooser);
    chooser.hwndOwner = hwnd;
    chooser.rgbResult = RGB(colors[colorIndex].GetR(), colors[colorIndex].GetG(), colors[colorIndex].GetB());
    chooser.lpCustColors = customPalette;
    chooser.Flags = CC_FULLOPEN | CC_RGBINIT;
    if (!ChooseColorW(&chooser)) return false;
    colors[colorIndex] = Color(255, GetRValue(chooser.rgbResult), GetGValue(chooser.rgbResult),
        GetBValue(chooser.rgbResult));
    UI::ApplyCustomTheme(colors[0], colors[1], colors[2], colors[3]);
    ApplyWindowAppearance(hwnd);
    return true;
}

static bool ChooseBackgroundImage(HWND hwnd) {
    wchar_t path[32768] = {};
    std::wstring current = UI::BackgroundImagePath();
    if (!current.empty() && current.size() < _countof(path)) wcscpy_s(path, current.c_str());
    OPENFILENAMEW dialog = {};
    dialog.lStructSize = sizeof(dialog);
    dialog.hwndOwner = hwnd;
    dialog.lpstrFile = path;
    dialog.nMaxFile = _countof(path);
    dialog.lpstrFilter = L"图片文件\0*.png;*.jpg;*.jpeg;*.bmp;*.gif;*.tif;*.tiff;*.ico\0"
        L"PNG 图片\0*.png\0JPEG 图片\0*.jpg;*.jpeg\0位图\0*.bmp\0GIF 图片\0*.gif\0"
        L"TIFF 图片\0*.tif;*.tiff\0图标文件\0*.ico\0所有文件\0*.*\0\0";
    dialog.lpstrTitle = L"选择窗口背景图片";
    dialog.Flags = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST | OFN_HIDEREADONLY;
    if (!GetOpenFileNameW(&dialog)) return false;
    if (!UI::LoadBackgroundImage(path)) {
        MessageBoxW(hwnd, L"无法读取这张图片。请确认文件未损坏，并使用 PNG、JPG、BMP、GIF、TIFF 或 ICO 格式。",
            L"背景图片", MB_OK | MB_ICONWARNING);
        return false;
    }
    return true;
}

static void DrawSettingsButton(Graphics& graphics, const RECT& rect, const wchar_t* label, bool enabled = true) {
    GraphicsPath path;
    UI::RoundedRect(path, (REAL)rect.left, (REAL)rect.top, (REAL)(rect.right - rect.left),
        (REAL)(rect.bottom - rect.top), 6.0f);
    SolidBrush fill(enabled ? UI::SURFACE_ALT : UI::SURFACE);
    Pen border(UI::BORDER, 1.0f);
    graphics.FillPath(&fill, &path);
    graphics.DrawPath(&border, &path);
    Font font(UI::FONT, 9, FontStyleBold);
    SolidBrush text(enabled ? UI::TEXT : UI::TEXT_MUTED);
    StringFormat format;
    format.SetAlignment(StringAlignmentCenter);
    format.SetLineAlignment(StringAlignmentCenter);
    graphics.DrawString(label, -1, &font,
        RectF((REAL)rect.left, (REAL)rect.top, (REAL)(rect.right - rect.left), (REAL)(rect.bottom - rect.top)),
        &format, &text);
}

static void DrawSettingsSubsectionLabel(Graphics& graphics, const wchar_t* title,
    const wchar_t* detail, int x, int y) {
    Font titleFont(UI::FONT, 9, FontStyleBold);
    Font detailFont(UI::FONT, 7, FontStyleRegular);
    SolidBrush titleBrush(UI::TEXT);
    SolidBrush detailBrush(UI::TEXT_MUTED);
    graphics.DrawString(title, -1, &titleFont, PointF((REAL)x, (REAL)y), &titleBrush);
    if (detail && detail[0]) {
        graphics.DrawString(detail, -1, &detailFont, PointF((REAL)x + 92, (REAL)y + 2), &detailBrush);
    }
}

static void DrawHotkeyBox(Graphics& graphics, const RECT& rect, int action) {
    bool capturing = g_hotkeyCapture == action;
    bool registered = g_hotkeyRegistered[action] || capturing;
    GraphicsPath path;
    UI::RoundedRect(path, (REAL)rect.left, (REAL)rect.top, (REAL)(rect.right - rect.left),
        (REAL)(rect.bottom - rect.top), 6.0f);
    SolidBrush fill(capturing ? UI::ACCENT_SOFT : UI::SURFACE);
    Pen border(capturing ? UI::ACCENT : registered ? UI::BORDER : UI::DANGER,
        capturing ? 2.0f : 1.0f);
    graphics.FillPath(&fill, &path);
    graphics.DrawPath(&border, &path);

    const wchar_t* labels[HOTKEY_ACTION_COUNT] = {L"显示 / 隐藏准星", L"上一个预设", L"下一个预设"};
    Font labelFont(UI::FONT, 8, FontStyleRegular);
    Font keyFont(UI::FONT, 9, FontStyleBold);
    SolidBrush muted(UI::TEXT_MUTED);
    SolidBrush keyBrush(capturing ? UI::ACCENT : registered ? UI::TEXT : UI::DANGER);
    graphics.DrawString(labels[action], -1, &labelFont,
        PointF((REAL)rect.left + 12, (REAL)rect.top + 10), &muted);
    std::wstring value = capturing ? L"请按新的组合键..." : HotkeyBindingText(g_hotkeys[action]);
    StringFormat right;
    right.SetAlignment(StringAlignmentFar);
    right.SetLineAlignment(StringAlignmentCenter);
    right.SetTrimming(StringTrimmingEllipsisCharacter);
    graphics.DrawString(value.c_str(), -1, &keyFont,
        RectF((REAL)rect.left + 108, (REAL)rect.top,
            (REAL)(rect.right - rect.left - 120), (REAL)(rect.bottom - rect.top)), &right, &keyBrush);
}

static void DrawSettingsScrollableContent(Graphics& graphics, const SettingsLayout& layout) {
    int contentLeft = layout.viewport.left;
    SolidBrush text(UI::TEXT);

    UI::SectionLabel(graphics, L"常规设置", L"控制主窗口与程序的基础行为",
        contentLeft, layout.generalSectionY);
    DrawSettingsSubsectionLabel(graphics, L"关闭主面板", L"选择点击标题栏关闭按钮后的行为",
        contentLeft, layout.closeItemY);
    const wchar_t* closeLabels[2] = {L"最小化到托盘", L"退出程序"};
    const wchar_t* closeDetails[2] = {L"关闭后继续在后台运行", L"关闭后完全结束 Crosshair Studio"};
    for (int index = 0; index < 2; ++index) {
        RECT option = layout.closeBehavior[index];
        bool selected = g_closeMainPanelExits == (index == 1);
        GraphicsPath optionPath;
        UI::RoundedRect(optionPath, (REAL)option.left, (REAL)option.top,
            (REAL)(option.right - option.left), (REAL)(option.bottom - option.top), 6.0f);
        SolidBrush optionFill(selected ? UI::ACCENT_SOFT : UI::SURFACE);
        Pen optionBorder(selected ? UI::ACCENT : UI::BORDER, selected ? 1.5f : 1.0f);
        graphics.FillPath(&optionFill, &optionPath);
        graphics.DrawPath(&optionBorder, &optionPath);
        Font optionTitle(UI::FONT, 9, FontStyleBold);
        Font optionDetail(UI::FONT, 7, FontStyleRegular);
        SolidBrush optionText(selected ? UI::ACCENT : UI::TEXT);
        SolidBrush optionMuted(UI::TEXT_MUTED);
        graphics.DrawString(closeLabels[index], -1, &optionTitle,
            PointF((REAL)option.left + 38, (REAL)option.top + 7), &optionText);
        graphics.DrawString(closeDetails[index], -1, &optionDetail,
            PointF((REAL)option.left + 38, (REAL)option.top + 25), &optionMuted);
        Pen radioPen(selected ? UI::ACCENT : UI::TEXT_MUTED, 1.5f);
        graphics.DrawEllipse(&radioPen, option.left + 14, option.top + 14, 16, 16);
        if (selected) {
            SolidBrush radioFill(UI::ACCENT);
            graphics.FillEllipse(&radioFill, option.left + 18, option.top + 18, 8, 8);
        }
    }

    UI::SectionLabel(graphics, L"快捷键", L"点击输入框后按下新的组合键；Esc 取消",
        contentLeft, layout.shortcutSectionY);
    for (int action = 0; action < HOTKEY_ACTION_COUNT; ++action) {
        DrawHotkeyBox(graphics, layout.hotkeyBoxes[action], action);
    }
    DrawSettingsButton(graphics, layout.restoreHotkeys, L"恢复默认快捷键");

    UI::SectionLabel(graphics, L"主题", L"预设主题与自定义外观设置",
        contentLeft, layout.themeSectionY);
    DrawSettingsSubsectionLabel(graphics, L"预设主题", L"选择一套完整的区域配色",
        contentLeft, layout.presetThemeY);
    for (int i = 0; i < UI::PresetThemeCount(); ++i) {
        RECT card = layout.themeCards[i];
        bool selected = static_cast<int>(UI::CurrentTheme()) == i;
        GraphicsPath path;
        UI::RoundedRect(path, (REAL)card.left, (REAL)card.top,
            (REAL)(card.right - card.left), (REAL)(card.bottom - card.top), 6.0f);
        SolidBrush surface(UI::SURFACE);
        Pen border(selected ? UI::ACCENT : UI::BORDER, selected ? 2.0f : 1.0f);
        graphics.FillPath(&surface, &path);
        graphics.DrawPath(&border, &path);
        Color top, sidebar, body;
        UI::ThemeSwatches(static_cast<UI::ThemeId>(i), top, sidebar, body);
        int swatchWidth = std::max(18, (int)(card.right - card.left - 32) / 3);
        Color samples[3] = {top, sidebar, body};
        for (int swatch = 0; swatch < 3; ++swatch) {
            SolidBrush color(samples[swatch]);
            graphics.FillRectangle(&color, card.left + 12 + swatch * swatchWidth,
                card.top + 8, swatchWidth - 3, 14);
        }
        Font nameFont(UI::FONT, 9, FontStyleBold);
        graphics.DrawString(UI::ThemeName(static_cast<UI::ThemeId>(i)), -1, &nameFont,
            PointF((REAL)card.left + 12, (REAL)card.top + 28), &text);
        if (selected) {
            RECT check = {card.right - 28, card.top + 26, card.right - 8, card.top + 46};
            UI::DrawIcon(graphics, UI::IconId::Check, check, UI::ACCENT, 2.0f);
        }
    }

    DrawSettingsSubsectionLabel(graphics, L"自定义", L"单独调整区域颜色与窗口图片背景",
        contentLeft, layout.customSectionY);
    DrawSettingsSubsectionLabel(graphics, L"区域颜色", L"分别调整顶部、侧栏、主体和文字；选择后自动切换到自定义主题",
        contentLeft, layout.colorSectionY);
    const wchar_t* colorNames[4] = {L"顶部窗口", L"左侧边栏", L"中间主体", L"文字颜色"};
    Color customColors[4] = {UI::CustomTopColor(), UI::CustomSidebarColor(),
        UI::CustomBodyColor(), UI::CustomTextColor()};
    for (int i = 0; i < 4; ++i) {
        RECT button = layout.colorButtons[i];
        DrawSettingsButton(graphics, button, colorNames[i]);
        SolidBrush swatch(customColors[i]);
        graphics.FillEllipse(&swatch, button.left + 12, button.top + 13, 20, 20);
    }

    DrawSettingsSubsectionLabel(graphics, L"图片背景", L"图片铺满整个窗口，文字和控件始终显示在背景之上",
        contentLeft, layout.backgroundSectionY);
    DrawSettingsButton(graphics, layout.chooseBackground,
        UI::HasBackgroundImage() ? L"更换背景图片" : L"选择背景图片");
    DrawSettingsButton(graphics, layout.clearBackground, L"清除背景", UI::HasBackgroundImage());
    Font small(UI::FONT, 8, FontStyleRegular);
    SolidBrush muted(UI::TEXT_MUTED);
    graphics.DrawString(L"透明度", -1, &small, PointF((REAL)layout.opacityTrack.left - 62,
        (REAL)layout.opacityTrack.top + 1), &muted);
    graphics.DrawString(L"模糊度", -1, &small, PointF((REAL)layout.blurTrack.left - 62,
        (REAL)layout.blurTrack.top + 1), &muted);
    DrawSliderControl(graphics, layout.opacityTrack.left, layout.opacityTrack.top + 7,
        layout.opacityTrack.right - layout.opacityTrack.left, UI::BackgroundOpacity() / 100.0f);
    DrawSliderControl(graphics, layout.blurTrack.left, layout.blurTrack.top + 7,
        layout.blurTrack.right - layout.blurTrack.left, UI::BackgroundBlur() / 30.0f);
    wchar_t value[32] = {};
    swprintf(value, 32, L"%d%%", UI::BackgroundOpacity());
    graphics.DrawString(value, -1, &small, PointF((REAL)layout.opacityTrack.right + 14,
        (REAL)layout.opacityTrack.top + 1), &text);
    swprintf(value, 32, L"%d", UI::BackgroundBlur());
    graphics.DrawString(value, -1, &small, PointF((REAL)layout.blurTrack.right + 14,
        (REAL)layout.blurTrack.top + 1), &text);

}

static void DrawSettingsNavigation(Graphics& graphics, const SettingsLayout& layout) {
    SolidBrush navigationFill(UI::ChromeColor(UI::SURFACE, 238));
    Pen navigationBorder(UI::BORDER, 1.0f);
    graphics.FillRectangle(&navigationFill, (INT)layout.navigation.left, (INT)layout.navigation.top,
        (INT)(layout.navigation.right - layout.navigation.left),
        (INT)(layout.navigation.bottom - layout.navigation.top));
    graphics.DrawLine(&navigationBorder, (INT)layout.navigation.left,
        (INT)layout.navigation.bottom - 1, (INT)layout.navigation.right,
        (INT)layout.navigation.bottom - 1);
    const float navigationTargets[3] = {0.0f,
        std::min((float)layout.maxScroll, 230.0f),
        std::min((float)layout.maxScroll, 536.0f)};
    int activeNavigation = 0;
    for (int index = 1; index < 3; ++index) {
        if (std::fabs(g_settingsScroll - navigationTargets[index]) <
            std::fabs(g_settingsScroll - navigationTargets[activeNavigation])) activeNavigation = index;
    }
    const wchar_t* navigationLabels[3] = {L"常规设置", L"快捷键", L"主题"};
    for (int index = 0; index < 3; ++index) {
        RECT tab = layout.navigationTabs[index];
        if (index == activeNavigation) {
            GraphicsPath tabPath;
            UI::RoundedRect(tabPath, (REAL)tab.left + 4, (REAL)tab.top + 4,
                (REAL)(tab.right - tab.left - 8), (REAL)(tab.bottom - tab.top - 8), 6.0f);
            SolidBrush tabFill(UI::ACCENT_SOFT);
            graphics.FillPath(&tabFill, &tabPath);
        }
        Font tabFont(UI::FONT, 9, index == activeNavigation ? FontStyleBold : FontStyleRegular);
        SolidBrush tabText(index == activeNavigation ? UI::ACCENT : UI::TEXT_MUTED);
        StringFormat centered;
        centered.SetAlignment(StringAlignmentCenter);
        centered.SetLineAlignment(StringAlignmentCenter);
        graphics.DrawString(navigationLabels[index], -1, &tabFont,
            RectF((REAL)tab.left, (REAL)tab.top, (REAL)(tab.right - tab.left),
                (REAL)(tab.bottom - tab.top)), &centered, &tabText);
    }
}

void InvalidateSettingsRenderCache() {
    g_settingsChromeCache.reset();
    g_settingsContentCache.reset();
    g_settingsCacheWidth = 0;
    g_settingsCacheHeight = 0;
    g_settingsCacheDirty = true;
}

static void DrawSettingsChrome(Graphics& graphics, HWND hwnd) {
    RECT client = {};
    GetClientRect(hwnd, &client);
    UI::ShellLayout shell = UI::GetShellLayout(hwnd);
    UI::DrawWindowBackground(graphics, client);
    SolidBrush header(UI::ChromeColor(UI::TOPBAR));
    graphics.FillRectangle(&header, shell.header.left, 0,
        shell.header.right - shell.header.left, shell.header.bottom);
    Pen headerLine(UI::BORDER, 1.0f);
    graphics.DrawLine(&headerLine, (INT)shell.header.left, (INT)shell.header.bottom - 1,
        (INT)shell.header.right, (INT)shell.header.bottom - 1);
    UI::DrawSidebar(graphics, shell, g_activePanel);
    Font title(UI::FONT, 18, FontStyleBold);
    SolidBrush text(UI::TEXT);
    graphics.DrawString(UI::PanelTitle(UI::PanelId::Settings), -1, &title,
        PointF((REAL)shell.header.left + 22, 18), &text);
}

static bool EnsureSettingsRenderCache(HWND hwnd) {
    RECT client = {};
    GetClientRect(hwnd, &client);
    SettingsLayout zeroLayout = GetSettingsLayout(hwnd, 0.0f);
    int width = client.right - client.left;
    int height = client.bottom - client.top;
    int contentWidth = zeroLayout.viewport.right - zeroLayout.viewport.left;
    if (width <= 0 || height <= 0 || contentWidth <= 0) return false;
    if (!g_settingsCacheDirty && g_settingsChromeCache && g_settingsContentCache &&
        g_settingsCacheWidth == width && g_settingsCacheHeight == height) return true;

    auto chrome = std::make_unique<Bitmap>(width, height, PixelFormat32bppPARGB);
    auto content = std::make_unique<Bitmap>(contentWidth, SETTINGS_CONTENT_HEIGHT,
        PixelFormat32bppPARGB);
    if (chrome->GetLastStatus() != Ok || content->GetLastStatus() != Ok) return false;

    {
        Graphics chromeGraphics(chrome.get());
        chromeGraphics.SetSmoothingMode(SmoothingModeHighQuality);
        chromeGraphics.SetInterpolationMode(InterpolationModeHighQualityBicubic);
        chromeGraphics.SetTextRenderingHint(TextRenderingHintClearTypeGridFit);
        DrawSettingsChrome(chromeGraphics, hwnd);
        chromeGraphics.Flush(FlushIntentionSync);
    }
    {
        Graphics contentGraphics(content.get());
        contentGraphics.Clear(Color(0, 0, 0, 0));
        contentGraphics.SetSmoothingMode(SmoothingModeHighQuality);
        contentGraphics.SetInterpolationMode(InterpolationModeHighQualityBicubic);
        contentGraphics.SetTextRenderingHint(TextRenderingHintAntiAliasGridFit);
        contentGraphics.TranslateTransform((REAL)-zeroLayout.viewport.left,
            (REAL)-zeroLayout.viewport.top);
        DrawSettingsScrollableContent(contentGraphics, zeroLayout);
        contentGraphics.Flush(FlushIntentionSync);
    }

    g_settingsChromeCache = std::move(chrome);
    g_settingsContentCache = std::move(content);
    g_settingsCacheWidth = width;
    g_settingsCacheHeight = height;
    g_settingsCacheDirty = false;
    return true;
}

void DrawSettingsPanel(Graphics& graphics, HWND hwnd) {
    SettingsLayout layout = GetSettingsLayout(hwnd);
    bool cached = EnsureSettingsRenderCache(hwnd);
    if (cached) {
        graphics.DrawImage(g_settingsChromeCache.get(), 0, 0,
            g_settingsCacheWidth, g_settingsCacheHeight);
    } else {
        DrawSettingsChrome(graphics, hwnd);
    }

    GraphicsState scrollState = graphics.Save();
    graphics.SetClip(Rect(layout.viewport.left, layout.viewport.top,
        layout.viewport.right - layout.viewport.left,
        layout.viewport.bottom - layout.viewport.top), CombineModeIntersect);
    if (cached) {
        int viewportWidth = layout.viewport.right - layout.viewport.left;
        int viewportHeight = layout.viewport.bottom - layout.viewport.top;
        int sourceY = (int)std::round(std::max(0.0f,
            std::min((float)layout.maxScroll, g_settingsScroll)));
        graphics.SetCompositingQuality(CompositingQualityHighSpeed);
        graphics.SetInterpolationMode(InterpolationModeNearestNeighbor);
        graphics.DrawImage(g_settingsContentCache.get(),
            Rect(layout.viewport.left, layout.viewport.top, viewportWidth, viewportHeight),
            0, sourceY, viewportWidth, viewportHeight, UnitPixel);
    } else {
        DrawSettingsScrollableContent(graphics, layout);
    }
    graphics.Restore(scrollState);
    DrawSettingsNavigation(graphics, layout);
}

bool HandleSettingsMouseDown(HWND hwnd, int x, int y) {
    SettingsLayout layout = GetSettingsLayout(hwnd);
    const float navigationTargets[3] = {0.0f,
        std::min((float)layout.maxScroll, 230.0f),
        std::min((float)layout.maxScroll, 536.0f)};
    for (int index = 0; index < 3; ++index) {
        if (!PtIn(layout.navigationTabs[index], x, y)) continue;
        ScrollSettingsTo(hwnd, navigationTargets[index]);
        return true;
    }
    if (!PtIn(layout.viewport, x, y)) return false;
    for (int index = 0; index < 2; ++index) {
        if (!PtIn(layout.closeBehavior[index], x, y)) continue;
        g_closeMainPanelExits = index == 1;
        InvalidateSettingsRenderCache();
        SaveConfig();
        InvalidateRect(hwnd, &layout.viewport, FALSE);
        return true;
    }
    for (int action = 0; action < HOTKEY_ACTION_COUNT; ++action) {
        if (!PtIn(layout.hotkeyBoxes[action], x, y)) continue;
        if (g_hotkeyCapture >= 0) CancelHotkeyCapture();
        UnregisterConfiguredHotkeys();
        g_hotkeyCapture = action;
        InvalidateSettingsRenderCache();
        SetFocus(hwnd);
        InvalidateRect(hwnd, nullptr, FALSE);
        return true;
    }
    if (PtIn(layout.restoreHotkeys, x, y)) {
        RestoreDefaultHotkeys(hwnd);
        return true;
    }
    for (int i = 0; i < UI::PresetThemeCount(); ++i) {
        if (!PtIn(layout.themeCards[i], x, y)) continue;
        UI::ApplyTheme(static_cast<UI::ThemeId>(i));
        ApplyWindowAppearance(hwnd);
        SaveConfig();
        return true;
    }
    for (int i = 0; i < 4; ++i) {
        if (!PtIn(layout.colorButtons[i], x, y)) continue;
        if (ChooseThemeColor(hwnd, i)) SaveConfig();
        return true;
    }
    if (PtIn(layout.chooseBackground, x, y)) {
        if (ChooseBackgroundImage(hwnd)) { SaveConfig(); ApplyWindowAppearance(hwnd); }
        return true;
    }
    if (PtIn(layout.clearBackground, x, y)) {
        if (UI::HasBackgroundImage()) { UI::ClearBackgroundImage(); SaveConfig(); ApplyWindowAppearance(hwnd); }
        return true;
    }
    if (PtIn(layout.opacityTrack, x, y) || PtIn(layout.blurTrack, x, y)) {
        g_settingsDragging = PtIn(layout.opacityTrack, x, y) ? 0 : 1;
        SetCapture(hwnd);
        HandleSettingsMouseMove(hwnd, x);
        return true;
    }
    return false;
}

bool HandleSettingsMouseMove(HWND hwnd, int x) {
    if (g_settingsDragging < 0) return false;
    SettingsLayout layout = GetSettingsLayout(hwnd);
    RECT track = g_settingsDragging == 0 ? layout.opacityTrack : layout.blurTrack;
    float value = (float)(x - track.left) / std::max(1L, track.right - track.left);
    value = std::max(0.0f, std::min(1.0f, value));
    if (g_settingsDragging == 0) UI::SetBackgroundOpacity((int)std::round(value * 100.0f));
    else UI::SetBackgroundBlur((int)std::round(value * 30.0f));
    InvalidateSettingsRenderCache();
    InvalidateRect(hwnd, nullptr, FALSE);
    return true;
}

bool HandleSettingsMouseUp(HWND hwnd) {
    if (g_settingsDragging < 0) return false;
    g_settingsDragging = -1;
    if (GetCapture() == hwnd) ReleaseCapture();
    SaveConfig();
    return true;
}

static bool PickInteractionRect(const RECT& candidate, int x, int y, RECT& result) {
    if (!PtIn(candidate, x, y)) return false;
    result = candidate;
    return true;
}

static RECT SliderThumbFeedbackRect(int trackX, int centerY, int trackWidth, float fill) {
    fill = std::max(0.0f, std::min(1.0f, fill));
    int centerX = trackX + (int)std::round(fill * trackWidth);
    return {centerX - 11, centerY - 11, centerX + 12, centerY + 12};
}

static bool PickSliderInteraction(const RECT& track, int trackX, int centerY,
    int trackWidth, float fill, int x, int y, RECT& result) {
    if (!PtIn(track, x, y)) return false;
    result = SliderThumbFeedbackRect(trackX, centerY, trackWidth, fill);
    return true;
}

static bool FindInteractionRect(HWND hwnd, int x, int y, RECT& result) {
    UI::ShellLayout shell = UI::GetShellLayout(hwnd);
    if (!g_calibrationFullscreen) {
        for (const RECT& item : shell.nav) if (PickInteractionRect(item, x, y, result)) return true;
        if (PickInteractionRect(shell.settings, x, y, result)) return true;
    }

    if (g_activePanel == UI::PanelId::Editor) {
        MainLayout layout = GetMainLayout(hwnd);
        if (PickInteractionRect(layout.visibilityToggle, x, y, result) ||
            PickInteractionRect(layout.centerDotToggle, x, y, result)) return true;
        for (const RECT& item : layout.blend) if (PickInteractionRect(item, x, y, result)) return true;
        for (int index = 0; index < (int)g_colors.size(); ++index) {
            RECT color = {layout.colorX + index * (COLOR_SWATCH_SIZE + COLOR_SWATCH_GAP) - 3, layout.colorY - 3,
                layout.colorX + index * (COLOR_SWATCH_SIZE + COLOR_SWATCH_GAP) + COLOR_SWATCH_SIZE + 3,
                layout.colorY + COLOR_SWATCH_SIZE + 3};
            if (PickInteractionRect(color, x, y, result)) return true;
        }
        if (PickInteractionRect(layout.colorPicker, x, y, result)) return true;
        int layerX = layout.layerArea.left;
        for (int index = 0; index < (int)g_layers.size(); ++index) {
            RECT card = {layerX, layout.layerArea.top, layerX + 60, layout.layerArea.bottom};
            if (card.right > layout.layerArea.right - 46) break;
            if (PickInteractionRect(card, x, y, result)) return true;
            layerX += 66;
        }
        RECT add = {layout.layerArea.right - 40, layout.layerArea.top + 20,
            layout.layerArea.right, layout.layerArea.top + 60};
        if (PickInteractionRect(add, x, y, result)) return true;
        for (int row = 0; row < 8; ++row) {
            RECT minus = {layout.minusX, layout.rowY[row] - 12, layout.minusX + 24, layout.rowY[row] + 12};
            RECT plus = {layout.plusX, layout.rowY[row] - 12, layout.plusX + 24, layout.rowY[row] + 12};
            RECT track = {layout.trackX, layout.rowY[row] - 12,
                layout.trackX + layout.trackW, layout.rowY[row] + 12};
            if (PickInteractionRect(minus, x, y, result) || PickInteractionRect(plus, x, y, result) ||
                PickSliderInteraction(track, layout.trackX, layout.rowY[row], layout.trackW,
                    ParameterFill(row), x, y, result)) return true;
            if (row == 0 || row == 2 || row == 3 || row == 4 || row == 5) {
                RECT reset = {layout.resetX - 5, layout.rowY[row] - 12,
                    layout.resetX + 20, layout.rowY[row] + 12};
                if (PickInteractionRect(reset, x, y, result)) return true;
            }
        }
    } else if (g_activePanel == UI::PanelId::Calibration) {
        CalibrationLayout layout = GetCalibrationLayout(hwnd);
        const RECT common[] = {layout.fullscreenButton, layout.libraryButton, layout.presetButton,
            layout.addLayerButton, layout.parameterToggle, layout.layerToggle, layout.addToggle,
            layout.exitFullscreenButton, layout.parameterCloseButton, layout.layerCloseButton,
            layout.addCloseButton};
        for (const RECT& item : common) {
            if (item.right > item.left && PickInteractionRect(item, x, y, result)) return true;
        }
        for (int row = 0; row < 8; ++row) {
            RECT minus = {layout.minusX, layout.rowY[row] - 13, layout.minusX + 24, layout.rowY[row] + 13};
            RECT plus = {layout.plusX, layout.rowY[row] - 13, layout.plusX + 24, layout.rowY[row] + 13};
            RECT track = {layout.trackX, layout.rowY[row] - 13,
                layout.trackX + layout.trackW, layout.rowY[row] + 13};
            if (PickInteractionRect(minus, x, y, result) || PickInteractionRect(plus, x, y, result) ||
                PickSliderInteraction(track, layout.trackX, layout.rowY[row], layout.trackW,
                    ParameterFill(row), x, y, result)) return true;
        }
        for (int slot = 0; slot < layout.layerRows; ++slot) {
            RECT row = {layout.layerPanel.left + 10, layout.layerTop + slot * 54,
                layout.layerPanel.right - 10, layout.layerTop + slot * 54 + 46};
            if (PickInteractionRect(row, x, y, result)) return true;
        }
    } else if (g_activePanel == UI::PanelId::Library) {
        LibraryLayout layout = GetLibraryLayout(hwnd);
        if (PickInteractionRect(layout.primaryTabs, x, y, result) ||
            (g_currentTabIndex == 0 && PickInteractionRect(layout.secondaryTabs, x, y, result)) ||
            (g_currentTabIndex == 1 && PickInteractionRect(layout.importButton, x, y, result))) return true;
        int available = layout.content.right - layout.content.left;
        int columns = std::max(2, available / 152), gap = 12;
        int itemWidth = (available - gap * (columns - 1)) / columns, itemHeight = 112, item = 0;
        for (int index = 0; index < (int)g_crosshairs.size(); ++index) {
            if (!LibraryItemMatches(index)) continue;
            int row = item / columns - g_libraryScroll, column = item % columns;
            RECT card = {layout.content.left + column * (itemWidth + gap),
                layout.gridTop + row * (itemHeight + gap),
                layout.content.left + column * (itemWidth + gap) + itemWidth,
                layout.gridTop + row * (itemHeight + gap) + itemHeight};
            if (PickInteractionRect(card, x, y, result)) return true;
            ++item;
        }
    } else if (g_activePanel == UI::PanelId::Presets) {
        int listTop = shell.content.top + 94, listBottom = shell.content.bottom - 62;
        if (y >= listTop && y < listBottom) {
            int index = g_presetManagerScroll + (y - listTop) / 46;
            if (index >= 0 && index < (int)g_presetManagerItems.size()) {
                result = {shell.content.left, listTop + (index - g_presetManagerScroll) * 46,
                    shell.content.right, listTop + (index - g_presetManagerScroll + 1) * 46};
                return true;
            }
        }
        int gap = 10, width = (shell.content.right - shell.content.left - gap * 3) / 4;
        for (int index = 0; index < 4; ++index) {
            RECT button = {shell.content.left + index * (width + gap), shell.content.bottom - 44,
                shell.content.left + index * (width + gap) + width, shell.content.bottom};
            if (PickInteractionRect(button, x, y, result)) return true;
        }
    } else if (g_activePanel == UI::PanelId::Settings) {
        SettingsLayout layout = GetSettingsLayout(hwnd);
        for (const RECT& item : layout.navigationTabs)
            if (PickInteractionRect(item, x, y, result)) return true;
        if (!PtIn(layout.viewport, x, y)) return false;
        for (const RECT& item : layout.closeBehavior)
            if (PickInteractionRect(item, x, y, result)) return true;
        for (const RECT& item : layout.hotkeyBoxes) if (PickInteractionRect(item, x, y, result)) return true;
        if (PickInteractionRect(layout.restoreHotkeys, x, y, result)) return true;
        for (int index = 0; index < UI::PresetThemeCount(); ++index)
            if (PickInteractionRect(layout.themeCards[index], x, y, result)) return true;
        for (const RECT& item : layout.colorButtons) if (PickInteractionRect(item, x, y, result)) return true;
        const RECT common[] = {layout.chooseBackground, layout.clearBackground};
        for (const RECT& item : common) if (PickInteractionRect(item, x, y, result)) return true;
        if (PickSliderInteraction(layout.opacityTrack, layout.opacityTrack.left,
                layout.opacityTrack.top + 9, layout.opacityTrack.right - layout.opacityTrack.left,
                UI::BackgroundOpacity() / 100.0f, x, y, result) ||
            PickSliderInteraction(layout.blurTrack, layout.blurTrack.left,
                layout.blurTrack.top + 9, layout.blurTrack.right - layout.blurTrack.left,
                UI::BackgroundBlur() / 30.0f, x, y, result)) return true;
    }
    return false;
}

static bool SameRect(const RECT& left, const RECT& right) {
    return left.left == right.left && left.top == right.top &&
        left.right == right.right && left.bottom == right.bottom;
}

void UpdateInteractionHover(HWND hwnd, int x, int y) {
    if (g_hasInteractionPress) return;
    RECT target = {};
    bool found = FindInteractionRect(hwnd, x, y, target);
    if (found == g_hasInteractionHover && (!found || SameRect(target, g_interactionHoverRect))) return;
    RECT old = g_interactionHoverRect;
    bool hadOld = g_hasInteractionHover;
    g_hasInteractionHover = found;
    g_interactionHoverRect = target;
    if (hadOld) InvalidateRect(hwnd, &old, FALSE);
    if (found) InvalidateRect(hwnd, &target, FALSE);
    TRACKMOUSEEVENT tracking = {sizeof(TRACKMOUSEEVENT), TME_LEAVE, hwnd, 0};
    TrackMouseEvent(&tracking);
}

void ClearInteractionHover(HWND hwnd) {
    if (!g_hasInteractionHover) return;
    RECT old = g_interactionHoverRect;
    g_hasInteractionHover = false;
    InvalidateRect(hwnd, &old, FALSE);
}

void BeginInteractionFeedback(HWND hwnd, int x, int y) {
    RECT target = {};
    if (!FindInteractionRect(hwnd, x, y, target)) target = {x - 14, y - 14, x + 15, y + 15};
    g_hasInteractionPress = true;
    g_interactionPressedRect = target;
    g_interactionPulsePoint = {x, y};
    InvalidateRect(hwnd, &target, FALSE);
}

void EndInteractionFeedback(HWND hwnd, int x, int y) {
    if (!g_hasInteractionPress) return;
    RECT pressed = g_interactionPressedRect;
    g_hasInteractionPress = false;
    g_interactionPulseActive = false;
    KillTimer(hwnd, TIMER_UI_FEEDBACK);
    InvalidateRect(hwnd, &pressed, FALSE);
}

static bool ActiveSliderFeedbackRect(RECT& result) {
    if (!g_hwndPreview) return false;
    int row = -1;
    if (g_isDraggingScaleSlider) row = 0;
    else if (g_isDraggingOffsetXSlider) row = 1;
    else if (g_isDraggingOffsetYSlider) row = 2;
    else if (g_isDraggingRotationSlider) row = 3;
    else if (g_isDraggingHorizontalCompressionSlider) row = 4;
    else if (g_isDraggingVerticalCompressionSlider) row = 5;
    else if (g_isDraggingOpacitySlider) row = 6;
    else if (g_isDraggingLayerSlider) row = 7;
    if (row >= 0) {
        MainLayout layout = GetMainLayout(g_hwndPreview);
        result = SliderThumbFeedbackRect(layout.trackX, layout.rowY[row], layout.trackW,
            ParameterFill(row));
        return true;
    }
    if (g_calibrationDraggingRow >= 0) {
        CalibrationLayout layout = GetCalibrationLayout(g_hwndPreview);
        result = SliderThumbFeedbackRect(layout.trackX, layout.rowY[g_calibrationDraggingRow],
            layout.trackW, ParameterFill(g_calibrationDraggingRow));
        return true;
    }
    if (g_settingsDragging >= 0) {
        SettingsLayout layout = GetSettingsLayout(g_hwndPreview);
        RECT track = g_settingsDragging == 0 ? layout.opacityTrack : layout.blurTrack;
        float fill = g_settingsDragging == 0 ? UI::BackgroundOpacity() / 100.0f
            : UI::BackgroundBlur() / 30.0f;
        result = SliderThumbFeedbackRect(track.left, track.top + 9,
            track.right - track.left, fill);
        return true;
    }
    return false;
}

void DrawInteractionFeedback(Graphics& graphics) {
    if (g_hasInteractionHover) {
        GraphicsPath path;
        UI::RoundedRect(path, (REAL)g_interactionHoverRect.left + 1, (REAL)g_interactionHoverRect.top + 1,
            (REAL)(g_interactionHoverRect.right - g_interactionHoverRect.left - 2),
            (REAL)(g_interactionHoverRect.bottom - g_interactionHoverRect.top - 2), 5.0f);
        SolidBrush hover(Color(UI::IsLightTheme() ? 20 : 28,
            UI::ACCENT.GetR(), UI::ACCENT.GetG(), UI::ACCENT.GetB()));
        Pen border(Color(100, UI::ACCENT.GetR(), UI::ACCENT.GetG(), UI::ACCENT.GetB()), 1.0f);
        graphics.FillPath(&hover, &path);
        graphics.DrawPath(&border, &path);
    }
    if (g_hasInteractionPress) {
        RECT pressedRect = g_interactionPressedRect;
        bool slider = ActiveSliderFeedbackRect(pressedRect);
        SolidBrush pressed(Color(UI::IsLightTheme() ? 42 : 54,
            UI::ACCENT.GetR(), UI::ACCENT.GetG(), UI::ACCENT.GetB()));
        if (slider) {
            graphics.FillEllipse(&pressed, RectF((REAL)pressedRect.left + 1,
                (REAL)pressedRect.top + 1, (REAL)(pressedRect.right - pressedRect.left - 2),
                (REAL)(pressedRect.bottom - pressedRect.top - 2)));
            return;
        }
        GraphicsPath path;
        UI::RoundedRect(path, (REAL)pressedRect.left + 2, (REAL)pressedRect.top + 2,
            (REAL)(pressedRect.right - pressedRect.left - 4),
            (REAL)(pressedRect.bottom - pressedRect.top - 4), 5.0f);
        graphics.FillPath(&pressed, &path);
    }
}

void DrawApplicationShell(Graphics& graphics, HWND hwnd) {
    if (g_activePanel == UI::PanelId::Calibration) DrawCalibrationWindow(graphics, hwnd);
    else if (g_activePanel == UI::PanelId::Library) PaintLibraryWindow(graphics, hwnd);
    else if (g_activePanel == UI::PanelId::Presets) PaintPresetManager(graphics, hwnd);
    else if (g_activePanel == UI::PanelId::Settings) DrawSettingsPanel(graphics, hwnd);
    else DrawModernMain(graphics, hwnd);
}

// 预览窗口过程
LRESULT CALLBACK PreviewWndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    const int ITEM_WIDTH = 145;
    const int ITEM_HEIGHT = 100;
    const int ITEM_GAP = 12;
    const int ITEMS_PER_ROW = 4;
    const int MARGIN = 24;
    
    switch (msg) {
        case WM_CREATE: {
            // Switch动画已移除，不再需要初始化动画位置
            
            // 不再使用滚动条，改用Tab标签页切换
            return 0;
        }
        
        case WM_PAINT: {
            PAINTSTRUCT ps;
            HDC hdc = BeginPaint(hwnd, &ps);
            
            // 获取客户区大小
            RECT rc;
            GetClientRect(hwnd, &rc);
            
            if (!EnsureUIBackBuffer(hdc, rc.right, rc.bottom)) {
                EndPaint(hwnd, &ps);
                return 0;
            }
            HDC hdcMem = g_uiBufferDC;
            
            // Draw the settings workspace from shared design tokens.
            Graphics graphics(hdcMem);
            graphics.SetSmoothingMode(SmoothingModeHighQuality);
            graphics.SetTextRenderingHint(TextRenderingHintAntiAlias);

            SolidBrush backgroundBrush(UI::BG);
            graphics.FillRectangle(&backgroundBrush, 0, 0, rc.right, rc.bottom);

            // A restrained title bar keeps window actions and product identity clear.
            SolidBrush titleBarBrush(UI::TOPBAR);
            graphics.FillRectangle(&titleBarBrush, 0, 0, rc.right, TITLEBAR_HEIGHT);
            Pen titleDivider(UI::BORDER, 1.0f);
            graphics.DrawLine(&titleDivider, 0, TITLEBAR_HEIGHT - 1, rc.right, TITLEBAR_HEIGHT - 1);
            
            // 绘制关闭按钮（纯图标，无背景）- 右边距较小
            const int closeButtonSize = 40;
            const int closeButtonMargin = 8;  // 关闭按钮专用较小边距
            const int closeButtonX = rc.right - closeButtonMargin - closeButtonSize;
            const int closeButtonY = 0;
            
            // 绘制 X 图标（简洁线条）- 悬停时变白，无背景
            // 默认颜色：80%不透明的灰色 (类似 color-mix oklab)
            // 悬停颜色：纯白色
            Color closeIconColor = g_bCloseButtonHover 
                ? Color(255, 255, 255, 255)      // 悬停：纯白色
                : Color(204, 163, 163, 163);     // 默认：80%不透明灰色 (204/255 ≈ 0.8)
            Pen closePen(closeIconColor, 1.5f);
            closePen.SetLineCap(LineCapRound, LineCapRound, DashCapFlat);
            int iconMargin = 14;
            graphics.DrawLine(&closePen, 
                closeButtonX + iconMargin, closeButtonY + iconMargin,
                closeButtonX + closeButtonSize - iconMargin, closeButtonY + closeButtonSize - iconMargin);
            graphics.DrawLine(&closePen, 
                closeButtonX + closeButtonSize - iconMargin, closeButtonY + iconMargin,
                closeButtonX + iconMargin, closeButtonY + closeButtonSize - iconMargin);
            
            Font appFont(UI::FONT, 9, FontStyleBold);
            SolidBrush appBrush(UI::TEXT_MUTED);
            graphics.DrawString(L"CROSSHAIR STUDIO", -1, &appFont, PointF(MARGIN, 13), &appBrush);

            Font titleFont(UI::FONT, 18, FontStyleBold);
            SolidBrush titleBrush(UI::TEXT);
            graphics.DrawString(L"准心工作台", -1, &titleFont, PointF(MARGIN, TITLEBAR_HEIGHT + 14), &titleBrush);
            Font subtitleFont(UI::FONT, 9, FontStyleRegular);
            SolidBrush subtitleBrush(UI::TEXT_MUTED);
            graphics.DrawString(L"实时调整当前图层与资源", -1, &subtitleFont,
                PointF(MARGIN, TITLEBAR_HEIGHT + 48), &subtitleBrush);
            
            // 绘制Switch滑块（开关按钮，带动画）- 放在右侧（调小尺寸）
            const int switchWidth = 50;   // 从60改为50
            const int switchHeight = 26;  // 从30改为26
            const int switchX = rc.right - MARGIN - switchWidth;  // 右对齐
            const int switchY = TITLEBAR_HEIGHT + 20;
            
            // 滑块轨道背景
            GraphicsPath switchPath;
            switchPath.AddArc(switchX, switchY, switchHeight, switchHeight, 90.0f, 180.0f);
            switchPath.AddArc(switchX + switchWidth - switchHeight, switchY, switchHeight, switchHeight, 270.0f, 180.0f);
            switchPath.CloseFigure();
            
            // 根据显示状态直接设置轨道颜色（无动画）
            // 关闭时：深黑色 (30, 30, 30) - 与Tab栏风格一致
            // 开启时：绿色 (76, 175, 80)
            Color trackColor = g_bVisible ? UI::ACCENT : UI::SURFACE_ALT;
            SolidBrush trackBrush(trackColor);
            graphics.FillPath(&trackBrush, &switchPath);
            
            // 绘制滑块圆形按钮（直接根据状态定位，无动画）
            int thumbMinX = switchX + 3;
            int thumbMaxX = switchX + switchWidth - switchHeight + 3;
            int thumbX = g_bVisible ? thumbMaxX : thumbMinX;
            int thumbY = switchY + 3;
            int thumbSize = switchHeight - 6;
            
            SolidBrush thumbBrush(Color(255, 255, 255, 255));  // 白色圆形按钮
            graphics.FillEllipse(&thumbBrush, thumbX, thumbY, thumbSize, thumbSize);
            
            
            Font stateFont(UI::FONT, 9, FontStyleBold);
            SolidBrush stateBrush(g_bVisible ? UI::ACCENT : UI::TEXT_MUTED);
            graphics.DrawString(g_bVisible ? L"已启用" : L"已暂停", -1, &stateFont,
                PointF((float)(switchX - 52), (float)(switchY + 3)), &stateBrush);

            DrawLivePreview(graphics);
            UI::SectionLabel(graphics, L"颜色", L"应用于当前内置准心", RIGHT_X, TITLEBAR_HEIGHT + 66);
            
            // 绘制圆形颜色选择 - 一行显示所有颜色
            const int COLOR_SIZE = 26;
            const int COLOR_SPACING = 12;
            int colorStartX = RIGHT_X + 188;
            int colorStartY = TITLEBAR_HEIGHT + 62;
            
            for (size_t i = 0; i < g_colors.size(); ++i) {
                int colorX = colorStartX + i * (COLOR_SIZE + COLOR_SPACING);
                int colorY = colorStartY;
                
                // 填充颜色（圆形）
                SolidBrush colorBrush(g_colors[i].color);
                graphics.FillEllipse(&colorBrush, colorX, colorY, COLOR_SIZE, COLOR_SIZE);
                
                // 绘制边框和选中状态
                if (i == g_currentColorIndex) {
                    // 选中态：70%透明灰色描边（较细）
                    Pen glowPen(UI::ACCENT, 2.0f);
                    graphics.DrawEllipse(&glowPen, colorX - 2, colorY - 2, COLOR_SIZE + 4, COLOR_SIZE + 4);
                    Pen borderPen(UI::TEXT, 1.0f);
                    graphics.DrawEllipse(&borderPen, colorX, colorY, COLOR_SIZE, COLOR_SIZE);
                } else {
                    // 未选中态：深灰色边框
                    Pen borderPen(UI::BORDER, 1.0f);
                    graphics.DrawEllipse(&borderPen, colorX, colorY, COLOR_SIZE, COLOR_SIZE);
                }
            }
            
            // ============ 参数调节区（统一行：标签 + 滑块 + [−][值][+] + 重置）============
            // 半透明卡片背景，提升层次感
            {
                UI::SectionLabel(graphics, L"外观与位置", L"选中图层", RIGHT_X, ROW_SCALE_Y - 40);
                int cardX = RIGHT_X;
                int cardY = ROW_SCALE_Y - 16;
                int cardW = RIGHT_W;
                int cardH = PARAM_CARD_BOTTOM - cardY;
                GraphicsPath cardPath;
                UI::RoundedRect(cardPath, (float)cardX, (float)cardY, (float)cardW, (float)cardH, (float)UI::RADIUS);
                SolidBrush cardBrush(UI::SURFACE);
                graphics.FillPath(&cardBrush, &cardPath);
                Pen cardPen(UI::BORDER);
                graphics.DrawPath(&cardPen, &cardPath);
            }

            // 行标题 / 副标题字体
            Font rowTitleFont(L"Microsoft YaHei UI", 11, FontStyleBold);
            SolidBrush rowTitleBrush(UI::TEXT);
            Font rowSubFont(L"Microsoft YaHei UI", 9, FontStyleRegular);
            SolidBrush rowSubBrush(UI::TEXT_MUTED);

            // ---- 大小 ----
            graphics.DrawString(L"大小", -1, &rowTitleFont, PointF((float)(RIGHT_X + 14), (float)(ROW_SCALE_Y - 9)), &rowTitleBrush);
            graphics.DrawString(L"缩放", -1, &rowSubFont, PointF((float)(RIGHT_X + 14), (float)(ROW_SCALE_Y + 7)), &rowSubBrush);
            {
                float fill = (g_crosshairScale - SCALE_MIN) / (SCALE_MAX - SCALE_MIN);
                DrawSliderControl(graphics, CTRL_TRACK_X, ROW_SCALE_Y - 2, CTRL_TRACK_W, fill);
                DrawResetIcon(graphics, CTRL_RESET_X, ROW_SCALE_Y - 7);   // 恢复 100%
                DrawStepButton(graphics, 0, L"-");
                DrawStepButton(graphics, 1, L"+");
            }

            // ---- 水平偏移 ----
            graphics.DrawString(L"水平偏移", -1, &rowTitleFont, PointF((float)(RIGHT_X + 14), (float)(ROW_OFFX_Y - 9)), &rowTitleBrush);
            {
                float fill = (float)(g_offsetX - OFFSET_MIN) / (OFFSET_MAX - OFFSET_MIN);
                DrawSliderControl(graphics, CTRL_TRACK_X, ROW_OFFX_Y - 2, CTRL_TRACK_W, fill);
                DrawStepButton(graphics, 2, L"-");
                DrawStepButton(graphics, 3, L"+");
            }

            // ---- 垂直偏移 ----
            graphics.DrawString(L"垂直偏移", -1, &rowTitleFont, PointF((float)(RIGHT_X + 14), (float)(ROW_OFFY_Y - 9)), &rowTitleBrush);
            {
                float fill = (float)(g_offsetY - OFFSET_MIN) / (OFFSET_MAX - OFFSET_MIN);
                DrawSliderControl(graphics, CTRL_TRACK_X, ROW_OFFY_Y - 2, CTRL_TRACK_W, fill);
                DrawResetIcon(graphics, CTRL_RESET_X, ROW_OFFY_Y - 7);   // 同时归零 X/Y
                DrawStepButton(graphics, 4, L"-");
                DrawStepButton(graphics, 5, L"+");
            }

            // ---- 旋转 ----
            graphics.DrawString(L"旋转", -1, &rowTitleFont, PointF((float)(RIGHT_X + 14), (float)(ROW_ROT_Y - 9)), &rowTitleBrush);
            graphics.DrawString(L"度", -1, &rowSubFont, PointF((float)(RIGHT_X + 14), (float)(ROW_ROT_Y + 7)), &rowSubBrush);
            {
                float fill = (g_crosshairRotation - ROT_MIN) / (ROT_MAX - ROT_MIN);
                DrawSliderControl(graphics, CTRL_TRACK_X, ROW_ROT_Y - 2, CTRL_TRACK_W, fill);
                DrawResetIcon(graphics, CTRL_RESET_X, ROW_ROT_Y - 7);
                DrawStepButton(graphics, 6, L"-");
                DrawStepButton(graphics, 7, L"+");
            }

            // ---- 透明度 ----
            graphics.DrawString(L"透明度", -1, &rowTitleFont, PointF((float)(RIGHT_X + 14), (float)(ROW_OPACITY_Y - 9)), &rowTitleBrush);
            graphics.DrawString(L"%", -1, &rowSubFont, PointF((float)(RIGHT_X + 14), (float)(ROW_OPACITY_Y + 7)), &rowSubBrush);
            {
                float fill = (float)(g_crosshairOpacity - OPACITY_MIN) / (OPACITY_MAX - OPACITY_MIN);
                DrawSliderControl(graphics, CTRL_TRACK_X, ROW_OPACITY_Y - 2, CTRL_TRACK_W, fill);
                DrawStepButton(graphics, 8, L"-");
                DrawStepButton(graphics, 9, L"+");
            }

            // ---- 层级（仅层级覆盖模式可编辑）----
            {
                bool dim = (g_blendMode != BLEND_LAYER);
                SolidBrush layerTitle(dim ? Color(255, 120, 120, 120) : Color(255, 235, 235, 235));
                graphics.DrawString(L"层级", -1, &rowTitleFont, PointF((float)(RIGHT_X + 14), (float)(ROW_LAYER_Y - 9)), &layerTitle);
                float fill = (float)(g_crosshairLayer - LAYER_MIN) / (float)(LAYER_MAX - LAYER_MIN);
                DrawSliderControl(graphics, CTRL_TRACK_X, ROW_LAYER_Y - 2, CTRL_TRACK_W, fill);
                DrawStepButton(graphics, 10, L"-");
                DrawStepButton(graphics, 11, L"+");
            }

            // 重叠模式 / 图层条 / 预设条
            DrawBlendButtons(graphics);
            DrawLayerBar(graphics);
            DrawPresetBar(graphics);

            const int separatorY = SEP_Y;
            UI::SectionLabel(graphics, L"准心资源库", L"单击资源即可切换或添加图层", LIBRARY_X, separatorY - 24);
            
            // 绘制一体化Tab滑块切换（类似 HeroUI Pro 的 Bundles/Packs）
            const int tabY = separatorY + 10;
            const int tabHeight = 40;
            const int tabPadding = 4;  // Tab容器内边距
            
            Font tabFont(L"Microsoft YaHei UI", 11, FontStyleRegular);
            
            // 计算每个Tab的宽度和位置
            std::vector<int> tabWidths;
            int totalTabWidth = 0;
            for (size_t i = 0; i < g_tabGroups.size(); ++i) {
                RectF measureRect;
                graphics.MeasureString(g_tabGroups[i].c_str(), -1, &tabFont, PointF(0, 0), &measureRect);
                int tabWidth = (int)measureRect.Width + 40;
                tabWidths.push_back(tabWidth);
                totalTabWidth += tabWidth;
            }
            
            // 绘制整体Tab容器背景
            float containerRadius = 6.0f;
            int containerWidth = totalTabWidth + tabPadding * 2;
            int containerX = LIBRARY_X;
            RectF containerRect((float)containerX, (float)tabY, (float)containerWidth, (float)tabHeight);
            
            GraphicsPath containerPath;
            containerPath.AddArc(containerRect.X, containerRect.Y, containerRadius, containerRadius, 180.0f, 90.0f);
            containerPath.AddArc(containerRect.X + containerRect.Width - containerRadius, containerRect.Y, containerRadius, containerRadius, 270.0f, 90.0f);
            containerPath.AddArc(containerRect.X + containerRect.Width - containerRadius, containerRect.Y + containerRect.Height - containerRadius, containerRadius, containerRadius, 0.0f, 90.0f);
            containerPath.AddArc(containerRect.X, containerRect.Y + containerRect.Height - containerRadius, containerRadius, containerRadius, 90.0f, 90.0f);
            containerPath.CloseFigure();
            
            // 容器背景：oklab(0 none none/.3) = 30%透明度的黑色
            SolidBrush containerBrush(UI::SURFACE);
            graphics.FillPath(&containerBrush, &containerPath);
            
            // 绘制容器描边：oklab(100% 0 5.96046e-8 / .05) = 5%透明度的白色
            Pen containerBorderPen(UI::BORDER, 1.0f);
            graphics.DrawPath(&containerBorderPen, &containerPath);
            
            // 绘制选中Tab的滑动背景高亮
            // 确保索引有效
            if (g_currentTabIndex >= 0 && g_currentTabIndex < tabWidths.size()) {
            int sliderX = containerX + tabPadding;
            for (int i = 0; i < g_currentTabIndex && i < tabWidths.size(); ++i) {
                sliderX += tabWidths[i];
            }
            
            float sliderRadius = 4.0f;
            int sliderWidth = tabWidths[g_currentTabIndex];
            RectF sliderRect((float)sliderX, (float)(tabY + tabPadding), (float)sliderWidth, (float)(tabHeight - tabPadding * 2));
            
            GraphicsPath sliderPath;
            sliderPath.AddArc(sliderRect.X, sliderRect.Y, sliderRadius, sliderRadius, 180.0f, 90.0f);
            sliderPath.AddArc(sliderRect.X + sliderRect.Width - sliderRadius, sliderRect.Y, sliderRadius, sliderRadius, 270.0f, 90.0f);
            sliderPath.AddArc(sliderRect.X + sliderRect.Width - sliderRadius, sliderRect.Y + sliderRect.Height - sliderRadius, sliderRadius, sliderRadius, 0.0f, 90.0f);
            sliderPath.AddArc(sliderRect.X, sliderRect.Y + sliderRect.Height - sliderRadius, sliderRadius, sliderRadius, 90.0f, 90.0f);
            sliderPath.CloseFigure();
            
            // 滑块背景：深蓝灰色 hsl(240 5.26% 26.08%)
            SolidBrush sliderBrush(UI::SURFACE_ALT);
            graphics.FillPath(&sliderBrush, &sliderPath);
            }
            
            // 绘制Tab文字
            int tabX = containerX + tabPadding;
            for (size_t i = 0; i < g_tabGroups.size(); ++i) {
                RectF tabRect((float)tabX, (float)tabY, (float)tabWidths[i], (float)tabHeight);
                
                // Tab文字颜色 - 选中和未选中有不同颜色
                Color textColor = (i == g_currentTabIndex) ? UI::ACCENT : UI::TEXT_MUTED;
                SolidBrush textBrush(textColor);
                StringFormat format;
                format.SetAlignment(StringAlignmentCenter);
                format.SetLineAlignment(StringAlignmentCenter);
                graphics.DrawString(g_tabGroups[i].c_str(), -1, &tabFont, tabRect, &format, &textBrush);
                
                tabX += tabWidths[i];
            }
            
            // 字体设置
            HDC hdctemp = graphics.GetHDC();
            HFONT hFont = CreateFont(16, 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE,
                DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
                DEFAULT_QUALITY, DEFAULT_PITCH | FF_DONTCARE, L"Microsoft YaHei");
            HFONT hOldFont = (HFONT)SelectObject(hdctemp, hFont);
            graphics.ReleaseHDC(hdctemp);
            
            // 准心网格从Tab标签下方开始
            int groupY = tabY + tabHeight + 16;
            int itemIndex = 0;
            
            // 获取当前Tab对应的组名
            std::wstring currentGroup = g_currentTabIndex < g_tabGroups.size() ? g_tabGroups[g_currentTabIndex] : L"";
            
            for (size_t i = 0; i < g_crosshairs.size(); ++i) {
                const auto& crosshair = g_crosshairs[i];
                
                // 只绘制当前Tab对应的准心
                if (crosshair.group != currentGroup) {
                    continue;
                }
                
                // 计算位置
                int row = itemIndex / ITEMS_PER_ROW;
                int col = itemIndex % ITEMS_PER_ROW;
                int x = LIBRARY_X + col * (ITEM_WIDTH + ITEM_GAP);
                int y = groupY + row * (ITEM_HEIGHT + ITEM_GAP);
                
                // 创建圆角矩形路径
                GraphicsPath itemPath;
                int radius = 6;
                itemPath.AddArc(x, y, radius, radius, 180, 90);
                itemPath.AddArc(x + ITEM_WIDTH - radius, y, radius, radius, 270, 90);
                itemPath.AddArc(x + ITEM_WIDTH - radius, y + ITEM_HEIGHT - radius, radius, radius, 0, 90);
                itemPath.AddArc(x, y + ITEM_HEIGHT - radius, radius, radius, 90, 90);
                itemPath.CloseFigure();
                
                // 绘制边框和选中状态（参考 HeroUI Pro 定价页面）
                // 如果是自定义准心且鼠标悬停，不绘制默认边框（会在后面绘制红色边框）
                bool isCustomHovered = (IsCustomCrosshair(i) && g_hoveredCrosshairIndex == i);
                
                if (i == g_currentIndex) {
                    // 选中态：深色背景 rgba(255, 255, 255, 0.05)
                    SolidBrush selectedBgBrush(UI::SURFACE_ALT);
                    graphics.FillPath(&selectedBgBrush, &itemPath);
                    
                    // 选中态：紫色边框高亮（Most Popular 风格）rgba(168, 85, 247, 0.6)
                    // 如果自定义准心悬停，不绘制紫色边框（会绘制红色边框）
                    if (!isCustomHovered) {
                    Pen selectedPen(UI::ACCENT, 1.5f);
                    graphics.DrawPath(&selectedPen, &itemPath);
                    }
                } else {
                    // 未选中态：深色半透明背景 rgba(255, 255, 255, 0.02)
                    SolidBrush bgBrush(UI::SURFACE);
                    graphics.FillPath(&bgBrush, &itemPath);
                    
                    // 未选中态：淡白色边框 rgba(255, 255, 255, 0.1)
                    // 如果自定义准心悬停，不绘制白色边框（会绘制红色边框）
                    if (!isCustomHovered) {
                    Pen normalPen(UI::BORDER, 1.0f);
                    graphics.DrawPath(&normalPen, &itemPath);
                    }
                }
                
                // 绘制准心图片（应用颜色）
                Image* img = GetLibraryImage(crosshair.path);
                if (img) {
                    int imgW = img->GetWidth();
                    int imgH = img->GetHeight();
                    float scale = std::min((float)(ITEM_WIDTH - 24) / imgW, (float)(ITEM_HEIGHT - 44) / imgH);
                    int drawW = (int)(imgW * scale);
                    int drawH = (int)(imgH * scale);
                    int imgX = x + (ITEM_WIDTH - drawW) / 2;
                    int imgY = y + 12 + (ITEM_HEIGHT - 44 - drawH) / 2;
                    
                    // 如果是自定义准心，不应用颜色，直接绘制原图
                    // 注意：这里使用全局索引 i，而不是 itemIndex
                    if (!g_crosshairs[i].tintable) {
                        graphics.DrawImage(img, imgX, imgY, drawW, drawH);
                    } else {
                    // 使用带颜色的绘制方法
                    DrawColoredImage(graphics, img, imgX, imgY, drawW, drawH, 
                        g_currentCrosshairColor);
                    }
                }
                
                
                // 绘制名称
                std::wstring shortName = crosshair.name;
                if (shortName.length() > 10) {
                    shortName.resize(9);
                    shortName += L"...";
                }
                
                // 名称文本 - 白色
                Font nameFont(L"Microsoft YaHei UI", 9, FontStyleBold);
                SolidBrush nameBrush(Color(255, 220, 220, 220));
                RectF nameRect((float)x, (float)(y + ITEM_HEIGHT - 27), (float)ITEM_WIDTH, 20.0f);  // 向上移动2px
                StringFormat format;
                format.SetAlignment(StringAlignmentCenter);
                format.SetLineAlignment(StringAlignmentCenter);
                graphics.DrawString(shortName.c_str(), -1, &nameFont, nameRect, &format, &nameBrush);
                
                itemIndex++;
            }
            
            // 注意：此处不再绘制上传按钮，已移除上传功能
            
            // 如果是"自定义"分组，在左下角绘制提示文字
            if (currentGroup == L"自定义") {
                Font hintFont(L"Microsoft YaHei UI", 9, FontStyleRegular);
                SolidBrush hintBrush(Color(178, 150, 150, 150));  // 灰色文字，70%不透明度 (178/255 ≈ 0.7)
                
                std::wstring hintText = L"* 请将自定义准心图片放在resource文件夹";
                RectF hintRect((float)LIBRARY_X, (float)(rc.bottom - 30), (float)RIGHT_W, 22.0f);
                
                StringFormat hintFormat;
                hintFormat.SetAlignment(StringAlignmentNear);  // 左对齐
                hintFormat.SetLineAlignment(StringAlignmentCenter);
                
                graphics.DrawString(hintText.c_str(), -1, &hintFont, hintRect, &hintFormat, &hintBrush);
            }
            
            SelectObject(hdctemp, hOldFont);
            DeleteObject(hFont);
            
            // 绘制黑色边框（覆盖系统边框）
            Pen blackBorderPen(UI::BORDER, 1.0f);
            graphics.DrawRectangle(&blackBorderPen, 0, 0, rc.right - 1, rc.bottom - 1);
            
            // 将内存DC的内容复制到屏幕DC - 完成双缓冲
            BitBlt(hdc, 0, 0, rc.right, rc.bottom, hdcMem, 0, 0, SRCCOPY);
            
            EndPaint(hwnd, &ps);
            return 0;
        }
        
        
        case WM_ERASEBKGND: {
            // 不擦除背景，避免闪烁（双缓冲会绘制所有内容）
            return 1;
        }
        
        case WM_CTLCOLOREDIT: {
            // 数值输入框：深色背景 + 白色文字，融入整体风格
            HDC hdcEdit = (HDC)wParam;
            SetTextColor(hdcEdit, RGB(240, 243, 245));
            SetBkColor(hdcEdit, RGB(30, 34, 37));
            static HBRUSH hbrEdit = CreateSolidBrush(RGB(30, 34, 37));
            return (LRESULT)hbrEdit;
        }
        
        case WM_TIMER: {
            // Switch动画已移除，不再处理 TIMER_SWITCH_ANIM
            if (wParam == TIMER_RESET_ANIM) {
                // 重置图标旋转动画更新
                if (g_resetIconAnimating) {
                    g_resetIconRotation += RESET_ROTATION_SPEED;
                    
                    // 完成一圈旋转（360度）
                    if (g_resetIconRotation >= 360.0f) {
                        g_resetIconRotation = 0.0f;
                        g_resetIconAnimating = false;
                        KillTimer(hwnd, TIMER_RESET_ANIM);
                    }
                    
                    // 重绘窗口
                    InvalidateRect(hwnd, nullptr, FALSE);
                }
            }
            return 0;
        }
        
        case WM_MOUSEMOVE: {
            int xPos = LOWORD(lParam);
            int yPos = HIWORD(lParam);
            
            // 获取窗口大小
            RECT rc;
            GetClientRect(hwnd, &rc);
            
            // 如果正在拖拽滑块
            if (g_isDraggingScaleSlider) {
                const int scaleSliderTrackWidth = CTRL_TRACK_W;
                const int scaleSliderTrackX = CTRL_TRACK_X;
                
                // 计算新的缩放值
                float newNormalizedPos = (float)(xPos - scaleSliderTrackX) / scaleSliderTrackWidth;
                newNormalizedPos = std::max(0.0f, std::min(1.0f, newNormalizedPos));
                g_crosshairScale = SCALE_MIN + newNormalizedPos * (SCALE_MAX - SCALE_MIN);
                
                SyncSelectedLayerFromGlobals();
                RenderCrosshair();
                UpdateEditControls();
                InvalidateRect(hwnd, nullptr, FALSE);
                return 0;
            }
            
            // 如果正在拖拽水平/垂直偏移滑块
            if (g_isDraggingOffsetXSlider || g_isDraggingOffsetYSlider) {
                const int offTrackW = OFF_TRACK_W;
                float f = (float)(xPos - OFF_TRACK_X) / offTrackW;
                f = std::max(0.0f, std::min(1.0f, f));
                int val = (int)(OFFSET_MIN + f * (OFFSET_MAX - OFFSET_MIN));
                if (g_isDraggingOffsetXSlider) g_offsetX = val;
                if (g_isDraggingOffsetYSlider) g_offsetY = val;

                SyncSelectedLayerFromGlobals();
                RenderCrosshair();
                UpdateEditControls();
                InvalidateRect(hwnd, nullptr, FALSE);
                return 0;
            }
            
            // 如果正在拖拽旋转滑块
            if (g_isDraggingRotationSlider) {
                float f = (float)(xPos - ROT_TRACK_X) / ROT_TRACK_W;
                f = std::max(0.0f, std::min(1.0f, f));
                g_crosshairRotation = ROT_MIN + f * (ROT_MAX - ROT_MIN);
                SyncSelectedLayerFromGlobals();
                RenderCrosshair();
                UpdateEditControls();
                InvalidateRect(hwnd, nullptr, FALSE);
                return 0;
            }
            
            // 检测鼠标是否在关闭按钮上
            const int closeButtonSize = 40;
            const int closeButtonMargin = 8;
            const int closeButtonX = rc.right - closeButtonMargin - closeButtonSize;
            const int closeButtonY = 0;
            
            bool wasHover = g_bCloseButtonHover;
            g_bCloseButtonHover = (xPos >= closeButtonX && xPos <= closeButtonX + closeButtonSize &&
                                   yPos >= closeButtonY && yPos <= closeButtonY + closeButtonSize);
            
            // 如果悬停状态改变，重绘标题栏区域
            if (wasHover != g_bCloseButtonHover) {
                RECT titleRect = {0, 0, rc.right, TITLEBAR_HEIGHT};
                InvalidateRect(hwnd, &titleRect, FALSE);
            }
            
            // 检测鼠标是否在自定义准心卡片上
            const int separatorY = SEP_Y;
            const int tabY = separatorY + 10;
            const int tabHeight = 40;
            int groupY = tabY + tabHeight + 16;
            
            std::wstring currentGroup = g_currentTabIndex < g_tabGroups.size() ? g_tabGroups[g_currentTabIndex] : L"";
            int itemIndex = 0;
            int newHoveredIndex = -1;
            
            for (size_t i = 0; i < g_crosshairs.size(); ++i) {
                const auto& crosshair = g_crosshairs[i];
                if (crosshair.group != currentGroup) continue;
                
                int row = itemIndex / ITEMS_PER_ROW;
                int col = itemIndex % ITEMS_PER_ROW;
                int x = LIBRARY_X + col * (ITEM_WIDTH + ITEM_GAP);
                int y = groupY + row * (ITEM_HEIGHT + ITEM_GAP);
                
                // 检查是否在准心卡片上
                if (xPos >= x && xPos <= x + ITEM_WIDTH &&
                    yPos >= y && yPos <= y + ITEM_HEIGHT) {
                    // 如果是自定义准心，设置悬停状态
                    if (IsCustomCrosshair(i)) {
                        newHoveredIndex = i;
                    }
                    break;
                }
                itemIndex++;
            }
            
            // 检查悬停状态是否改变
            if (g_hoveredCrosshairIndex != newHoveredIndex) {
                g_hoveredCrosshairIndex = newHoveredIndex;
                InvalidateRect(hwnd, nullptr, FALSE);
            }
            
            // 跟踪鼠标离开事件
            TRACKMOUSEEVENT tme = {0};
            tme.cbSize = sizeof(TRACKMOUSEEVENT);
            tme.dwFlags = TME_LEAVE;
            tme.hwndTrack = hwnd;
            TrackMouseEvent(&tme);

            // ± 微调按钮悬停检测
            {
                int newHover = -1;
                RECT rcBtn;
                for (int id = 0; id < 12; ++id) {
                    GetStepBtnRect(id, &rcBtn);
                    if (xPos >= rcBtn.left && xPos <= rcBtn.right &&
                        yPos >= rcBtn.top && yPos <= rcBtn.bottom) {
                        newHover = id;
                        break;
                    }
                }
                if (newHover != g_hoverStep) {
                    RECT oldRc, newRc;
                    if (g_hoverStep >= 0) { GetStepBtnRect(g_hoverStep, &oldRc); InvalidateRect(hwnd, &oldRc, FALSE); }
                    if (newHover >= 0)    { GetStepBtnRect(newHover, &newRc);    InvalidateRect(hwnd, &newRc, FALSE); }
                    g_hoverStep = newHover;
                }
            }

            // 重叠模式按钮悬停检测
            {
                int newHover = -1;
                RECT rcB;
                for (int id = 0; id < 2; ++id) {
                    int bx = (id == 0) ? BLEND_BTN_X0 : BLEND_BTN_X1;
                    rcB.left = bx; rcB.top = BLEND_BTN_Y;
                    rcB.right = bx + BLEND_BTN_W; rcB.bottom = BLEND_BTN_Y + BLEND_BTN_H;
                    if (xPos >= rcB.left && xPos <= rcB.right && yPos >= rcB.top && yPos <= rcB.bottom) {
                        newHover = id; break;
                    }
                }
                if (newHover != g_hoverBlend) { g_hoverBlend = newHover; InvalidateRect(hwnd, nullptr, FALSE); }
            }

            // 图层卡片 / 添加按钮悬停检测
            {
                int newHover = -1;
                RECT rc;
                for (int i = 0; i < (int)g_layers.size(); ++i) {
                    GetLayerCardRect(i, &rc);
                    if (xPos >= rc.left && xPos <= rc.right && yPos >= rc.top && yPos <= rc.bottom) { newHover = i; break; }
                }
                bool addHover = false;
                if (newHover == -1) {
                    RECT ar; GetLayerAddRect(&ar);
                    if (xPos >= ar.left && xPos <= ar.right && yPos >= ar.top && yPos <= ar.bottom) addHover = true;
                }
                if (addHover != g_hoverAddLayer || newHover != g_hoverLayer) {
                    g_hoverLayer = newHover; g_hoverAddLayer = addHover;
                    InvalidateRect(hwnd, nullptr, FALSE);
                }
            }

            // 预设按钮悬停检测
            {
                int newHover = -1;
                RECT rcB;
                for (int id = 0; id < 4; ++id) {
                    GetPresetBtnRect(id, &rcB);
                    if (xPos >= rcB.left && xPos <= rcB.right && yPos >= rcB.top && yPos <= rcB.bottom) { newHover = id; break; }
                }
                if (newHover != g_hoverPresetBtn) { g_hoverPresetBtn = newHover; InvalidateRect(hwnd, nullptr, FALSE); }
            }

            return 0;
        }
        
        case WM_MOUSELEAVE: {
            // 鼠标离开窗口，取消悬停状态
            bool needRedraw = false;
            
            if (g_hoverStep != -1) {
                g_hoverStep = -1;
                needRedraw = true;
            }
            
            if (g_hoverBlend != -1) { g_hoverBlend = -1; needRedraw = true; }
            if (g_hoverLayer != -1) { g_hoverLayer = -1; needRedraw = true; }
            if (g_hoverAddLayer)    { g_hoverAddLayer = false; needRedraw = true; }
            if (g_hoverPresetBtn != -1) { g_hoverPresetBtn = -1; needRedraw = true; }
            
            if (g_bCloseButtonHover) {
                g_bCloseButtonHover = false;
                needRedraw = true;
            }
            
            if (g_hoveredCrosshairIndex != -1) {
                g_hoveredCrosshairIndex = -1;
                needRedraw = true;
            }
            
            
            if (needRedraw) {
                InvalidateRect(hwnd, nullptr, FALSE);
            }
            
            return 0;
        }
        
        case WM_LBUTTONDOWN: {
            int xPos = LOWORD(lParam);
            int yPos = HIWORD(lParam);
            
            // 获取窗口大小
            RECT rc;
            GetClientRect(hwnd, &rc);
            
            // 检测是否点击了关闭按钮
            const int closeButtonSize = 40;
            const int closeButtonMargin = 8;  // 关闭按钮专用较小边距
            const int closeButtonX = rc.right - closeButtonMargin - closeButtonSize;
            const int closeButtonY = 0;
            
            if (xPos >= closeButtonX && xPos <= closeButtonX + closeButtonSize &&
                yPos >= closeButtonY && yPos <= closeButtonY + closeButtonSize) {
                // 点击了关闭按钮
                HidePreviewWindow();
                return 0;
            }
            
            // 检测是否点击了Tab标签（一体化滑块）
            const int separatorY = SEP_Y;
            const int tabY = separatorY + 10;
            const int tabHeight = 40;
            const int tabPadding = 4;
            int tabX = MARGIN + tabPadding;
            
            Font tabFont(L"Microsoft YaHei UI", 11, FontStyleRegular);
            Graphics graphics(GetDC(hwnd));
            
            // 计算Tab容器宽度
            int totalTabWidth = 0;
            for (size_t i = 0; i < g_tabGroups.size(); ++i) {
                RectF measureRect;
                graphics.MeasureString(g_tabGroups[i].c_str(), -1, &tabFont, PointF(0, 0), &measureRect);
                totalTabWidth += (int)measureRect.Width + 40;
            }
            int containerWidth = totalTabWidth + tabPadding * 2;
            int containerX = LIBRARY_X;
            
            for (size_t i = 0; i < g_tabGroups.size(); ++i) {
                RectF measureRect;
                graphics.MeasureString(g_tabGroups[i].c_str(), -1, &tabFont, PointF(0, 0), &measureRect);
                int tabWidth = (int)measureRect.Width + 40;
                
                if (xPos >= tabX && xPos <= tabX + tabWidth &&
                    yPos >= tabY && yPos <= tabY + tabHeight) {
                    // 切换Tab
                    g_currentTabIndex = i;
                    InvalidateRect(hwnd, nullptr, FALSE);
                    return 0;
                }
                
                tabX += tabWidth;  // 一体化布局，无间距
            }
            
            // 检测是否点击了Switch滑块（右侧）
            const int switchWidth = 50;   // 与绘制时一致
            const int switchHeight = 26;  // 与绘制时一致
            const int switchX = rc.right - MARGIN - switchWidth;  // 右对齐
            const int switchY = TITLEBAR_HEIGHT + 10;  // 与绘制时一致
            
            if (xPos >= switchX && xPos <= switchX + switchWidth &&
                yPos >= switchY && yPos <= switchY + switchHeight) {
                // 切换准心显示/隐藏
                SendMessage(g_hwndCrosshair, WM_COMMAND, IDM_TOGGLE, 0);
                
                // 直接刷新显示（无动画）
                InvalidateRect(hwnd, nullptr, FALSE);
                return 0;
            }
            
            // 检测是否点击了颜色圆形 - 一行显示
            const int COLOR_SIZE = 26;
            const int COLOR_SPACING = 12;
            int colorStartX = RIGHT_X + 188;
            int colorStartY = TITLEBAR_HEIGHT + 62;
            
            for (size_t i = 0; i < g_colors.size(); ++i) {
                int colorX = colorStartX + i * (COLOR_SIZE + COLOR_SPACING);
                int colorY = colorStartY;
                
                // 计算圆心
                int centerX = colorX + COLOR_SIZE / 2;
                int centerY = colorY + COLOR_SIZE / 2;
                
                // 计算点击点与圆心的距离
                int dx = xPos - centerX;
                int dy = yPos - centerY;
                int distanceSquared = dx * dx + dy * dy;
                int radiusSquared = (COLOR_SIZE / 2) * (COLOR_SIZE / 2);
                
                // 如果在圆内
                if (distanceSquared <= radiusSquared) {
                    // 如果是自定义准心，不应用颜色配置
                    if (g_currentIndex < 0 || g_currentIndex >= (int)g_crosshairs.size() ||
                        !g_crosshairs[g_currentIndex].tintable) {
                        return 0;  // 忽略颜色选择
                    }
                    
                    // 选中这个颜色
                    SelectCurrentCrosshairColor((int)i, g_colors[i].color);
                    // 立即刷新预览窗口显示新颜色
                    InvalidateRect(hwnd, nullptr, TRUE);
                    UpdateWindow(hwnd);
                    return 0;
                }
            }
            
            // 检测是否点击了重置图标（大小行）
            const int resetIconSize = 14;  // 与 DrawResetIcon 尺寸一致
            const int resetIconX = CTRL_RESET_X;
            const int resetIconY = ROW_SCALE_Y - 7;
            
            // 检测点击区域（包含一定的触摸余量）
            if (xPos >= resetIconX - 4 && xPos <= resetIconX + resetIconSize + 4 &&
                yPos >= resetIconY - 4 && yPos <= resetIconY + resetIconSize + 4) {
                // 重置缩放为100%
                g_crosshairScale = 1.0f;
                AdjustCrosshairScale(0);  // 触发更新
                
                // 启动旋转动画
                g_resetIconRotation = 0.0f;
                g_resetIconAnimating = true;
                SetTimer(hwnd, TIMER_RESET_ANIM, 16, nullptr);  // ~60fps
                
                return 0;
            }
            
            // 检测是否点击了缩放滑块
            const int scaleSliderTrackHeight = 4;
            const int scaleSliderTrackY = ROW_SCALE_Y - 2;
            const int scaleThumbSize = 16;
            int scaleThumbY = scaleSliderTrackY + scaleSliderTrackHeight / 2 - scaleThumbSize / 2;
            
            // 计算当前滑块位置
            float scaleNormalizedPos = (g_crosshairScale - SCALE_MIN) / (SCALE_MAX - SCALE_MIN);
            int scaleThumbX = CTRL_TRACK_X + (int)(scaleNormalizedPos * CTRL_TRACK_W);
            
            // 检测是否点击滑块（圆形区域）
            int scaleThumbCenterX = scaleThumbX;
            int scaleThumbCenterY = scaleThumbY + scaleThumbSize / 2;
            int scaleDx = xPos - scaleThumbCenterX;
            int scaleDy = yPos - scaleThumbCenterY;
            
            if (scaleDx * scaleDx + scaleDy * scaleDy <= (scaleThumbSize / 2) * (scaleThumbSize / 2)) {
                // 开始拖拽滑块
                g_isDraggingScaleSlider = true;
                SetCapture(hwnd);  // 捕获鼠标
                return 0;
            }
            
            // 检测是否点击轨道（直接跳转）
            if (xPos >= CTRL_TRACK_X && xPos <= CTRL_TRACK_X + CTRL_TRACK_W &&
                yPos >= scaleSliderTrackY - 10 && yPos <= scaleSliderTrackY + scaleSliderTrackHeight + 10) {
                // 点击轨道，直接跳转到该位置
                float newScaleNormalizedPos = (float)(xPos - CTRL_TRACK_X) / CTRL_TRACK_W;
                newScaleNormalizedPos = std::max(0.0f, std::min(1.0f, newScaleNormalizedPos));
                g_crosshairScale = SCALE_MIN + newScaleNormalizedPos * (SCALE_MAX - SCALE_MIN);
                AdjustCrosshairScale(0);  // 触发更新
                g_isDraggingScaleSlider = true;
                SetCapture(hwnd);
                return 0;
            }
            
            // 检测是否点击了偏移滑块（圆形滑块或轨道）
            {
                const int thumbSize = 16;
                const int trackH = 4;
                int offXThumbX = OFF_TRACK_X + (int)(((float)(g_offsetX - OFFSET_MIN) / (OFFSET_MAX - OFFSET_MIN)) * OFF_TRACK_W);
                int offYThumbX = OFF_TRACK_X + (int)(((float)(g_offsetY - OFFSET_MIN) / (OFFSET_MAX - OFFSET_MIN)) * OFF_TRACK_W);
                int offXThumbCY = (ROW_OFFX_Y - 2) + trackH / 2;
                int offYThumbCY = (ROW_OFFY_Y - 2) + trackH / 2;
                
                bool hitOffX = ((xPos - offXThumbX) * (xPos - offXThumbX) + (yPos - offXThumbCY) * (yPos - offXThumbCY) <= (thumbSize / 2) * (thumbSize / 2))
                    || (xPos >= OFF_TRACK_X && xPos <= OFF_TRACK_X + OFF_TRACK_W && yPos >= (ROW_OFFX_Y - 2) - 10 && yPos <= (ROW_OFFX_Y - 2) + trackH + 10);
                bool hitOffY = ((xPos - offYThumbX) * (xPos - offYThumbX) + (yPos - offYThumbCY) * (yPos - offYThumbCY) <= (thumbSize / 2) * (thumbSize / 2))
                    || (xPos >= OFF_TRACK_X && xPos <= OFF_TRACK_X + OFF_TRACK_W && yPos >= (ROW_OFFY_Y - 2) - 10 && yPos <= (ROW_OFFY_Y - 2) + trackH + 10);
                
                if (hitOffX || hitOffY) {
                    if (hitOffX) g_isDraggingOffsetXSlider = true;
                    if (hitOffY) g_isDraggingOffsetYSlider = true;
                    SetCapture(hwnd);
                    return 0;
                }
                
                // 检测是否点击了偏移重置图标（同时归零 X/Y）
                const int resetIconSize = 14;
                if (xPos >= CTRL_RESET_X - 4 && xPos <= CTRL_RESET_X + resetIconSize + 4 &&
                    yPos >= (ROW_OFFY_Y - 7) - 4 && yPos <= (ROW_OFFY_Y - 7) + resetIconSize + 4) {
                    g_offsetX = 0;
                    g_offsetY = 0;
                    ApplyOffset(0, 0);
                    InvalidateRect(hwnd, nullptr, FALSE);
                    SaveConfig();
                    return 0;
                }
                
                // 检测是否点击了旋转重置图标
                if (xPos >= CTRL_RESET_X - 4 && xPos <= CTRL_RESET_X + 14 + 4 &&
                    yPos >= (ROW_ROT_Y - 7) - 4 && yPos <= (ROW_ROT_Y - 7) + 14 + 4) {
                    ApplyRotation(0.0f);
                    InvalidateRect(hwnd, nullptr, FALSE);
                    return 0;
                }
                
                // 检测是否点击了旋转滑块（圆形滑块或轨道）
                {
                    const int thumbSize = 16;
                    const int trackH = 4;
                    int rotThumbX = ROT_TRACK_X + (int)(((g_crosshairRotation - ROT_MIN) / (ROT_MAX - ROT_MIN)) * ROT_TRACK_W);
                    int rotThumbCY = ROT_TRACK_Y + trackH / 2;
                    bool hitRot = ((xPos - rotThumbX) * (xPos - rotThumbX) + (yPos - rotThumbCY) * (yPos - rotThumbCY) <= (thumbSize / 2) * (thumbSize / 2))
                        || (xPos >= ROT_TRACK_X && xPos <= ROT_TRACK_X + ROT_TRACK_W && yPos >= ROT_TRACK_Y - 10 && yPos <= ROT_TRACK_Y + trackH + 10);
                    if (hitRot) {
                        g_isDraggingRotationSlider = true;
                        SetCapture(hwnd);
                        return 0;
                    }
                }
            }

            // 检测是否点击了参数行的 ± 微调按钮
            {
                RECT rcBtn;
                for (int id = 0; id < 12; ++id) {
                    GetStepBtnRect(id, &rcBtn);
                    if (xPos >= rcBtn.left && xPos <= rcBtn.right &&
                        yPos >= rcBtn.top && yPos <= rcBtn.bottom) {
                        g_pressStep = id;
                        if (id == 0)      ApplyScale(g_crosshairScale - STEP_SCALE_FINE);
                        else if (id == 1) ApplyScale(g_crosshairScale + STEP_SCALE_FINE);
                        else if (id == 2) ApplyOffset(g_offsetX - STEP_OFFSET, g_offsetY);
                        else if (id == 3) ApplyOffset(g_offsetX + STEP_OFFSET, g_offsetY);
                        else if (id == 4) ApplyOffset(g_offsetX, g_offsetY - STEP_OFFSET);
                        else if (id == 5) ApplyOffset(g_offsetX, g_offsetY + STEP_OFFSET);
                        else if (id == 6) ApplyRotation(g_crosshairRotation - STEP_ROT_FINE);
                        else if (id == 7) ApplyRotation(g_crosshairRotation + STEP_ROT_FINE);
                        else if (id == 8) ApplyOpacity(g_crosshairOpacity - STEP_OPACITY);
                        else if (id == 9) ApplyOpacity(g_crosshairOpacity + STEP_OPACITY);
                        else if (id == 10) ApplyLayer(g_crosshairLayer - STEP_LAYER);
                        else if (id == 11) ApplyLayer(g_crosshairLayer + STEP_LAYER);
                        InvalidateRect(hwnd, &rcBtn, FALSE);
                        return 0;
                    }
                }
            }

            // 检测是否点击了重叠模式按钮（自然融合 / 层级覆盖）
            {
                RECT rcB0 = { BLEND_BTN_X0, BLEND_BTN_Y, BLEND_BTN_X0 + BLEND_BTN_W, BLEND_BTN_Y + BLEND_BTN_H };
                RECT rcB1 = { BLEND_BTN_X1, BLEND_BTN_Y, BLEND_BTN_X1 + BLEND_BTN_W, BLEND_BTN_Y + BLEND_BTN_H };
                if (xPos >= rcB0.left && xPos <= rcB0.right && yPos >= rcB0.top && yPos <= rcB0.bottom) {
                    g_pressBlend = 0;
                    g_blendMode = BLEND_NATURAL;
                    RenderCrosshair(); SaveConfig();
                    SyncGlobalsFromSelectedLayer(); UpdateEditControls();
                    InvalidateRect(hwnd, nullptr, FALSE);
                    return 0;
                }
                if (xPos >= rcB1.left && xPos <= rcB1.right && yPos >= rcB1.top && yPos <= rcB1.bottom) {
                    g_pressBlend = 1;
                    g_blendMode = BLEND_LAYER;
                    RenderCrosshair(); SaveConfig();
                    SyncGlobalsFromSelectedLayer(); UpdateEditControls();
                    InvalidateRect(hwnd, nullptr, FALSE);
                    return 0;
                }
            }

            // 检测是否点击了图层条中的卡片 / “+”添加按钮
            {
                int n = (int)g_layers.size();
                for (int i = 0; i < n; ++i) {
                    RECT rcCard = { 0, 0, 0, 0 };
                    GetLayerCardRect(i, &rcCard);
                    if (xPos >= rcCard.left && xPos <= rcCard.right && yPos >= rcCard.top && yPos <= rcCard.bottom) {
                        // 删除按钮（右上角 x）
                        RECT rcDel = { rcCard.right - 28, rcCard.top, rcCard.right, rcCard.top + 28 };
                        if (xPos >= rcDel.left && xPos <= rcDel.right && yPos >= rcDel.top && yPos <= rcDel.bottom) {
                            g_pressLayerDelete = i;
                            RemoveLayerAt(i);
                            InvalidateRect(hwnd, nullptr, FALSE);
                            return 0;
                        }
                        // 显隐切换（底部左侧 ON/OFF）
                        RECT rcVis = { rcCard.left, rcCard.bottom - 22, rcCard.left + 34, rcCard.bottom - 2 };
                        if (xPos >= rcVis.left && xPos <= rcVis.right && yPos >= rcVis.top && yPos <= rcVis.bottom) {
                            g_layers[i].visible = !g_layers[i].visible;
                            RenderCrosshair();
                            SaveConfig();
                            InvalidateRect(hwnd, nullptr, FALSE);
                            return 0;
                        }
                        // 选中该图层
                        g_selectedLayer = i;
                        SyncGlobalsFromSelectedLayer();
                        UpdateEditControls();
                        RenderCrosshair();
                        SaveConfig();
                        InvalidateRect(hwnd, nullptr, FALSE);
                        return 0;
                    }
                }
                // “+”添加按钮：把当前选中的资源库准心再加一层
                RECT rcAdd = { 0, 0, 0, 0 };
                GetLayerAddRect(&rcAdd);
                if (xPos >= rcAdd.left && xPos <= rcAdd.right && yPos >= rcAdd.top && yPos <= rcAdd.bottom) {
                    g_pressAddLayer = 0;
                    AddLayerFromResource(g_selectedLibraryIndex);
                    InvalidateRect(hwnd, nullptr, FALSE);
                    return 0;
                }
            }

            // 检测是否点击了预设工具条按钮（0保存/1加载/2重命名/3删除）
            {
                for (int id = 0; id < 4; ++id) {
                    RECT rcP = { 0, 0, 0, 0 };
                    GetPresetBtnRect(id, &rcP);
                    if (xPos >= rcP.left && xPos <= rcP.right && yPos >= rcP.top && yPos <= rcP.bottom) {
                        g_pressPresetBtn = id;
                        HandlePresetButton(id);
                        InvalidateRect(hwnd, nullptr, FALSE);
                        return 0;
                    }
                }
            }
            
            // 检测点击了哪个准心
            int groupY = tabY + tabHeight + 16;
            int itemIndex = 0;
            
            // 获取当前Tab对应的组名
            std::wstring currentGroup = g_currentTabIndex < g_tabGroups.size() ? g_tabGroups[g_currentTabIndex] : L"";
            
            for (size_t i = 0; i < g_crosshairs.size(); ++i) {
                const auto& crosshair = g_crosshairs[i];
                
                // 只检测当前Tab对应的准心
                if (crosshair.group != currentGroup) {
                    continue;
                }
                
                int row = itemIndex / ITEMS_PER_ROW;
                int col = itemIndex % ITEMS_PER_ROW;
                int x = LIBRARY_X + col * (ITEM_WIDTH + ITEM_GAP);
                int y = groupY + row * (ITEM_HEIGHT + ITEM_GAP);
                
                if (xPos >= x && xPos <= x + ITEM_WIDTH &&
                    yPos >= y && yPos <= y + ITEM_HEIGHT) {
                    // 单次点击：把该准心作为新图层加入
                    g_selectedLibraryIndex = (int)i;
                    SendMessage(g_hwndCrosshair, WM_PREVIEW_SELECT, i, 0);
                    return 0;
                }
                
                itemIndex++;
            }
            
            
            return 0;
        }
        
        case WM_RBUTTONDOWN: {
            // 右键点击：如果是自定义准心，显示删除菜单
            int xPos = LOWORD(lParam);
            int yPos = HIWORD(lParam);
            
            // 获取窗口大小
            RECT rc;
            GetClientRect(hwnd, &rc);
            
            // 检测点击了哪个准心
            const int separatorY = SEP_Y;
            const int tabY = separatorY + 10;
            const int tabHeight = 40;
            int groupY = tabY + tabHeight + 16;
            int itemIndex = 0;
            
            // 获取当前Tab对应的组名
            std::wstring currentGroup = g_currentTabIndex < g_tabGroups.size() ? g_tabGroups[g_currentTabIndex] : L"";
            
            for (size_t i = 0; i < g_crosshairs.size(); ++i) {
                const auto& crosshair = g_crosshairs[i];
                
                // 只检测当前Tab对应的准心
                if (crosshair.group != currentGroup) {
                    continue;
                }
                
                int row = itemIndex / ITEMS_PER_ROW;
                int col = itemIndex % ITEMS_PER_ROW;
                int x = LIBRARY_X + col * (ITEM_WIDTH + ITEM_GAP);
                int y = groupY + row * (ITEM_HEIGHT + ITEM_GAP);
                
                if (xPos >= x && xPos <= x + ITEM_WIDTH &&
                    yPos >= y && yPos <= y + ITEM_HEIGHT) {
                    // 右键点击自定义准心时显示删除菜单
                    if (IsCustomCrosshair(i)) {
                        g_rightClickedCrosshairIndex = i;
                        
                        // 显示自定义暗色菜单
                        POINT pt = {xPos, yPos};
                        ClientToScreen(hwnd, &pt);
                        ShowDeleteMenu(hwnd, pt.x, pt.y);
                        return 0;
                    }
                }
                
                itemIndex++;
            }
            
            return 0;
        }
        
        case WM_LBUTTONUP: {
            // 释放鼠标按键，结束拖拽
            if (g_isDraggingScaleSlider || g_isDraggingOffsetXSlider || g_isDraggingOffsetYSlider || g_isDraggingRotationSlider) {
                g_isDraggingScaleSlider = false;
                g_isDraggingOffsetXSlider = false;
                g_isDraggingOffsetYSlider = false;
                g_isDraggingRotationSlider = false;
                ReleaseCapture();  // 释放鼠标捕获
                SaveConfig();  // 拖拽结束后保存配置
            }
            // 清除 ± 微调按钮的按下状态
            if (g_pressStep != -1) {
                RECT rcBtn;
                GetStepBtnRect(g_pressStep, &rcBtn);
                g_pressStep = -1;
                InvalidateRect(hwnd, &rcBtn, FALSE);
            }
            // 清除其它按钮的按下状态
            if (g_pressBlend != -1) { g_pressBlend = -1; InvalidateRect(hwnd, nullptr, FALSE); }
            if (g_pressLayerDelete != -1) { g_pressLayerDelete = -1; InvalidateRect(hwnd, nullptr, FALSE); }
            if (g_pressAddLayer != -1) { g_pressAddLayer = -1; InvalidateRect(hwnd, nullptr, FALSE); }
            if (g_pressPresetBtn != -1) { g_pressPresetBtn = -1; InvalidateRect(hwnd, nullptr, FALSE); }
            return 0;
        }
        
        case WM_NCHITTEST: {
            // 允许通过标题栏拖动窗口
            LRESULT hit = DefWindowProc(hwnd, msg, wParam, lParam);
            if (hit == HTCLIENT) {
                POINT pt = {LOWORD(lParam), HIWORD(lParam)};
                ScreenToClient(hwnd, &pt);
                
                // 如果点击在标题栏区域（不包括关闭按钮）
                RECT rc;
                GetClientRect(hwnd, &rc);
                const int closeButtonSize = 40;
                const int closeButtonMargin = 8;  // 关闭按钮专用较小边距
                const int closeButtonX = rc.right - closeButtonMargin - closeButtonSize;
                
                if (pt.y >= 0 && pt.y <= TITLEBAR_HEIGHT && 
                    !(pt.x >= closeButtonX && pt.x <= closeButtonX + closeButtonSize)) {
                    return HTCAPTION;  // 可拖动
                }
            }
            return hit;
        }
        
        case WM_KEYDOWN: {
            if (wParam == VK_RETURN) {
                HWND f = GetFocus();
                if (f == g_hEditScale || f == g_hEditOffsetX || f == g_hEditOffsetY ||
                    f == g_hEditRotation || f == g_hEditOpacity || f == g_hEditLayer) {
                    SetFocus(hwnd);  // 转移焦点，触发 EN_KILLFOCUS 以应用数值
                    return 0;
                }
            }
            break;
        }
        
        case WM_COMMAND: {
            int wmId = LOWORD(wParam);
            int wmEvent = HIWORD(wParam);
            
            // 处理数值输入框的更改/失焦
            if (wmEvent == EN_CHANGE || wmEvent == EN_KILLFOCUS) {
                // 防止 UpdateEditControls 内 SetWindowText 触发的 EN_CHANGE 造成递归
                if (g_bUpdatingEdits) return 0;
                HWND from = (HWND)lParam;
                wchar_t buf[64];
                bool applyEdit = (wmEvent == EN_KILLFOCUS);
                if (wmEvent == EN_CHANGE && GetWindowText(from, buf, 64) > 0) {
                    bool hasDigit = false;
                    for (wchar_t* p = buf; *p; ++p) if (iswdigit(*p)) { hasDigit = true; break; }
                    if (hasDigit) applyEdit = true;
                }
                // 预设名称输入框：直接保存文本，不做数值解析
                if (from == g_hEditPresetName) {
                    wchar_t nbuf[256];
                    if (GetWindowText(from, nbuf, 256) > 0) g_currentPresetName = nbuf;
                    return 0;
                }
                if (applyEdit && GetWindowText(from, buf, 64) > 0) {
                    if (from == g_hEditScale) {
                        ApplyScale((float)_wtof(buf) / 100.0f);
                    } else if (from == g_hEditOffsetX) {
                        ApplyOffset(_wtoi(buf), g_offsetY);
                    } else if (from == g_hEditOffsetY) {
                        ApplyOffset(g_offsetX, _wtoi(buf));
                    } else if (from == g_hEditRotation) {
                        ApplyRotation((float)_wtof(buf));
                    } else if (from == g_hEditOpacity) {
                        ApplyOpacity(_wtoi(buf));
                    } else if (from == g_hEditLayer) {
                        ApplyLayer(_wtoi(buf));
                    }
                }
                if (wmEvent == EN_KILLFOCUS) UpdateEditControls();
                return 0;
            }
            
            if (wmId == IDM_DELETE_CROSSHAIR) {
                // 删除右键点击的准心
                if (g_rightClickedCrosshairIndex >= 0 && g_rightClickedCrosshairIndex < g_crosshairs.size()) {
                    DeleteCustomCrosshair(g_rightClickedCrosshairIndex);
                    g_rightClickedCrosshairIndex = -1;
                }
                return 0;
            }
            
            return DefWindowProc(hwnd, msg, wParam, lParam);
        }
        
        case WM_CLOSE:
            HidePreviewWindow();
            return 0;
            
        case WM_DESTROY:
            // Switch动画已移除，不再需要清理定时器
            return 0;
    }
    
    return DefWindowProc(hwnd, msg, wParam, lParam);
}

// 创建预览窗口
void CreatePreviewWindow() {
    if (g_hwndPreview) return;
    
    int width = 1180;
    int height = 760;
    
    int screenWidth = GetSystemMetrics(SM_CXSCREEN);
    int screenHeight = GetSystemMetrics(SM_CYSCREEN);
    int x = (screenWidth - width) / 2;
    int y = (screenHeight - height) / 2;
    
    g_hwndPreview = CreateWindowEx(
        WS_EX_APPWINDOW,  // 在任务栏显示按钮，方便随时重新打开设置界面
        PREVIEW_CLASS_NAME,
        L"Crosshair Studio - 准心编辑器",
        WS_OVERLAPPEDWINDOW | WS_CLIPCHILDREN,
        x, y, width, height,
        nullptr,
        nullptr,
        g_hInst,
        nullptr
    );

    // 设置圆角与外观
    if (g_hwndPreview) {
        DragAcceptFiles(g_hwndPreview, TRUE);
        SendMessage(g_hwndPreview, WM_SETICON, ICON_BIG, (LPARAM)g_hAppIcon);
        SendMessage(g_hwndPreview, WM_SETICON, ICON_SMALL, (LPARAM)g_hAppIconSmall);
        BOOL darkMode = UI::IsLightTheme() ? FALSE : TRUE;
        DwmSetWindowAttribute(g_hwndPreview, 20, &darkMode, sizeof(darkMode));
        // 设置窗口圆角（Windows 11）
        int corner = 2;  // DWMWCP_ROUND
        DwmSetWindowAttribute(g_hwndPreview, 33, &corner, sizeof(corner));
    }
    
    // 创建数值输入框（精确设定大小/偏移/旋转）
    if (g_hwndPreview) {
        DWORD editStyle = WS_CHILD | WS_VISIBLE | WS_BORDER | ES_CENTER | ES_AUTOHSCROLL;
        g_hEditScale = CreateWindowEx(0, L"EDIT", L"", editStyle,
            CTRL_EDIT_X, ROW_SCALE_Y - 10, CTRL_EDIT_W, 20, g_hwndPreview, (HMENU)IDC_EDIT_SCALE, g_hInst, nullptr);
        g_hEditOffsetX = CreateWindowEx(0, L"EDIT", L"", editStyle,
            CTRL_EDIT_X, ROW_OFFX_Y - 10, CTRL_EDIT_W, 20, g_hwndPreview, (HMENU)IDC_EDIT_OFFSETX, g_hInst, nullptr);
        g_hEditOffsetY = CreateWindowEx(0, L"EDIT", L"", editStyle,
            CTRL_EDIT_X, ROW_OFFY_Y - 10, CTRL_EDIT_W, 20, g_hwndPreview, (HMENU)IDC_EDIT_OFFSETY, g_hInst, nullptr);
        g_hEditRotation = CreateWindowEx(0, L"EDIT", L"", editStyle,
            CTRL_EDIT_X, ROW_ROT_Y - 10, CTRL_EDIT_W, 20, g_hwndPreview, (HMENU)IDC_EDIT_ROTATION, g_hInst, nullptr);
        g_hEditHorizontalCompression = CreateWindowEx(0, L"EDIT", L"", editStyle,
            CTRL_EDIT_X, ROW_ROT_Y - 10, CTRL_EDIT_W, 20, g_hwndPreview,
            (HMENU)IDC_EDIT_HORIZONTAL_COMPRESSION, g_hInst, nullptr);
        g_hEditVerticalCompression = CreateWindowEx(0, L"EDIT", L"", editStyle,
            CTRL_EDIT_X, ROW_ROT_Y - 10, CTRL_EDIT_W, 20, g_hwndPreview,
            (HMENU)IDC_EDIT_VERTICAL_COMPRESSION, g_hInst, nullptr);
        g_hEditOpacity = CreateWindowEx(0, L"EDIT", L"", editStyle,
            CTRL_EDIT_X, ROW_OPACITY_Y - 10, CTRL_EDIT_W, 20, g_hwndPreview, (HMENU)IDC_EDIT_OPACITY, g_hInst, nullptr);
        g_hEditLayer = CreateWindowEx(0, L"EDIT", L"", editStyle,
            CTRL_EDIT_X, ROW_LAYER_Y - 10, CTRL_EDIT_W, 20, g_hwndPreview, (HMENU)IDC_EDIT_LAYER, g_hInst, nullptr);
        g_hEditPresetName = CreateWindowEx(0, L"EDIT", L"", editStyle | WS_BORDER,
            PRESET_EDIT_X, PRESET_BAR_Y, PRESET_EDIT_W, 20, g_hwndPreview, (HMENU)IDC_EDIT_PRESETNAME, g_hInst, nullptr);
        
        g_uiEditFont = CreateFontW(-15, 0, 0, 0, FW_MEDIUM, FALSE, FALSE, FALSE,
            DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
            CLEARTYPE_QUALITY, DEFAULT_PITCH | FF_DONTCARE, UI::FONT);
        HFONT hFont = g_uiEditFont ? g_uiEditFont : (HFONT)GetStockObject(DEFAULT_GUI_FONT);
        SendMessage(g_hEditScale, WM_SETFONT, (WPARAM)hFont, TRUE);
        SendMessage(g_hEditOffsetX, WM_SETFONT, (WPARAM)hFont, TRUE);
        SendMessage(g_hEditOffsetY, WM_SETFONT, (WPARAM)hFont, TRUE);
        SendMessage(g_hEditRotation, WM_SETFONT, (WPARAM)hFont, TRUE);
        SendMessage(g_hEditHorizontalCompression, WM_SETFONT, (WPARAM)hFont, TRUE);
        SendMessage(g_hEditVerticalCompression, WM_SETFONT, (WPARAM)hFont, TRUE);
        SendMessage(g_hEditOpacity, WM_SETFONT, (WPARAM)hFont, TRUE);
        SendMessage(g_hEditLayer, WM_SETFONT, (WPARAM)hFont, TRUE);
        SendMessage(g_hEditPresetName, WM_SETFONT, (WPARAM)hFont, TRUE);
        
        UpdateEditControls();
        LayoutMainEditControls(g_hwndPreview);
    }
}

// 把当前数值同步到设置窗口的输入框（跳过正在编辑的框）
void UpdateEditControls() {
    g_bUpdatingEdits = true;  // 进入批量更新，屏蔽 EN_CHANGE 递归
    wchar_t buf[32];
    HWND focus = GetFocus();
    if (g_hEditScale && g_hEditScale != focus) {
        swprintf(buf, 32, L"%.1f", g_crosshairScale * 100.0f);
        SetWindowText(g_hEditScale, buf);
    }
    if (g_hEditOffsetX && g_hEditOffsetX != focus) {
        swprintf(buf, 32, L"%+d", g_offsetX);
        SetWindowText(g_hEditOffsetX, buf);
    }
    if (g_hEditOffsetY && g_hEditOffsetY != focus) {
        swprintf(buf, 32, L"%+d", g_offsetY);
        SetWindowText(g_hEditOffsetY, buf);
    }
    if (g_hEditRotation && g_hEditRotation != focus) {
        swprintf(buf, 32, L"%.1f", g_crosshairRotation);
        SetWindowText(g_hEditRotation, buf);
    }
    if (g_hEditHorizontalCompression && g_hEditHorizontalCompression != focus) {
        swprintf(buf, 32, L"%.1f", g_horizontalCompression);
        SetWindowText(g_hEditHorizontalCompression, buf);
    }
    if (g_hEditVerticalCompression && g_hEditVerticalCompression != focus) {
        swprintf(buf, 32, L"%.1f", g_verticalCompression);
        SetWindowText(g_hEditVerticalCompression, buf);
    }
    if (g_hEditOpacity && g_hEditOpacity != focus) {
        swprintf(buf, 32, L"%d", g_crosshairOpacity);
        SetWindowText(g_hEditOpacity, buf);
    }
    if (g_hEditLayer && g_hEditLayer != focus) {
        swprintf(buf, 32, L"%d", g_crosshairLayer);
        SetWindowText(g_hEditLayer, buf);
    }
    if (g_hEditPresetName && g_hEditPresetName != focus) {
        SetWindowText(g_hEditPresetName, g_currentPresetName.c_str());
    }
    g_bUpdatingEdits = false;
}

// 显示预览窗口
void ShowPreviewWindow() {
    if (!g_hwndPreview) {
        CreatePreviewWindow();
    }
    if (g_hwndPreview) {
        ShowWindow(g_hwndPreview, IsIconic(g_hwndPreview) ? SW_RESTORE : SW_SHOW);
        // 用 SetWindowPos + SWP_SHOWWINDOW 强制显示，
        // 避免进程首次 ShowWindow 被 STARTUPINFO 的 nCmdShow 覆盖而导致窗口不可见
        SetWindowPos(g_hwndPreview, HWND_TOP, 0, 0, 0, 0,
            SWP_SHOWWINDOW | SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
        SetForegroundWindow(g_hwndPreview);
        g_bPreviewWindowVisible = true;
    }
}

void TogglePixelPreviewWindow() {
    SetMainPanel(g_activePanel == UI::PanelId::Calibration
        ? UI::PanelId::Editor : UI::PanelId::Calibration);
}

void CloseCalibrationWindow() {
    if (!g_calibrationActive && !g_bPixelPreviewVisible) return;
    WaitForInteractiveRenderWorker();
    if (g_calibrationFullscreen) ToggleCalibrationFullscreen();
    g_calibrationActive = false;
    g_bPixelPreviewVisible = false;
    g_calibrationDraggingRow = -1;
    if (g_bVisible) {
        RenderCrosshair(false);
        ShowWindow(g_hwndCrosshair, SW_SHOWNOACTIVATE);
        UpdateOverlayZOrder();
    } else {
        ShowWindow(g_hwndCrosshair, SW_HIDE);
    }
    RenderCenterDot();
    if (g_hwndPreview) InvalidateRect(g_hwndPreview, nullptr, FALSE);
}

// 隐藏预览窗口
void HidePreviewWindow() {
    if (g_hwndPreview) {
        if (g_calibrationActive || g_bPixelPreviewVisible) {
            CloseCalibrationWindow();
            g_activePanel = UI::PanelId::Editor;
        }
        ShowWindow(g_hwndPreview, SW_HIDE);
        g_bPreviewWindowVisible = false;
    }
}

// GDI+ applies tint and opacity in one pass. The previous implementation
// allocated and scanned a full bitmap on every mouse move.
void DrawColoredImage(Graphics& graphics, Image* img, int x, int y, int width, int height, const Color& tintColor, float opacity) {
    if (!img || width < 1 || height < 1) return;

    RectF destination((REAL)x, (REAL)y, (REAL)width, (REAL)height);
    RectF source(0, 0, (REAL)img->GetWidth(), (REAL)img->GetHeight());
    DrawColoredImageRegion(graphics, img, destination, source, tintColor, opacity);
}

void DrawColoredImageRegion(Graphics& graphics, Image* img, const RectF& destination,
    const RectF& source, const Color& tintColor, float opacity) {
    if (!img || destination.Width <= 0.0f || destination.Height <= 0.0f ||
        source.Width <= 0.0f || source.Height <= 0.0f) return;

    ColorMatrix matrix = {};
    matrix.m[3][3] = std::max(0.0f, std::min(1.0f, opacity));
    matrix.m[4][0] = tintColor.GetR() / 255.0f;
    matrix.m[4][1] = tintColor.GetG() / 255.0f;
    matrix.m[4][2] = tintColor.GetB() / 255.0f;
    matrix.m[4][4] = 1.0f;

    ImageAttributes attributes;
    attributes.SetColorMatrix(&matrix, ColorMatrixFlagsDefault, ColorAdjustTypeBitmap);
    graphics.DrawImage(img, destination, source, UnitPixel, &attributes);
}

// 应用颜色到准心
void ApplyColorToCrosshair() {
    // 将当前颜色写回选中图层
    SyncSelectedLayerFromGlobals();

    if (g_hwndCrosshair) {
        RenderCrosshair();
    }
    
    // 如果预览窗口打开，也刷新它
    if (g_hwndPreview && g_bPreviewWindowVisible) {
        InvalidateRect(g_hwndPreview, nullptr, TRUE);
        UpdateWindow(g_hwndPreview);
    }
}

void SelectCurrentCrosshairColor(int index, const Color& color) {
    if (g_selectedLayer < 0 || g_selectedLayer >= (int)g_layers.size() ||
        !g_layers[g_selectedLayer].tintable) return;
    g_currentColorIndex = CrosshairPalette::IsPresetIndex(index) ? index : -1;
    g_currentCrosshairColor = Color(255, color.GetR(), color.GetG(), color.GetB());
    ApplyColorToCrosshair();
    SaveConfig();
}

bool ChooseCurrentCrosshairColor(HWND owner) {
    if (g_selectedLayer < 0 || g_selectedLayer >= (int)g_layers.size() ||
        !g_layers[g_selectedLayer].tintable) return false;
    Color selected;
    if (!CrosshairPalette::Choose(owner, g_currentCrosshairColor, selected)) return false;
    SelectCurrentCrosshairColor(CrosshairPalette::FindPreset(selected), selected);
    return true;
}

// 缓动函数 - EaseInOutCubic（三次方缓动）
// 提供平滑的加速和减速效果
float EaseInOutCubic(float t) {
    if (t < 0.5f) {
        return 4.0f * t * t * t;  // 前半段加速
    } else {
        float f = (2.0f * t - 2.0f);
        return 0.5f * f * f * f + 1.0f;  // 后半段减速
    }
}

// 调整准心缩放
void AdjustCrosshairScale(float delta) {
    ApplyScale(g_crosshairScale + delta);
}

// 调整准心位置偏移（dx/dy 为增量，单位像素）
void AdjustCrosshairOffset(int dx, int dy) {
    ApplyOffset(g_offsetX + dx, g_offsetY + dy);
}

// 直接设定缩放比例（并刷新显示/同步输入框/保存）
void ApplyScale(float v) {
    g_crosshairScale = std::round(std::max(SCALE_MIN, std::min(SCALE_MAX, v)) * 1000.0f) / 1000.0f;
    SyncSelectedLayerFromGlobals();
    RenderCrosshair();
    if (g_hwndPreview && g_bPreviewWindowVisible) {
        InvalidateRect(g_hwndPreview, nullptr, FALSE);
    }
    UpdateEditControls();
    SaveConfig();
}

// 直接设定位置偏移（并刷新显示/同步输入框/保存）
void ApplyOffset(int x, int y) {
    g_offsetX = std::max(OFFSET_MIN, std::min(OFFSET_MAX, x));
    g_offsetY = std::max(OFFSET_MIN, std::min(OFFSET_MAX, y));
    SyncSelectedLayerFromGlobals();
    if (!TryMoveSingleLayerSurface()) RenderCrosshair();
    if (g_hwndPreview && g_bPreviewWindowVisible) {
        InvalidateRect(g_hwndPreview, nullptr, FALSE);
    }
    UpdateEditControls();
    SaveConfig();
}

// 直接设定旋转角度（并刷新显示/同步输入框/保存）
void ApplyRotation(float r) {
    g_crosshairRotation = std::round(std::max(ROT_MIN, std::min(ROT_MAX, r)) * 10.0f) / 10.0f;
    SyncSelectedLayerFromGlobals();
    RenderCrosshair();
    if (g_hwndPreview && g_bPreviewWindowVisible) {
        InvalidateRect(g_hwndPreview, nullptr, FALSE);
    }
    UpdateEditControls();
    SaveConfig();
}

void ApplyHorizontalCompression(float value) {
    g_horizontalCompression = std::round(
        std::max(COMPRESSION_MIN, std::min(COMPRESSION_MAX, value)) * 10.0f) / 10.0f;
    SyncSelectedLayerFromGlobals();
    RenderCrosshair();
    if (g_hwndPreview && g_bPreviewWindowVisible) InvalidateRect(g_hwndPreview, nullptr, FALSE);
    UpdateEditControls();
    SaveConfig();
}

void ApplyVerticalCompression(float value) {
    g_verticalCompression = std::round(
        std::max(COMPRESSION_MIN, std::min(COMPRESSION_MAX, value)) * 10.0f) / 10.0f;
    SyncSelectedLayerFromGlobals();
    RenderCrosshair();
    if (g_hwndPreview && g_bPreviewWindowVisible) InvalidateRect(g_hwndPreview, nullptr, FALSE);
    UpdateEditControls();
    SaveConfig();
}

// 绘制一个水平滑块（轨道 + 已填充部分 + 滑块），返回滑块中心X坐标
// 把选中图层的参数同步到全局量（用于刷新 UI 输入框/滑块）
void SyncGlobalsFromSelectedLayer() {
    if (g_selectedLayer < 0 || g_selectedLayer >= (int)g_layers.size()) return;
    const CrosshairLayer& L = g_layers[g_selectedLayer];
    g_crosshairScale = L.scale;
    g_offsetX = L.offsetX;
    g_offsetY = L.offsetY;
    g_crosshairRotation = L.rotation;
    g_horizontalCompression = L.horizontalCompression;
    g_verticalCompression = L.verticalCompression;
    g_crosshairOpacity = L.opacity;
    g_crosshairLayer = L.layer;
    g_currentColorIndex = L.colorIndex;
    g_currentCrosshairColor = L.tintColor;
    if (!CrosshairPalette::IsPresetIndex(g_currentColorIndex) ||
        CrosshairPalette::FindPreset(g_currentCrosshairColor) != g_currentColorIndex) {
        g_currentColorIndex = CrosshairPalette::FindPreset(g_currentCrosshairColor);
    }
}

// 把全局量（来自 UI）写回选中图层
void SyncSelectedLayerFromGlobals() {
    if (g_selectedLayer < 0 || g_selectedLayer >= (int)g_layers.size()) return;
    CrosshairLayer& L = g_layers[g_selectedLayer];
    L.scale = g_crosshairScale;
    L.offsetX = g_offsetX;
    L.offsetY = g_offsetY;
    L.rotation = g_crosshairRotation;
    L.horizontalCompression = g_horizontalCompression;
    L.verticalCompression = g_verticalCompression;
    L.opacity = g_crosshairOpacity;
    L.layer = g_crosshairLayer;
    L.colorIndex = g_currentColorIndex;
    L.tintColor = g_currentCrosshairColor;
}

// 按重叠模式计算绘制顺序（自然融合=列表顺序；层级覆盖=按 layer 升序）
void BuildRenderOrder(std::vector<int>& order) {
    order.clear();
    for (int i = 0; i < (int)g_layers.size(); ++i) order.push_back(i);
    if (g_blendMode == BLEND_LAYER) {
        std::stable_sort(order.begin(), order.end(),
            [](int a, int b) { return g_layers[a].layer < g_layers[b].layer; });
    }
}

// 从资源库追加一个新图层
void AddLayerFromResource(int resIndex) {
    if (resIndex < 0 || resIndex >= (int)g_crosshairs.size()) return;
    CrosshairLayer L;
    L.name = g_crosshairs[resIndex].name;
    L.path = g_crosshairs[resIndex].path;
    L.group = g_crosshairs[resIndex].group;
    L.custom = IsCustomCrosshair(resIndex);
    L.tintable = g_crosshairs[resIndex].tintable;
    L.img = Image::FromFile(g_crosshairs[resIndex].path.c_str());
    if (!L.img || L.img->GetLastStatus() != Ok) {
        if (L.img) delete L.img;
        return;
    }
    PrimeImageRenderCaches(L.path, L.img);
    L.colorIndex = g_currentColorIndex;
    L.tintColor = g_currentCrosshairColor;
    int maxLayer = 0;
    for (auto& x : g_layers) if (x.layer > maxLayer) maxLayer = x.layer;
    L.layer = maxLayer + 1;  // 新层默认在最上
    g_layers.push_back(L);
    g_selectedLayer = (int)g_layers.size() - 1;
    SyncGlobalsFromSelectedLayer();
    RenderCrosshair();
    SaveConfig();
    if (g_hwndPreview && g_bPreviewWindowVisible) InvalidateRect(g_hwndPreview, nullptr, FALSE);
}

// 删除指定图层
void RemoveLayerAt(int idx) {
    if (idx < 0 || idx >= (int)g_layers.size()) return;
    if (g_layers[idx].img) { delete g_layers[idx].img; g_layers[idx].img = nullptr; }
    g_layers.erase(g_layers.begin() + idx);
    if (g_selectedLayer >= (int)g_layers.size()) g_selectedLayer = (int)g_layers.size() - 1;
    if (g_selectedLayer < 0) g_selectedLayer = 0;
    SyncGlobalsFromSelectedLayer();
    RenderCrosshair();
    SaveConfig();
    if (g_hwndPreview && g_bPreviewWindowVisible) InvalidateRect(g_hwndPreview, nullptr, FALSE);
}

// 直接设定透明度（并刷新/保存）
void ApplyOpacity(int v) {
    g_crosshairOpacity = std::max(OPACITY_MIN, std::min(OPACITY_MAX, v));
    SyncSelectedLayerFromGlobals();
    RenderCrosshair();
    if (g_hwndPreview && g_bPreviewWindowVisible) {
        InvalidateRect(g_hwndPreview, nullptr, FALSE);
    }
    UpdateEditControls();
    SaveConfig();
}

// 直接设定层级（并刷新/保存）
void ApplyLayer(int v) {
    g_crosshairLayer = std::max(LAYER_MIN, std::min(LAYER_MAX, v));
    SyncSelectedLayerFromGlobals();
    RenderCrosshair();
    if (g_hwndPreview && g_bPreviewWindowVisible) {
        InvalidateRect(g_hwndPreview, nullptr, FALSE);
    }
    UpdateEditControls();
    SaveConfig();
}

// 图层卡片矩形
void GetLayerCardRect(int i, RECT* rc) {
    int x = MARGIN + i * (LAYER_CARD_W + LAYER_CARD_GAP);
    rc->left = x; rc->top = LAYER_BAR_Y;
    rc->right = x + LAYER_CARD_W; rc->bottom = LAYER_BAR_Y + LAYER_CARD_H;
}

// "+" 添加图层按钮矩形
void GetLayerAddRect(RECT* rc) {
    int x = MARGIN + (int)g_layers.size() * (LAYER_CARD_W + LAYER_CARD_GAP);
    rc->left = x;
    rc->top = LAYER_BAR_Y + LAYER_CARD_H / 2 - LAYER_ADD_W / 2;
    rc->right = x + LAYER_ADD_W;
    rc->bottom = rc->top + LAYER_ADD_W;
}

// 预设按钮矩形（0=保存,1=加载,2=重命名,3=删除）
void GetPresetBtnRect(int id, RECT* rc) {
    int x = PRESET_EDIT_X + id * (PRESET_BTN_W + PRESET_BTN_GAP);
    rc->left = x; rc->top = PRESET_BTN_Y;
    rc->right = x + PRESET_BTN_W; rc->bottom = PRESET_BTN_Y + PRESET_BTN_H;
}

int DrawSliderControl(Graphics& graphics, int trackX, int trackY, int trackW, float fill) {
    const int trackH = 4;
    const int r = trackH / 2;
    
    // 轨道背景（圆角矩形）
    GraphicsPath track;
    track.AddArc(trackX, trackY, r * 2, r * 2, 180, 90);
    track.AddArc(trackX + trackW - r * 2, trackY, r * 2, r * 2, 270, 90);
    track.AddArc(trackX + trackW - r * 2, trackY + trackH - r * 2, r * 2, r * 2, 0, 90);
    track.AddArc(trackX, trackY + trackH - r * 2, r * 2, r * 2, 90, 90);
    track.CloseFigure();
    SolidBrush trackBrush(UI::BORDER);
    graphics.FillPath(&trackBrush, &track);
    
    // 滑块位置
    int thumbX = trackX + (int)(fill * trackW);
    
    // Filled track uses the shared accent color.
    GraphicsPath filled;
    filled.AddArc(trackX, trackY, r * 2, r * 2, 180, 90);
    filled.AddLine(trackX + r, trackY, thumbX, trackY);
    filled.AddLine(thumbX, trackY, thumbX, trackY + trackH);
    filled.AddLine(thumbX, trackY + trackH, trackX + r, trackY + trackH);
    filled.AddArc(trackX, trackY + trackH - r * 2, r * 2, r * 2, 90, 90);
    filled.CloseFigure();
    SolidBrush filledBrush(UI::ACCENT);
    graphics.FillPath(&filledBrush, &filled);
    
    // 滑块按钮（圆形）
    const int thumbSize = 16;
    int thumbY = trackY + trackH / 2 - thumbSize / 2;
    
    SolidBrush shadow(Color(40, 0, 0, 0));
    graphics.FillEllipse(&shadow, thumbX - thumbSize / 2 + 1, thumbY + 1, thumbSize, thumbSize);
    
    SolidBrush thumb(UI::TEXT);
    graphics.FillEllipse(&thumb, thumbX - thumbSize / 2, thumbY, thumbSize, thumbSize);
    
    Pen border(UI::BORDER, 1.0f);
    graphics.DrawEllipse(&border, thumbX - thumbSize / 2, thumbY, thumbSize, thumbSize);
    
    return thumbX;
}

// 获取 ± 微调按钮的矩形区域（id 0..7）
// 0=大小-,1=大小+;2=水平-,3=水平+;4=垂直-,5=垂直+;6=旋转-,7=旋转+
void GetStepBtnRect(int id, RECT* rc) {
    int rowY[6] = { ROW_SCALE_Y, ROW_OFFX_Y, ROW_OFFY_Y, ROW_ROT_Y, ROW_OPACITY_Y, ROW_LAYER_Y };
    int cy = rowY[id / 2];
    int bx = (id % 2 == 0) ? CTRL_BTN_MINUS_X : CTRL_BTN_PLUS_X;
    rc->left = bx;
    rc->top = cy - CTRL_BTN / 2;
    rc->right = bx + CTRL_BTN;
    rc->bottom = cy + CTRL_BTN / 2;
}

// 绘制刷新/重置图标（14px 圆弧箭头，支持旋转动画）
void DrawResetIcon(Graphics& graphics, int x, int y) {
    const int size = 14;
    GraphicsState state = graphics.Save();
    int cx = x + size / 2;
    int cy = y + size / 2;
    if (g_resetIconRotation != 0.0f) {
        graphics.TranslateTransform(cx, cy);
        graphics.RotateTransform(g_resetIconRotation);
        graphics.TranslateTransform(-cx, -cy);
    }
    Pen pen(Color(180, 160, 160, 160), 1.5f);
    pen.SetStartCap(LineCapRound);
    pen.SetEndCap(LineCapArrowAnchor);
    graphics.DrawArc(&pen, x, y, size, size, 45, 270);
    graphics.Restore(state);
}

// 绘制圆形 ± 微调按钮（带悬停/按下高亮）
void DrawStepButton(Graphics& graphics, int id, const wchar_t* sign) {
    RECT rc;
    GetStepBtnRect(id, &rc);

    bool hover = (g_hoverStep == id);
    bool press = (g_pressStep == id);

    Color bg = press ? UI::ACCENT
              : hover ? UI::SURFACE_ALT
                      : UI::SURFACE;
    SolidBrush brush(bg);
    graphics.FillEllipse(&brush, rc.left, rc.top, CTRL_BTN, CTRL_BTN);

    Pen border(hover ? UI::ACCENT : UI::BORDER, 1.0f);
    graphics.DrawEllipse(&border, rc.left, rc.top, CTRL_BTN, CTRL_BTN);

    Font font(L"Microsoft YaHei UI", 13, FontStyleBold);
    SolidBrush txt(press ? Color(255, 8, 32, 24) : UI::TEXT);
    StringFormat sf;
    sf.SetAlignment(StringAlignmentCenter);
    sf.SetLineAlignment(StringAlignmentCenter);
    RectF rf((float)rc.left, (float)rc.top, (float)CTRL_BTN, (float)CTRL_BTN);
    graphics.DrawString(sign, -1, &font, rf, &sf, &txt);
}

// 保存配置到INI文件
// 把当前图层与全局设置写入指定 INI 文件（includeGlobal=含可见/颜色/当前索引）
static std::wstring ThemeColorValue(const Color& color) {
    return CrosshairPalette::Serialize(color);
}

static Color ReadProfileColor(const wchar_t* section, const wchar_t* key,
    const Color& fallback, const std::wstring& path) {
    const std::wstring fallbackText = CrosshairPalette::Serialize(fallback);
    wchar_t value[32] = {};
    GetPrivateProfileStringW(section, key, fallbackText.c_str(), value, _countof(value), path.c_str());
    return CrosshairPalette::Deserialize(value, fallback);
}

static Color ReadThemeColor(const wchar_t* key, const Color& fallback, const std::wstring& path) {
    return ReadProfileColor(L"Settings", key, fallback, path);
}

void WriteLayersToFile(const std::wstring& path, bool includeGlobal) {
    if (path.empty()) return;
    if (includeGlobal) {
        WritePrivateProfileString(L"Settings", L"Visible", g_bVisible ? L"1" : L"0", path.c_str());
        WritePrivateProfileString(L"Settings", L"CenterDotVisible", g_centerDotVisible ? L"1" : L"0", path.c_str());
        WritePrivateProfileString(L"Settings", L"ColorIndex", std::to_wstring(g_currentColorIndex).c_str(), path.c_str());
        WritePrivateProfileString(L"Settings", L"ColorValue",
            CrosshairPalette::Serialize(g_currentCrosshairColor).c_str(), path.c_str());
        WritePrivateProfileString(L"Settings", L"CurrentIndex", std::to_wstring(g_currentIndex).c_str(), path.c_str());
        WritePrivateProfileString(L"Settings", L"EmbeddedPreviewWidth",
            std::to_wstring(g_embeddedPreviewWidth).c_str(), path.c_str());
        WritePrivateProfileString(L"Settings", L"CloseMainPanelAction",
            g_closeMainPanelExits ? L"1" : L"0", path.c_str());
        WritePrivateProfileString(L"Settings", L"Theme",
            std::to_wstring(static_cast<int>(UI::CurrentTheme())).c_str(), path.c_str());
        WritePrivateProfileString(L"Settings", L"CustomTopColor",
            ThemeColorValue(UI::CustomTopColor()).c_str(), path.c_str());
        WritePrivateProfileString(L"Settings", L"CustomSidebarColor",
            ThemeColorValue(UI::CustomSidebarColor()).c_str(), path.c_str());
        WritePrivateProfileString(L"Settings", L"CustomBodyColor",
            ThemeColorValue(UI::CustomBodyColor()).c_str(), path.c_str());
        WritePrivateProfileString(L"Settings", L"CustomTextColor",
            ThemeColorValue(UI::CustomTextColor()).c_str(), path.c_str());
        WritePrivateProfileString(L"Settings", L"BackgroundImage",
            UI::BackgroundImagePath().c_str(), path.c_str());
        WritePrivateProfileString(L"Settings", L"BackgroundOpacity",
            std::to_wstring(UI::BackgroundOpacity()).c_str(), path.c_str());
        WritePrivateProfileString(L"Settings", L"BackgroundBlur",
            std::to_wstring(UI::BackgroundBlur()).c_str(), path.c_str());
        const wchar_t* modifierKeys[HOTKEY_ACTION_COUNT] = {
            L"HotkeyToggleModifiers", L"HotkeyPreviousModifiers", L"HotkeyNextModifiers"};
        const wchar_t* virtualKeyKeys[HOTKEY_ACTION_COUNT] = {
            L"HotkeyToggleKey", L"HotkeyPreviousKey", L"HotkeyNextKey"};
        for (int index = 0; index < HOTKEY_ACTION_COUNT; ++index) {
            WritePrivateProfileStringW(L"Settings", modifierKeys[index],
                std::to_wstring(g_hotkeys[index].modifiers).c_str(), path.c_str());
            WritePrivateProfileStringW(L"Settings", virtualKeyKeys[index],
                std::to_wstring(g_hotkeys[index].virtualKey).c_str(), path.c_str());
        }
    }
    WritePrivateProfileString(L"Settings", L"BlendMode", std::to_wstring(g_blendMode).c_str(), path.c_str());
    WritePrivateProfileString(L"Settings", L"LayerCount", std::to_wstring(g_layers.size()).c_str(), path.c_str());
    for (int i = 0; i < (int)g_layers.size(); ++i) {
        const CrosshairLayer& L = g_layers[i];
        std::wstring sec = L"Layer" + std::to_wstring(i);
        WritePrivateProfileString(sec.c_str(), L"Path", L.path.c_str(), path.c_str());
        WritePrivateProfileString(sec.c_str(), L"Name", L.name.c_str(), path.c_str());
        wchar_t scale[32];
        swprintf(scale, 32, L"%.1f", L.scale * 100.0f);
        WritePrivateProfileString(sec.c_str(), L"Scale", scale, path.c_str());
        WritePrivateProfileString(sec.c_str(), L"OffsetX", std::to_wstring(L.offsetX).c_str(), path.c_str());
        WritePrivateProfileString(sec.c_str(), L"OffsetY", std::to_wstring(L.offsetY).c_str(), path.c_str());
        wchar_t rotation[32];
        swprintf(rotation, 32, L"%.1f", L.rotation);
        WritePrivateProfileString(sec.c_str(), L"Rotation", rotation, path.c_str());
        wchar_t horizontalCompression[32];
        swprintf(horizontalCompression, 32, L"%.1f", L.horizontalCompression);
        WritePrivateProfileString(sec.c_str(), L"HorizontalCompression", horizontalCompression, path.c_str());
        wchar_t verticalCompression[32];
        swprintf(verticalCompression, 32, L"%.1f", L.verticalCompression);
        WritePrivateProfileString(sec.c_str(), L"VerticalCompression", verticalCompression, path.c_str());
        WritePrivateProfileString(sec.c_str(), L"Opacity", std::to_wstring(L.opacity).c_str(), path.c_str());
        WritePrivateProfileString(sec.c_str(), L"Layer", std::to_wstring(L.layer).c_str(), path.c_str());
        WritePrivateProfileString(sec.c_str(), L"Visible", L.visible ? L"1" : L"0", path.c_str());
        WritePrivateProfileString(sec.c_str(), L"ColorIndex", std::to_wstring(L.colorIndex).c_str(), path.c_str());
        WritePrivateProfileString(sec.c_str(), L"ColorValue",
            CrosshairPalette::Serialize(L.tintColor).c_str(), path.c_str());
        WritePrivateProfileString(sec.c_str(), L"Custom", L.custom ? L"1" : L"0", path.c_str());
        WritePrivateProfileString(sec.c_str(), L"Tintable", L.tintable ? L"1" : L"0", path.c_str());
    }
}

float ReadProfileFloat(const wchar_t* section, const wchar_t* key, float fallback,
    const std::wstring& path) {
    wchar_t fallbackText[32];
    swprintf(fallbackText, 32, L"%.3f", fallback);
    wchar_t value[64] = {};
    GetPrivateProfileString(section, key, fallbackText, value, 64, path.c_str());
    return (float)_wtof(value);
}

static const CrosshairInfo* FindResourceInfo(const std::wstring& path, bool custom) {
    if (path.empty()) return nullptr;
    fs::path requested(path);
    std::wstring filename = requested.filename().wstring();
    for (const auto& item : g_crosshairs) {
        if (_wcsicmp(item.path.c_str(), path.c_str()) == 0) return &item;
    }
    for (const auto& item : g_crosshairs) {
        if (item.custom == custom && _wcsicmp(fs::path(item.path).filename().c_str(), filename.c_str()) == 0)
            return &item;
    }
    return nullptr;
}

static std::wstring ResolveLayerResourcePath(const std::wstring& path, bool custom) {
    if (!path.empty() && fs::exists(path)) return path;
    const CrosshairInfo* info = FindResourceInfo(path, custom);
    return info ? info->path : path;
}

// 从指定 INI 文件读取图层（applyGlobal=同时恢复可见/颜色/当前索引）
// 返回是否成功读取到至少一个图层
bool ReadLayersFromFile(const std::wstring& path, bool applyGlobal) {
    if (path.empty()) return false;
    if (applyGlobal) {
        int visible = GetPrivateProfileInt(L"Settings", L"Visible", 1, path.c_str());
        g_bVisible = (visible != 0);
        g_centerDotVisible = GetPrivateProfileInt(
            L"Settings", L"CenterDotVisible", 0, path.c_str()) != 0;
        int colorIndex = GetPrivateProfileInt(L"Settings", L"ColorIndex", 0, path.c_str());
        g_currentColorIndex = CrosshairPalette::IsPresetIndex(colorIndex) ? colorIndex : -1;
        Color fallback = CrosshairPalette::ColorForIndex(colorIndex, g_currentCrosshairColor);
        g_currentCrosshairColor = ReadProfileColor(L"Settings", L"ColorValue", fallback, path);
        if (CrosshairPalette::FindPreset(g_currentCrosshairColor) != g_currentColorIndex)
            g_currentColorIndex = CrosshairPalette::FindPreset(g_currentCrosshairColor);
        g_currentIndex = GetPrivateProfileInt(L"Settings", L"CurrentIndex", 0, path.c_str());
    }
    g_blendMode = GetPrivateProfileInt(L"Settings", L"BlendMode", BLEND_NATURAL, path.c_str());

    int count = GetPrivateProfileInt(L"Settings", L"LayerCount", 0, path.c_str());
    // 释放旧图层图片
    for (auto& L : g_layers) if (L.img) { delete L.img; L.img = nullptr; }
    g_layers.clear();
    wchar_t buf[1024];
    for (int i = 0; i < count; ++i) {
        std::wstring sec = L"Layer" + std::to_wstring(i);
        CrosshairLayer L;
        GetPrivateProfileString(sec.c_str(), L"Path", L"", buf, 1024, path.c_str());
        L.path = buf;
        GetPrivateProfileString(sec.c_str(), L"Name", L"", buf, 1024, path.c_str());
        L.name = buf;
        L.scale = ReadProfileFloat(sec.c_str(), L"Scale", 100.0f, path) / 100.0f;
        L.offsetX = GetPrivateProfileInt(sec.c_str(), L"OffsetX", 0, path.c_str());
        L.offsetY = GetPrivateProfileInt(sec.c_str(), L"OffsetY", 0, path.c_str());
        L.rotation = ReadProfileFloat(sec.c_str(), L"Rotation", 0.0f, path);
        L.horizontalCompression = std::max(COMPRESSION_MIN, std::min(COMPRESSION_MAX,
            ReadProfileFloat(sec.c_str(), L"HorizontalCompression", 0.0f, path)));
        L.verticalCompression = std::max(COMPRESSION_MIN, std::min(COMPRESSION_MAX,
            ReadProfileFloat(sec.c_str(), L"VerticalCompression", 0.0f, path)));
        L.opacity = GetPrivateProfileInt(sec.c_str(), L"Opacity", 100, path.c_str());
        L.layer = GetPrivateProfileInt(sec.c_str(), L"Layer", i + 1, path.c_str());
        L.visible = GetPrivateProfileInt(sec.c_str(), L"Visible", 1, path.c_str()) != 0;
        L.colorIndex = GetPrivateProfileInt(sec.c_str(), L"ColorIndex", 0, path.c_str());
        L.colorIndex = CrosshairPalette::IsPresetIndex(L.colorIndex) ? L.colorIndex : -1;
        L.tintColor = ReadProfileColor(sec.c_str(), L"ColorValue",
            CrosshairPalette::ColorForIndex(L.colorIndex, g_currentCrosshairColor), path);
        if (CrosshairPalette::FindPreset(L.tintColor) != L.colorIndex)
            L.colorIndex = CrosshairPalette::FindPreset(L.tintColor);
        L.custom = GetPrivateProfileInt(sec.c_str(), L"Custom", 0, path.c_str()) != 0;
        L.path = ResolveLayerResourcePath(L.path, L.custom);
        const CrosshairInfo* resourceInfo = FindResourceInfo(L.path, L.custom);
        if (resourceInfo) {
            L.custom = resourceInfo->custom;
            L.tintable = resourceInfo->tintable;
            L.group = resourceInfo->group;
        } else {
            L.tintable = GetPrivateProfileInt(sec.c_str(), L"Tintable", L.custom ? 0 : 1,
                path.c_str()) != 0;
        }
        L.img = Image::FromFile(L.path.c_str());
        if (!L.img || L.img->GetLastStatus() != Ok) { if (L.img) delete L.img; L.img = nullptr; }
        else {
            if (!resourceInfo && L.custom) L.tintable = ImageAnalysis::IsTintable(L.img);
            PrimeImageRenderCaches(L.path, L.img);
        }
        g_layers.push_back(L);
    }
    if (g_selectedLayer >= (int)g_layers.size()) g_selectedLayer = (int)g_layers.size() - 1;
    if (g_selectedLayer < 0) g_selectedLayer = 0;
    SyncGlobalsFromSelectedLayer();
    return count > 0;
}

void SaveConfig() {
    WriteLayersToFile(g_configPath, true);
}

// 从INI文件加载配置
void LoadConfig() {
    if (g_configPath.empty()) return;

    // 先读全局字段（可见/颜色/当前索引）
    int visible = GetPrivateProfileInt(L"Settings", L"Visible", 1, g_configPath.c_str());
    g_bVisible = (visible != 0);
    g_embeddedPreviewWidth = std::max(260, std::min(2000, (int)
        GetPrivateProfileInt(L"Settings", L"EmbeddedPreviewWidth", 320, g_configPath.c_str())));
    g_closeMainPanelExits = GetPrivateProfileInt(
        L"Settings", L"CloseMainPanelAction", 0, g_configPath.c_str()) != 0;
    g_centerDotVisible = GetPrivateProfileInt(
        L"Settings", L"CenterDotVisible", 0, g_configPath.c_str()) != 0;
    const wchar_t* modifierKeys[HOTKEY_ACTION_COUNT] = {
        L"HotkeyToggleModifiers", L"HotkeyPreviousModifiers", L"HotkeyNextModifiers"};
    const wchar_t* virtualKeyKeys[HOTKEY_ACTION_COUNT] = {
        L"HotkeyToggleKey", L"HotkeyPreviousKey", L"HotkeyNextKey"};
    for (int index = 0; index < HOTKEY_ACTION_COUNT; ++index) {
        int modifiers = GetPrivateProfileIntW(L"Settings", modifierKeys[index],
            (int)g_hotkeys[index].modifiers, g_configPath.c_str());
        int virtualKey = GetPrivateProfileIntW(L"Settings", virtualKeyKeys[index],
            (int)g_hotkeys[index].virtualKey, g_configPath.c_str());
        modifiers &= MOD_ALT | MOD_CONTROL | MOD_SHIFT | MOD_WIN;
        if (modifiers != 0 && virtualKey > 0 && virtualKey < 256) {
            g_hotkeys[index] = {(UINT)modifiers, (UINT)virtualKey};
        }
    }
    Color customTop = ReadThemeColor(L"CustomTopColor", UI::CustomTopColor(), g_configPath);
    Color customSidebar = ReadThemeColor(L"CustomSidebarColor", UI::CustomSidebarColor(), g_configPath);
    Color customBody = ReadThemeColor(L"CustomBodyColor", UI::CustomBodyColor(), g_configPath);
    Color customText = ReadThemeColor(L"CustomTextColor", UI::CustomTextColor(), g_configPath);
    UI::ApplyCustomTheme(customTop, customSidebar, customBody, customText);
    int theme = GetPrivateProfileInt(L"Settings", L"Theme",
        static_cast<int>(UI::ThemeId::Light), g_configPath.c_str());
    UI::ApplyTheme(static_cast<UI::ThemeId>(std::max(0,
        std::min(static_cast<int>(UI::ThemeId::Custom), theme))));
    UI::SetBackgroundOpacity(GetPrivateProfileInt(
        L"Settings", L"BackgroundOpacity", 45, g_configPath.c_str()));
    UI::SetBackgroundBlur(GetPrivateProfileInt(
        L"Settings", L"BackgroundBlur", 8, g_configPath.c_str()));
    wchar_t backgroundPath[32768] = {};
    GetPrivateProfileStringW(L"Settings", L"BackgroundImage", L"", backgroundPath,
        _countof(backgroundPath), g_configPath.c_str());
    UI::ClearBackgroundImage();
    if (backgroundPath[0] && fs::exists(backgroundPath)) UI::LoadBackgroundImage(backgroundPath);
    int colorIndex = GetPrivateProfileInt(L"Settings", L"ColorIndex", 0, g_configPath.c_str());
    g_currentColorIndex = CrosshairPalette::IsPresetIndex(colorIndex) ? colorIndex : -1;
    g_currentCrosshairColor = ReadProfileColor(L"Settings", L"ColorValue",
        CrosshairPalette::ColorForIndex(colorIndex, g_currentCrosshairColor), g_configPath);
    if (CrosshairPalette::FindPreset(g_currentCrosshairColor) != g_currentColorIndex)
        g_currentColorIndex = CrosshairPalette::FindPreset(g_currentCrosshairColor);
    g_currentIndex = GetPrivateProfileInt(L"Settings", L"CurrentIndex", 0, g_configPath.c_str());

    // 读取图层段
    if (!ReadLayersFromFile(g_configPath, false) || g_layers.empty()) {
        // 兼容旧配置：从旧单图字段构建单层
        if (g_currentIndex >= 0 && g_currentIndex < (int)g_crosshairs.size()) {
            CrosshairLayer L;
            L.name = g_crosshairs[g_currentIndex].name;
            L.path = g_crosshairs[g_currentIndex].path;
            L.group = g_crosshairs[g_currentIndex].group;
            L.custom = IsCustomCrosshair(g_currentIndex);
            L.tintable = g_crosshairs[g_currentIndex].tintable;
            L.img = Image::FromFile(L.path.c_str());
            if (!L.img || L.img->GetLastStatus() != Ok) { if (L.img) delete L.img; L.img = nullptr; }
            else PrimeImageRenderCaches(L.path, L.img);
            L.scale = ReadProfileFloat(L"Settings", L"Scale", 100.0f, g_configPath) / 100.0f;
            L.offsetX = GetPrivateProfileInt(L"Settings", L"OffsetX", 0, g_configPath.c_str());
            L.offsetY = GetPrivateProfileInt(L"Settings", L"OffsetY", 0, g_configPath.c_str());
            L.rotation = ReadProfileFloat(L"Settings", L"Rotation", 0.0f, g_configPath);
            L.horizontalCompression = std::max(COMPRESSION_MIN, std::min(COMPRESSION_MAX,
                ReadProfileFloat(L"Settings", L"HorizontalCompression", 0.0f, g_configPath)));
            L.verticalCompression = std::max(COMPRESSION_MIN, std::min(COMPRESSION_MAX,
                ReadProfileFloat(L"Settings", L"VerticalCompression", 0.0f, g_configPath)));
            L.colorIndex = g_currentColorIndex;
            L.tintColor = g_currentCrosshairColor;
            L.layer = 1;
            g_layers.push_back(L);
        }
    }

    if (g_selectedLayer >= (int)g_layers.size()) g_selectedLayer = (int)g_layers.size() - 1;
    if (g_selectedLayer < 0) g_selectedLayer = 0;
    SyncGlobalsFromSelectedLayer();
}

// ===== 预设管理 =====
void SavePreset(const std::wstring& name) {
    if (name.empty() || g_presetsDir.empty()) return;
    CreateDirectory(g_presetsDir.c_str(), nullptr);
    std::wstring path = g_presetsDir + L"\\" + name + L".ini";
    WriteLayersToFile(path, false);
}

bool LoadPreset(const std::wstring& name) {
    if (name.empty() || g_presetsDir.empty()) return false;
    std::wstring path = g_presetsDir + L"\\" + name + L".ini";
    if (GetFileAttributes(path.c_str()) == INVALID_FILE_ATTRIBUTES) return false;
    ReadLayersFromFile(path, false);
    SyncGlobalsFromSelectedLayer();
    RenderCrosshair();
    SaveConfig();
    if (g_hwndPreview && g_bPreviewWindowVisible) InvalidateRect(g_hwndPreview, nullptr, FALSE);
    return true;
}

void DeletePreset(const std::wstring& name) {
    PresetStore::Remove(g_presetsDir, name);
}

void RenamePreset(const std::wstring& oldName, const std::wstring& newName) {
    PresetStore::Rename(g_presetsDir, oldName, newName);
}

std::vector<std::wstring> ListPresets() {
    return PresetStore::List(g_presetsDir);
}

// 显示托盘气泡提示
void NotifyUser(const std::wstring& title, const std::wstring& msg) {
    if (g_nid.hWnd) {
        g_nid.uFlags |= NIF_INFO;
        wcsncpy_s(g_nid.szInfoTitle, title.c_str(), _TRUNCATE);
        wcsncpy_s(g_nid.szInfo, msg.c_str(), _TRUNCATE);
        g_nid.dwInfoFlags = NIIF_INFO;
        Shell_NotifyIcon(NIM_MODIFY, &g_nid);
    }
}

// 读取预设名称输入框文本（去除首尾空白）
std::wstring GetPresetNameFromEdit() {
    std::wstring s;
    if (g_hEditPresetName) {
        int n = GetWindowTextLength(g_hEditPresetName);
        if (n > 0) {
            s.resize(n + 1);
            GetWindowText(g_hEditPresetName, &s[0], n + 1);
            s.resize(n);
        }
    }
    size_t a = s.find_first_not_of(L" \t\r\n");
    size_t b = s.find_last_not_of(L" \t\r\n");
    if (a == std::wstring::npos) return L"";
    return s.substr(a, b - a + 1);
}

// 处理预设工具条按钮（0=保存, 1=加载, 2=重命名, 3=删除）
void HandlePresetButton(int id) {
    std::wstring name = GetPresetNameFromEdit();
    if (id == 0) {  // 保存
        if (name.empty()) { NotifyUser(L"提示", L"请先在上方输入框输入预设名称"); return; }
        SavePreset(name);
        g_currentPresetName = name;
        NotifyUser(L"已保存", L"预设「" + name + L"」已保存");
    } else if (id == 1) {  // 加载
        std::wstring target = name.empty() ? g_currentPresetName : name;
        if (target.empty()) { NotifyUser(L"提示", L"请先输入要加载的预设名称"); return; }
        if (LoadPreset(target)) {
            g_currentPresetName = target;
            UpdateEditControls();
            if (g_hEditPresetName) SetWindowText(g_hEditPresetName, target.c_str());
            NotifyUser(L"已加载", L"预设「" + target + L"」已加载");
        } else {
            NotifyUser(L"未找到", L"预设「" + target + L"」不存在");
        }
    } else if (id == 2) {  // 重命名
        if (g_currentPresetName.empty()) { NotifyUser(L"提示", L"请先加载要重命名的预设"); return; }
        if (name.empty()) { NotifyUser(L"提示", L"请输入新的预设名称"); return; }
        if (name == g_currentPresetName) return;
        RenamePreset(g_currentPresetName, name);
        g_currentPresetName = name;
        if (g_hEditPresetName) SetWindowText(g_hEditPresetName, name.c_str());
        NotifyUser(L"已重命名", L"已重命名为「" + name + L"」");
    } else if (id == 3) {  // 删除
        std::wstring target = name.empty() ? g_currentPresetName : name;
        if (target.empty()) { NotifyUser(L"提示", L"请输入要删除的预设名称"); return; }
        DeletePreset(target);
        if (g_currentPresetName == target) g_currentPresetName = L"";
        NotifyUser(L"已删除", L"预设「" + target + L"」已删除");
    }
}

// ===== 新 UI 绘制 =====
void DrawLivePreview(Graphics& graphics) {
    const int x = LEFT_X;
    const int y = 118;
    const int w = LEFT_W;
    const int h = 218;

    GraphicsPath panel;
    UI::RoundedRect(panel, (float)x, (float)y, (float)w, (float)h, (float)UI::RADIUS);
    SolidBrush panelBrush(UI::SURFACE);
    Pen panelBorder(UI::BORDER, 1.0f);
    graphics.FillPath(&panelBrush, &panel);
    graphics.DrawPath(&panelBorder, &panel);

    Font labelFont(UI::FONT, 9, FontStyleBold);
    SolidBrush labelBrush(UI::TEXT_MUTED);
    graphics.DrawString(L"实时预览", -1, &labelFont, PointF((float)(x + 14), (float)(y + 12)), &labelBrush);

    const int cx = x + w / 2;
    const int cy = y + 119;
    Pen gridPen(Color(255, 39, 44, 47), 1.0f);
    for (int gx = x + 20; gx < x + w - 20; gx += 24)
        graphics.DrawLine(&gridPen, gx, y + 42, gx, y + h - 18);
    for (int gy = y + 47; gy < y + h - 16; gy += 24)
        graphics.DrawLine(&gridPen, x + 16, gy, x + w - 16, gy);
    Pen axisPen(Color(255, 62, 68, 72), 1.0f);
    graphics.DrawLine(&axisPen, cx, y + 42, cx, y + h - 18);
    graphics.DrawLine(&axisPen, x + 16, cy, x + w - 16, cy);
    SolidBrush centerDot(UI::ACCENT);
    graphics.FillEllipse(&centerDot, cx - 2, cy - 2, 4, 4);

    GraphicsState state = graphics.Save();
    graphics.SetClip(Rect(x + 8, y + 38, w - 16, h - 48));
    std::vector<int> order;
    BuildRenderOrder(order);
    for (int index : order) {
        if (index < 0 || index >= (int)g_layers.size()) continue;
        CrosshairLayer& layer = g_layers[index];
        if (!layer.visible || !layer.img) continue;
        int iw = (int)layer.img->GetWidth();
        int ih = (int)layer.img->GetHeight();
        if (iw < 1 || ih < 1) continue;
        float fit = 112.0f / (float)std::max(iw, ih);
        int dw = std::max(1, (int)(iw * fit * layer.scale));
        int dh = std::max(1, (int)(ih * fit * layer.scale));
        int px = cx + (int)(layer.offsetX * 0.08f);
        int py = cy + (int)(layer.offsetY * 0.08f);
        graphics.TranslateTransform((float)px, (float)py);
        if (layer.rotation != 0.0f) graphics.RotateTransform(layer.rotation);
        float opacity = (float)layer.opacity / 100.0f;
        if (!layer.tintable) {
            ColorMatrix matrix = {};
            matrix.m[0][0] = matrix.m[1][1] = matrix.m[2][2] = 1.0f;
            matrix.m[3][3] = opacity;
            matrix.m[4][4] = 1.0f;
            ImageAttributes attributes;
            attributes.SetColorMatrix(&matrix);
            RectF destination(-(REAL)dw / 2, -(REAL)dh / 2, (REAL)dw, (REAL)dh);
            RectF source(0, 0, (REAL)iw, (REAL)ih);
            graphics.DrawImage(layer.img, destination, source, UnitPixel, &attributes);
        } else {
            DrawColoredImage(graphics, layer.img, -dw / 2, -dh / 2, dw, dh,
                layer.tintColor, opacity);
        }
        graphics.ResetTransform();
    }
    graphics.Restore(state);
}

void DrawBlendButtons(Graphics& graphics) {
    UI::SectionLabel(graphics, L"叠加方式", L"控制多图层的合成顺序", MARGIN, BLEND_BTN_Y - 24);
    Font f(L"Microsoft YaHei UI", 10, FontStyleBold);
    for (int id = 0; id < 2; ++id) {
        int x = (id == 0) ? BLEND_BTN_X0 : BLEND_BTN_X1;
        bool active = (g_blendMode == id);
        bool hover = (g_hoverBlend == id);
        bool press = (g_pressBlend == id);
        Color bg = active ? UI::ACCENT
                  : (press ? UI::SURFACE_ALT
                  : (hover ? Color(255, 38, 43, 46) : UI::SURFACE));
        SolidBrush b(bg);
        GraphicsPath p; int r = UI::RADIUS;
        p.AddArc(x, BLEND_BTN_Y, r, r, 180, 90);
        p.AddArc(x + BLEND_BTN_W - r, BLEND_BTN_Y, r, r, 270, 90);
        p.AddArc(x + BLEND_BTN_W - r, BLEND_BTN_Y + BLEND_BTN_H - r, r, r, 0, 90);
        p.AddArc(x, BLEND_BTN_Y + BLEND_BTN_H - r, r, r, 90, 90);
        p.CloseFigure();
        graphics.FillPath(&b, &p);
        Pen border(active ? UI::ACCENT : UI::BORDER, 1.0f);
        graphics.DrawPath(&border, &p);
        const wchar_t* label = (id == 0) ? L"自然融合" : L"层级覆盖";
        SolidBrush txt(active ? Color(255, 8, 32, 24) : UI::TEXT);
        RectF rf((float)x, (float)BLEND_BTN_Y, (float)BLEND_BTN_W, (float)BLEND_BTN_H);
        StringFormat sf; sf.SetAlignment(StringAlignmentCenter); sf.SetLineAlignment(StringAlignmentCenter);
        graphics.DrawString(label, -1, &f, rf, &sf, &txt);
    }
}

void DrawLayerBar(Graphics& graphics) {
    UI::SectionLabel(graphics, L"图层", L"选择、显隐、删除或继续添加", MARGIN, LAYER_BAR_Y - 25);

    for (int i = 0; i < (int)g_layers.size(); ++i) {
        RECT rc; GetLayerCardRect(i, &rc);
        bool selected = (i == g_selectedLayer);
        bool hover = (g_hoverLayer == i);
        SolidBrush bg(selected ? UI::SURFACE_ALT : (hover ? Color(255, 34, 38, 41) : UI::SURFACE));
        GraphicsPath p; int r = UI::RADIUS;
        p.AddArc(rc.left, rc.top, r, r, 180, 90);
        p.AddArc(rc.right - r, rc.top, r, r, 270, 90);
        p.AddArc(rc.right - r, rc.bottom - r, r, r, 0, 90);
        p.AddArc(rc.left, rc.bottom - r, r, r, 90, 90);
        p.CloseFigure();
        graphics.FillPath(&bg, &p);
        Pen border(selected ? UI::ACCENT : UI::BORDER, selected ? 1.5f : 1.0f);
        graphics.DrawPath(&border, &p);

        CrosshairLayer& L = g_layers[i];
        if (L.img && L.img->GetLastStatus() == Ok) {
            int iw = L.img->GetWidth(), ih = L.img->GetHeight();
            int maxw = LAYER_CARD_W - 16, maxh = LAYER_CARD_H - 34;
            float s = std::min((float)maxw / iw, (float)maxh / ih);
            int dw = (int)(iw * s), dh = (int)(ih * s);
            int dx = rc.left + (LAYER_CARD_W - dw) / 2;
            int dy = rc.top + 8 + (maxh - dh) / 2;
            if (!L.tintable) graphics.DrawImage(L.img, dx, dy, dw, dh);
            else DrawColoredImage(graphics, L.img, dx, dy, dw, dh, L.tintColor);
        }

        Font nameF(L"Microsoft YaHei UI", 8, FontStyleBold);
        SolidBrush nameB(Color(255, 210, 210, 210));
        std::wstring nm = L.name;
        if (nm.length() > 6) { nm.resize(5); nm += L".."; }
        RectF rf((float)rc.left, (float)(rc.bottom - 20), (float)LAYER_CARD_W, 16);
        StringFormat sf; sf.SetAlignment(StringAlignmentCenter);
        graphics.DrawString(nm.c_str(), -1, &nameF, rf, &sf, &nameB);

        // 可见状态放在卡片顶部，避免与底部的图层名称叠在一起。
        Font eyeF(L"Microsoft YaHei UI", 8, FontStyleBold);
        SolidBrush eyeB(L.visible ? UI::ACCENT : UI::TEXT_MUTED);
        graphics.DrawString(L.visible ? L"ON" : L"OFF", -1, &eyeF,
            PointF((float)(rc.left + 5), (float)(rc.top + 4)), &eyeB);

        RECT deleteRect = {rc.right - 28, rc.top, rc.right, rc.top + 28};
        UI::DrawIcon(graphics, UI::IconId::Delete, deleteRect,
            g_pressLayerDelete == i ? UI::DANGER : UI::TEXT_MUTED, 1.7f);
    }

    // 添加按钮
    RECT ar; GetLayerAddRect(&ar);
    SolidBrush ab(g_pressAddLayer >= 0 ? UI::ACCENT_SOFT
                  : (g_hoverAddLayer ? UI::SURFACE_ALT : UI::SURFACE));
    GraphicsPath ap; int ar2 = UI::RADIUS;
    ap.AddArc(ar.left, ar.top, ar2, ar2, 180, 90);
    ap.AddArc(ar.right - ar2, ar.top, ar2, ar2, 270, 90);
    ap.AddArc(ar.right - ar2, ar.bottom - ar2, ar2, ar2, 0, 90);
    ap.AddArc(ar.left, ar.bottom - ar2, ar2, ar2, 90, 90);
    ap.CloseFigure();
    graphics.FillPath(&ab, &ap);
    Pen aborder(g_hoverAddLayer ? UI::ACCENT : UI::BORDER, 1.0f);
    graphics.DrawPath(&aborder, &ap);
    Pen plus(g_hoverAddLayer ? UI::ACCENT : UI::TEXT, 2.0f);
    int cx = (ar.left + ar.right) / 2, cy = (ar.top + ar.bottom) / 2;
    graphics.DrawLine(&plus, cx - 8, cy, cx + 8, cy);
    graphics.DrawLine(&plus, cx, cy - 8, cx, cy + 8);
}

void DrawPresetBar(Graphics& graphics) {
    UI::SectionLabel(graphics, L"预设", L"保存和复用整套图层配置", MARGIN, PRESET_BAR_Y - 25);

    const wchar_t* labels[4] = { L"保存", L"加载", L"重命名", L"删除" };
    for (int id = 0; id < 4; ++id) {
        RECT rc; GetPresetBtnRect(id, &rc);
        bool hover = (g_hoverPresetBtn == id);
        bool press = (g_pressPresetBtn == id);
        Color bg = press ? UI::ACCENT_SOFT : (hover ? UI::SURFACE_ALT : UI::SURFACE);
        SolidBrush b(bg);
        GraphicsPath p; int r = UI::RADIUS;
        p.AddArc(rc.left, rc.top, r, r, 180, 90);
        p.AddArc(rc.right - r, rc.top, r, r, 270, 90);
        p.AddArc(rc.right - r, rc.bottom - r, r, r, 0, 90);
        p.AddArc(rc.left, rc.bottom - r, r, r, 90, 90);
        p.CloseFigure();
        graphics.FillPath(&b, &p);
        Pen border(hover ? UI::ACCENT : UI::BORDER, 1.0f);
        graphics.DrawPath(&border, &p);
        SolidBrush txt(UI::TEXT);
        RectF rf((float)rc.left, (float)rc.top, (float)(rc.right - rc.left), (float)(rc.bottom - rc.top));
        StringFormat sf; sf.SetAlignment(StringAlignmentCenter); sf.SetLineAlignment(StringAlignmentCenter);
        Font f(L"Microsoft YaHei UI", 10, FontStyleBold);
        graphics.DrawString(labels[id], -1, &f, rf, &sf, &txt);
    }
}

// 判断是否是自定义准心。目录归属在扫描资源时确定，避免依赖文件名猜测。
bool IsCustomCrosshair(int index) {
    return index >= 0 && index < (int)g_crosshairs.size() && g_crosshairs[index].custom;
}

// 删除自定义准心
void DeleteCustomCrosshair(int index) {
    if (index < 0 || index >= g_crosshairs.size()) return;
    
    // 检查是否是自定义准心
    if (!IsCustomCrosshair(index)) {
        MessageBox(g_hwndPreview,
            L"无法删除内置准心！\n\n只能删除自定义准心。",
            L"无法删除",
            MB_OK | MB_ICONWARNING);
        return;
    }
    
    // 确认删除
    int result = MessageBox(g_hwndPreview,
        (L"确定要删除准心 \"" + g_crosshairs[index].name + L"\" 吗？\n\n此操作无法撤销。").c_str(),
        L"确认删除",
        MB_YESNO | MB_ICONQUESTION);
    
    if (result != IDYES) {
        return;
    }
    
    // 获取文件路径
    std::wstring filePath = g_crosshairs[index].path;
    
    // 如果当前正在使用这个准心，先切换到其他准心
    if (g_currentIndex == index) {
        // 切换到第一个准心（如果存在）
        if (g_crosshairs.size() > 1) {
            int newIndex = (index == 0) ? 1 : 0;
            SetCrosshair(newIndex);
        } else {
            // 如果只有一个准心，隐藏它
            g_bVisible = false;
            ShowWindow(g_hwndCrosshair, SW_HIDE);
        }
    } else if (g_currentIndex > index) {
        // 如果删除的准心在当前准心之前，需要调整索引
        g_currentIndex--;
    }
    
    // 释放缩略图缓存，避免 GDI+ 持有文件句柄导致删除失败。
    ReleasePreviewImage(filePath);
    ReleaseLibraryImage(filePath);

    // 删除文件
    try {
        if (fs::exists(filePath)) {
            fs::remove(filePath);
        }
    } catch (const std::exception& e) {
        MessageBox(g_hwndPreview,
            L"删除文件失败！\n\n请检查文件是否被其他程序占用，或是否有删除权限。",
            L"错误",
            MB_OK | MB_ICONERROR);
        return;
    }
    
    // 重新加载准心列表
    g_crosshairs.clear();
    LoadCrosshairImages();
    
    // 确保索引有效
    if (g_currentIndex >= g_crosshairs.size()) {
        g_currentIndex = 0;
    }
    
    // 如果还有准心，设置当前准心
    if (!g_crosshairs.empty()) {
        SetCrosshair(g_currentIndex);
    }
    
    // 刷新预览窗口
    if (g_hwndPreview && g_bPreviewWindowVisible) {
        InvalidateRect(g_hwndPreview, nullptr, TRUE);
        UpdateWindow(g_hwndPreview);
    }
    
    // 显示系统托盘通知
    if (g_nid.hWnd) {
        g_nid.uFlags |= NIF_INFO;
        wcscpy_s(g_nid.szInfoTitle, L"删除成功");
        wcscpy_s(g_nid.szInfo, L"准心已删除");
        g_nid.dwInfoFlags = NIIF_INFO;
        Shell_NotifyIcon(NIM_MODIFY, &g_nid);
    }
}

// 显示删除菜单（使用Windows标准弹出菜单）
void ShowDeleteMenu(HWND hwnd, int x, int y) {
    POINT pt = {x, y};
    
    // 创建弹出菜单
    HMENU hMenu = CreatePopupMenu();
    
    // 添加删除选项
    AppendMenu(hMenu, MF_STRING, IDM_DELETE_CROSSHAIR, L"删除准心");
    
    // 显示菜单
    SetForegroundWindow(hwnd);
    TrackPopupMenu(hMenu, TPM_RIGHTBUTTON | TPM_LEFTALIGN, pt.x, pt.y, 0, hwnd, nullptr);
    PostMessage(hwnd, WM_NULL, 0, 0);
    
    // 清理
    DestroyMenu(hMenu);
}

// 菜单窗口过程（虽然注册了但实际使用标准弹出菜单，保留以防将来需要）
LRESULT CALLBACK MenuWndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    // 目前未使用，保留空实现
    return DefWindowProc(hwnd, msg, wParam, lParam);
}
