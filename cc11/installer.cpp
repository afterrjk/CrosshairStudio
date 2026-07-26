#define NOMINMAX

#include <windows.h>
#include <windowsx.h>
#include <shellapi.h>
#include <shlobj.h>
#include <shobjidl.h>
#include <gdiplus.h>
#include <dwmapi.h>
#include <filesystem>
#include <string>
#include <vector>
#include <algorithm>
#include <cwctype>

#pragma comment(lib, "gdiplus.lib")

using namespace Gdiplus;
namespace fs = std::filesystem;

constexpr wchar_t CLASS_NAME[] = L"CrosshairStudioInstallerClass";
constexpr int ID_PATH = 1001;
constexpr UINT WM_INSTALL_PROGRESS = WM_APP + 1;
constexpr UINT WM_INSTALL_FINISHED = WM_APP + 2;

struct Payload {
    int id;
    const wchar_t* relativePath;
};

static const Payload PAYLOADS[] = {
    {101, L"crosshair.exe"},
    {102, L"logo.png"},
    {103, L"README.md"},
    {104, L"使用说明.md"},
    {105, L"LICENSE"},
    {106, L"uninstall.exe"},
    {107, L"images\\modern-main.png"},
    {108, L"images\\modern-library.png"},
    {109, L"images\\modern-presets.png"},
    {110, L"images\\compression-original.png"},
    {111, L"images\\compression-line.png"},
    {112, L"images\\compression-mirror.png"},
    {113, L"CHANGELOG.md"},
    {202, L"resource\\默认\\丁字 (1).png"},
    {203, L"resource\\默认\\丁字 (2).png"},
    {204, L"resource\\默认\\丁字 (3).png"},
    {205, L"resource\\默认\\丁字 (4).png"},
    {206, L"resource\\默认\\丁字 (5).png"},
    {207, L"resource\\默认\\丁字 (6).png"},
    {208, L"resource\\自定义\\佳音指哪打哪.png"},
    {209, L"resource\\自定义\\佳音指哪打哪-战地一.png"},
    {210, L"resource\\默认\\十字 (1).png"},
    {211, L"resource\\默认\\十字 (2).png"},
    {212, L"resource\\默认\\十字 (3).png"},
    {213, L"resource\\默认\\十字 (4).png"},
    {214, L"resource\\默认\\十字 (5).png"},
    {215, L"resource\\默认\\十字 (6).png"},
    {216, L"resource\\默认\\十字 (7).png"},
    {217, L"resource\\默认\\十字 (8).png"},
    {218, L"resource\\默认\\圆点 (1).png"},
    {219, L"resource\\默认\\圆点 (2).png"},
    {220, L"resource\\默认\\圆点 (3).png"},
    {221, L"resource\\默认\\圆点 (4).png"},
    {222, L"resource\\默认\\圆点 (5).png"},
    {223, L"resource\\默认\\战术小队M145.png"},
    {224, L"resource\\默认\\指示圈 (1).png"},
    {225, L"resource\\默认\\指示圈 (2).png"},
    {226, L"resource\\默认\\指示圈 (3).png"},
    {227, L"resource\\默认\\指示圈 (4).png"},
    {228, L"resource\\默认\\指示圈 (5).png"},
    {229, L"resource\\默认\\指示圈 (6).png"},
    {230, L"resource\\默认\\指示圈.png"},
};

HINSTANCE g_instance = nullptr;
HWND g_window = nullptr;
HWND g_pathEdit = nullptr;
HFONT g_font = nullptr;
ULONG_PTR g_gdiplusToken = 0;
CRITICAL_SECTION g_statusLock;
std::wstring g_status = L"准备安装";
std::wstring g_installPath;
bool g_desktopShortcut = true;
bool g_startMenuShortcut = true;
bool g_launchAfterInstall = true;
bool g_registerUninstaller = true;
bool g_installing = false;
bool g_finished = false;
bool g_success = false;
int g_progress = 0;

const Color BG(255, 15, 17, 19);
const Color SURFACE(255, 25, 28, 31);
const Color SURFACE_ALT(255, 31, 35, 38);
const Color BORDER(255, 53, 59, 63);
const Color UI_TEXT(255, 240, 243, 245);
const Color MUTED(255, 150, 159, 166);
const Color ACCENT(255, 55, 201, 145);

static RECT BrowseRect() { return {548, 153, 616, 185}; }
static RECT DesktopRect() { return {36, 216, 310, 240}; }
static RECT StartMenuRect() { return {36, 248, 330, 272}; }
static RECT LaunchRect() { return {36, 280, 330, 304}; }
static RECT InstallRect() { return {470, 358, 616, 400}; }

static bool PointIn(const RECT& rect, int x, int y) {
    return x >= rect.left && x < rect.right && y >= rect.top && y < rect.bottom;
}

static void RoundedPath(GraphicsPath& path, const RECT& rect, float radius) {
    float x = (float)rect.left, y = (float)rect.top;
    float w = (float)(rect.right - rect.left), h = (float)(rect.bottom - rect.top);
    float d = radius * 2.0f;
    path.AddArc(x, y, d, d, 180, 90);
    path.AddArc(x + w - d, y, d, d, 270, 90);
    path.AddArc(x + w - d, y + h - d, d, d, 0, 90);
    path.AddArc(x, y + h - d, d, d, 90, 90);
    path.CloseFigure();
}

static void DrawButton(Graphics& graphics, const RECT& rect, const wchar_t* label, bool primary, bool enabled = true) {
    GraphicsPath path;
    RoundedPath(path, rect, 6.0f);
    SolidBrush fill(!enabled ? Color(255, 35, 39, 42) : primary ? ACCENT : SURFACE_ALT);
    Pen border(primary && enabled ? ACCENT : BORDER, 1.0f);
    graphics.FillPath(&fill, &path);
    graphics.DrawPath(&border, &path);
    Font font(L"Microsoft YaHei UI", 10, FontStyleBold);
    SolidBrush text(!enabled ? MUTED : primary ? Color(255, 8, 32, 24) : UI_TEXT);
    StringFormat format;
    format.SetAlignment(StringAlignmentCenter);
    format.SetLineAlignment(StringAlignmentCenter);
    RectF bounds((REAL)rect.left, (REAL)rect.top, (REAL)(rect.right - rect.left), (REAL)(rect.bottom - rect.top));
    graphics.DrawString(label, -1, &font, bounds, &format, &text);
}

static void DrawCheckbox(Graphics& graphics, const RECT& rect, const wchar_t* label, bool checked) {
    RECT box = {rect.left, rect.top + 2, rect.left + 18, rect.top + 20};
    GraphicsPath path;
    RoundedPath(path, box, 3.0f);
    SolidBrush fill(checked ? ACCENT : SURFACE_ALT);
    Pen border(checked ? ACCENT : BORDER, 1.0f);
    graphics.FillPath(&fill, &path);
    graphics.DrawPath(&border, &path);
    if (checked) {
        Pen check(Color(255, 8, 32, 24), 2.0f);
        check.SetStartCap(LineCapRound);
        check.SetEndCap(LineCapRound);
        graphics.DrawLine(&check, (INT)box.left + 4, (INT)box.top + 9, (INT)box.left + 8, (INT)box.top + 13);
        graphics.DrawLine(&check, (INT)box.left + 8, (INT)box.top + 13, (INT)box.left + 15, (INT)box.top + 5);
    }
    Font font(L"Microsoft YaHei UI", 9, FontStyleRegular);
    SolidBrush text(UI_TEXT);
    graphics.DrawString(label, -1, &font, PointF((REAL)(rect.left + 28), (REAL)rect.top), &text);
}

static std::wstring CurrentStatus() {
    EnterCriticalSection(&g_statusLock);
    std::wstring value = g_status;
    LeaveCriticalSection(&g_statusLock);
    return value;
}

static void SetStatus(const std::wstring& status, int progress) {
    EnterCriticalSection(&g_statusLock);
    g_status = status;
    LeaveCriticalSection(&g_statusLock);
    PostMessageW(g_window, WM_INSTALL_PROGRESS, progress, 0);
}

static void PaintInstaller(HWND hwnd, HDC dc) {
    RECT client;
    GetClientRect(hwnd, &client);
    Graphics graphics(dc);
    graphics.SetSmoothingMode(SmoothingModeHighQuality);
    graphics.SetTextRenderingHint(TextRenderingHintClearTypeGridFit);
    SolidBrush background(BG);
    graphics.FillRectangle(&background, 0, 0, client.right, client.bottom);

    SolidBrush header(SURFACE);
    graphics.FillRectangle(&header, 0, 0, client.right, 112);
    HICON icon = (HICON)LoadImageW(g_instance, MAKEINTRESOURCEW(1), IMAGE_ICON, 44, 44, LR_DEFAULTCOLOR);
    if (icon) DrawIconEx(dc, 36, 30, icon, 44, 44, 0, nullptr, DI_NORMAL);
    Font title(L"Microsoft YaHei UI", 19, FontStyleBold);
    SolidBrush text(UI_TEXT);
    graphics.DrawString(L"安装 Crosshair Studio", -1, &title, PointF(96, 27), &text);
    Font subtitle(L"Microsoft YaHei UI", 9, FontStyleRegular);
    SolidBrush muted(MUTED);
    graphics.DrawString(L"原生 Windows 屏幕准心工具", -1, &subtitle, PointF(98, 64), &muted);

    Font section(L"Microsoft YaHei UI", 9, FontStyleBold);
    graphics.DrawString(L"安装位置", -1, &section, PointF(36, 126), &text);
    DrawButton(graphics, BrowseRect(), L"浏览", false, !g_installing);
    DrawCheckbox(graphics, DesktopRect(), L"创建桌面快捷方式", g_desktopShortcut);
    DrawCheckbox(graphics, StartMenuRect(), L"创建开始菜单快捷方式", g_startMenuShortcut);
    DrawCheckbox(graphics, LaunchRect(), L"安装完成后启动程序", g_launchAfterInstall);

    std::wstring status = CurrentStatus();
    graphics.DrawString(status.c_str(), -1, &subtitle, PointF(36, 326), &muted);
    RECT track = {36, 349, 440, 355};
    SolidBrush trackBrush(SURFACE_ALT);
    graphics.FillRectangle(&trackBrush, (INT)track.left, (INT)track.top, (INT)(track.right - track.left), (INT)(track.bottom - track.top));
    int fillWidth = (track.right - track.left) * std::max(0, std::min(100, g_progress)) / 100;
    SolidBrush progressBrush(g_success ? ACCENT : Color(255, 69, 150, 235));
    if (fillWidth > 0) graphics.FillRectangle(&progressBrush, (INT)track.left, (INT)track.top, fillWidth, (INT)(track.bottom - track.top));

    const wchar_t* action = g_finished ? L"完成" : g_installing ? L"安装中" : L"安装";
    DrawButton(graphics, InstallRect(), action, true, !g_installing);

    graphics.DrawString(L"安装不会覆盖已有的配置和预设", -1, &subtitle, PointF(36, 382), &muted);
}

static std::wstring KnownFolder(int csidl) {
    wchar_t path[MAX_PATH] = {};
    return SUCCEEDED(SHGetFolderPathW(nullptr, csidl, nullptr, SHGFP_TYPE_CURRENT, path)) ? path : L"";
}

static bool ChooseFolder(HWND owner, std::wstring& path) {
    IFileOpenDialog* dialog = nullptr;
    if (FAILED(CoCreateInstance(CLSID_FileOpenDialog, nullptr, CLSCTX_INPROC_SERVER,
        IID_PPV_ARGS(&dialog)))) return false;
    DWORD options = 0;
    dialog->GetOptions(&options);
    dialog->SetOptions(options | FOS_PICKFOLDERS | FOS_FORCEFILESYSTEM | FOS_PATHMUSTEXIST);
    dialog->SetTitle(L"选择 Crosshair Studio 安装目录");
    bool selected = false;
    if (SUCCEEDED(dialog->Show(owner))) {
        IShellItem* item = nullptr;
        if (SUCCEEDED(dialog->GetResult(&item))) {
            PWSTR value = nullptr;
            if (SUCCEEDED(item->GetDisplayName(SIGDN_FILESYSPATH, &value))) {
                path = value;
                CoTaskMemFree(value);
                selected = true;
            }
            item->Release();
        }
    }
    dialog->Release();
    return selected;
}

static bool ExtractPayload(const Payload& payload, const fs::path& root) {
    HRSRC resource = FindResourceW(g_instance, MAKEINTRESOURCEW(payload.id), RT_RCDATA);
    if (!resource) return false;
    HGLOBAL loaded = LoadResource(g_instance, resource);
    const void* data = loaded ? LockResource(loaded) : nullptr;
    DWORD size = SizeofResource(g_instance, resource);
    if (!data || size == 0) return false;

    fs::path destination = root / payload.relativePath;
    std::error_code error;
    fs::create_directories(destination.parent_path(), error);
    HANDLE file = CreateFileW(destination.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS,
        FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file == INVALID_HANDLE_VALUE) return false;
    DWORD written = 0;
    bool success = WriteFile(file, data, size, &written, nullptr) && written == size;
    CloseHandle(file);
    return success;
}

static bool CreateShortcut(const fs::path& shortcut, const fs::path& target, const fs::path& workingDirectory) {
    IShellLinkW* link = nullptr;
    if (FAILED(CoCreateInstance(CLSID_ShellLink, nullptr, CLSCTX_INPROC_SERVER,
        IID_PPV_ARGS(&link)))) return false;
    link->SetPath(target.c_str());
    link->SetWorkingDirectory(workingDirectory.c_str());
    link->SetIconLocation(target.c_str(), 0);
    link->SetDescription(L"Crosshair Studio 屏幕准心工具");
    IPersistFile* persist = nullptr;
    bool success = false;
    if (SUCCEEDED(link->QueryInterface(IID_PPV_ARGS(&persist)))) {
        std::error_code error;
        fs::create_directories(shortcut.parent_path(), error);
        success = SUCCEEDED(persist->Save(shortcut.c_str(), TRUE));
        persist->Release();
    }
    link->Release();
    return success;
}

static void WriteStringValue(HKEY key, const wchar_t* name, const std::wstring& value) {
    RegSetValueExW(key, name, 0, REG_SZ, reinterpret_cast<const BYTE*>(value.c_str()),
        (DWORD)((value.size() + 1) * sizeof(wchar_t)));
}

static void RegisterUninstaller(const fs::path& root) {
    HKEY key = nullptr;
    if (RegCreateKeyExW(HKEY_CURRENT_USER,
        L"Software\\Microsoft\\Windows\\CurrentVersion\\Uninstall\\CrosshairStudio",
        0, nullptr, 0, KEY_WRITE, nullptr, &key, nullptr) != ERROR_SUCCESS) return;
    std::wstring uninstall = L"\"" + (root / L"uninstall.exe").wstring() + L"\"";
    WriteStringValue(key, L"DisplayName", L"Crosshair Studio");
    WriteStringValue(key, L"DisplayVersion", L"2.0.0");
    WriteStringValue(key, L"Publisher", L"Crosshair Studio");
    WriteStringValue(key, L"InstallLocation", root.wstring());
    WriteStringValue(key, L"DisplayIcon", (root / L"crosshair.exe").wstring());
    WriteStringValue(key, L"UninstallString", uninstall);
    DWORD one = 1;
    RegSetValueExW(key, L"NoModify", 0, REG_DWORD, (BYTE*)&one, sizeof(one));
    RegSetValueExW(key, L"NoRepair", 0, REG_DWORD, (BYTE*)&one, sizeof(one));
    RegCloseKey(key);
}

static void StopRunningApplication() {
    HWND window = FindWindowW(L"CrosshairWindowClass", nullptr);
    if (!window) return;
    PostMessageW(window, WM_COMMAND, 1002, 0);
    for (int i = 0; i < 30 && IsWindow(window); ++i) Sleep(100);
}

static DWORD WINAPI InstallWorker(void*) {
    CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    fs::path root = g_installPath;
    std::error_code error;
    fs::create_directories(root, error);
    fs::create_directories(root / L"resource", error);
    fs::create_directories(root / L"presets", error);
    if (error) {
        SetStatus(L"无法创建安装目录", 0);
        PostMessageW(g_window, WM_INSTALL_FINISHED, FALSE, 0);
        CoUninitialize();
        return 1;
    }

    StopRunningApplication();
    int total = (int)(sizeof(PAYLOADS) / sizeof(PAYLOADS[0]));
    for (int i = 0; i < total; ++i) {
        std::wstring status = L"正在安装 ";
        status += PAYLOADS[i].relativePath;
        SetStatus(status, 5 + i * 75 / total);
        if (!ExtractPayload(PAYLOADS[i], root)) {
            SetStatus(L"写入文件失败，请检查目录权限", g_progress);
            PostMessageW(g_window, WM_INSTALL_FINISHED, FALSE, 0);
            CoUninitialize();
            return 1;
        }
    }

    SetStatus(L"正在创建快捷方式", 86);
    fs::path application = root / L"crosshair.exe";
    if (g_desktopShortcut) {
        std::wstring desktop = KnownFolder(CSIDL_DESKTOPDIRECTORY);
        if (!desktop.empty()) CreateShortcut(fs::path(desktop) / L"Crosshair Studio.lnk", application, root);
    }
    if (g_startMenuShortcut) {
        std::wstring programs = KnownFolder(CSIDL_PROGRAMS);
        if (!programs.empty()) {
            fs::path menu = fs::path(programs) / L"Crosshair Studio";
            CreateShortcut(menu / L"Crosshair Studio.lnk", application, root);
            CreateShortcut(menu / L"卸载 Crosshair Studio.lnk", root / L"uninstall.exe", root);
        }
    }
    if (g_registerUninstaller) RegisterUninstaller(root);
    SetStatus(L"安装完成", 100);
    PostMessageW(g_window, WM_INSTALL_FINISHED, TRUE, 0);
    if (g_launchAfterInstall) ShellExecuteW(nullptr, L"open", application.c_str(), nullptr, root.c_str(), SW_SHOWNORMAL);
    CoUninitialize();
    return 0;
}

static void BeginInstall() {
    wchar_t path[2048] = {};
    GetWindowTextW(g_pathEdit, path, 2048);
    g_installPath = path;
    if (g_installPath.empty()) {
        MessageBoxW(g_window, L"请选择安装目录。", L"Crosshair Studio 安装程序", MB_OK | MB_ICONINFORMATION);
        return;
    }
    g_installing = true;
    g_finished = false;
    g_success = false;
    EnableWindow(g_pathEdit, FALSE);
    HANDLE thread = CreateThread(nullptr, 0, InstallWorker, nullptr, 0, nullptr);
    if (thread) CloseHandle(thread);
    else {
        g_installing = false;
        EnableWindow(g_pathEdit, TRUE);
        MessageBoxW(g_window, L"无法启动安装任务。", L"错误", MB_OK | MB_ICONERROR);
    }
    InvalidateRect(g_window, nullptr, FALSE);
}

static LRESULT CALLBACK WindowProc(HWND hwnd, UINT message, WPARAM wParam, LPARAM lParam) {
    switch (message) {
        case WM_CREATE: {
            g_pathEdit = CreateWindowExW(0, L"EDIT", L"", WS_CHILD | WS_VISIBLE | WS_BORDER | ES_AUTOHSCROLL,
                36, 153, 500, 32, hwnd, (HMENU)ID_PATH, g_instance, nullptr);
            SendMessageW(g_pathEdit, WM_SETFONT, (WPARAM)g_font, TRUE);
            std::wstring base = KnownFolder(CSIDL_LOCAL_APPDATA);
            std::wstring destination = base.empty() ? L"C:\\Crosshair Studio" : base + L"\\Programs\\Crosshair Studio";
            SetWindowTextW(g_pathEdit, destination.c_str());
            return 0;
        }
        case WM_PAINT: {
            PAINTSTRUCT paint;
            HDC dc = BeginPaint(hwnd, &paint);
            PaintInstaller(hwnd, dc);
            EndPaint(hwnd, &paint);
            return 0;
        }
        case WM_ERASEBKGND:
            return 1;
        case WM_CTLCOLOREDIT: {
            HDC dc = (HDC)wParam;
            SetTextColor(dc, RGB(240, 243, 245));
            SetBkColor(dc, RGB(31, 35, 38));
            static HBRUSH brush = CreateSolidBrush(RGB(31, 35, 38));
            return (LRESULT)brush;
        }
        case WM_LBUTTONDOWN: {
            int x = GET_X_LPARAM(lParam), y = GET_Y_LPARAM(lParam);
            if (!g_installing && PointIn(BrowseRect(), x, y)) {
                std::wstring path;
                if (ChooseFolder(hwnd, path)) SetWindowTextW(g_pathEdit, path.c_str());
            } else if (!g_installing && PointIn(DesktopRect(), x, y)) {
                g_desktopShortcut = !g_desktopShortcut;
            } else if (!g_installing && PointIn(StartMenuRect(), x, y)) {
                g_startMenuShortcut = !g_startMenuShortcut;
            } else if (!g_installing && PointIn(LaunchRect(), x, y)) {
                g_launchAfterInstall = !g_launchAfterInstall;
            } else if (!g_installing && PointIn(InstallRect(), x, y)) {
                if (g_finished) DestroyWindow(hwnd);
                else BeginInstall();
            }
            InvalidateRect(hwnd, nullptr, FALSE);
            return 0;
        }
        case WM_INSTALL_PROGRESS:
            g_progress = (int)wParam;
            InvalidateRect(hwnd, nullptr, FALSE);
            return 0;
        case WM_INSTALL_FINISHED:
            g_installing = false;
            g_finished = true;
            g_success = wParam != FALSE;
            g_progress = g_success ? 100 : g_progress;
            EnableWindow(g_pathEdit, TRUE);
            if (!g_success) MessageBoxW(hwnd, L"安装未完成，请检查安装目录权限。", L"安装失败", MB_OK | MB_ICONERROR);
            InvalidateRect(hwnd, nullptr, FALSE);
            return 0;
        case WM_CLOSE:
            if (g_installing) {
                MessageBoxW(hwnd, L"正在安装，请稍候。", L"Crosshair Studio 安装程序", MB_OK | MB_ICONINFORMATION);
                return 0;
            }
            DestroyWindow(hwnd);
            return 0;
        case WM_DESTROY:
            PostQuitMessage(0);
            return 0;
    }
    return DefWindowProcW(hwnd, message, wParam, lParam);
}

int WINAPI wWinMain(HINSTANCE instance, HINSTANCE, PWSTR, int showCommand) {
    SetProcessDPIAware();
    g_instance = instance;
    InitializeCriticalSection(&g_statusLock);

    bool silent = false;
    int argumentCount = 0;
    PWSTR* arguments = CommandLineToArgvW(GetCommandLineW(), &argumentCount);
    for (int i = 1; i < argumentCount; ++i) {
        std::wstring argument = arguments[i];
        std::wstring option = argument;
        std::transform(option.begin(), option.end(), option.begin(), ::towlower);
        if (option == L"/s") silent = true;
        else if (option == L"/nodesktop") g_desktopShortcut = false;
        else if (option == L"/nostartmenu") g_startMenuShortcut = false;
        else if (option == L"/nolaunch") g_launchAfterInstall = false;
        else if (option == L"/noregistry") g_registerUninstaller = false;
        else if (option.rfind(L"/d=", 0) == 0) g_installPath = argument.substr(3);
    }
    if (arguments) LocalFree(arguments);
    if (silent) {
        if (g_installPath.empty()) {
            std::wstring base = KnownFolder(CSIDL_LOCAL_APPDATA);
            g_installPath = base.empty() ? L"C:\\Crosshair Studio" : base + L"\\Programs\\Crosshair Studio";
        }
        DWORD result = InstallWorker(nullptr);
        DeleteCriticalSection(&g_statusLock);
        return (int)result;
    }

    CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    GdiplusStartupInput gdiplusInput;
    GdiplusStartup(&g_gdiplusToken, &gdiplusInput, nullptr);
    g_font = CreateFontW(-16, 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE,
        DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY,
        DEFAULT_PITCH | FF_DONTCARE, L"Microsoft YaHei UI");

    WNDCLASSEXW windowClass = {};
    windowClass.cbSize = sizeof(windowClass);
    windowClass.lpfnWndProc = WindowProc;
    windowClass.hInstance = instance;
    windowClass.hIcon = LoadIconW(instance, MAKEINTRESOURCEW(1));
    windowClass.hIconSm = windowClass.hIcon;
    windowClass.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    windowClass.lpszClassName = CLASS_NAME;
    RegisterClassExW(&windowClass);

    RECT bounds = {0, 0, 652, 440};
    AdjustWindowRectEx(&bounds, WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_MINIMIZEBOX, FALSE, 0);
    int width = bounds.right - bounds.left, height = bounds.bottom - bounds.top;
    int x = (GetSystemMetrics(SM_CXSCREEN) - width) / 2;
    int y = (GetSystemMetrics(SM_CYSCREEN) - height) / 2;
    g_window = CreateWindowExW(0, CLASS_NAME, L"Crosshair Studio 安装程序",
        WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_MINIMIZEBOX,
        x, y, width, height, nullptr, nullptr, instance, nullptr);
    if (!g_window) return 1;
    BOOL darkMode = TRUE;
    DwmSetWindowAttribute(g_window, 20, &darkMode, sizeof(darkMode));
    int corner = 2;
    DwmSetWindowAttribute(g_window, 33, &corner, sizeof(corner));
    ShowWindow(g_window, showCommand);
    UpdateWindow(g_window);

    MSG message;
    while (GetMessageW(&message, nullptr, 0, 0) > 0) {
        TranslateMessage(&message);
        DispatchMessageW(&message);
    }

    if (g_font) DeleteObject(g_font);
    GdiplusShutdown(g_gdiplusToken);
    CoUninitialize();
    DeleteCriticalSection(&g_statusLock);
    return (int)message.wParam;
}
