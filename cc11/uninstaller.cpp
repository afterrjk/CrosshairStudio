#define NOMINMAX

#include <windows.h>
#include <shellapi.h>
#include <shlobj.h>
#include <tlhelp32.h>
#include <filesystem>
#include <string>

namespace fs = std::filesystem;

static void StopCrosshair() {
    HWND window = FindWindowW(L"CrosshairWindowClass", nullptr);
    if (window) {
        PostMessageW(window, WM_COMMAND, 1002, 0);
        for (int i = 0; i < 20 && IsWindow(window); ++i) Sleep(100);
    }
}

static std::wstring FolderPath(int csidl) {
    wchar_t path[MAX_PATH] = {};
    return SUCCEEDED(SHGetFolderPathW(nullptr, csidl, nullptr, SHGFP_TYPE_CURRENT, path)) ? path : L"";
}

static void DeleteShortcut(const fs::path& path) {
    std::error_code error;
    fs::remove(path, error);
}

int WINAPI wWinMain(HINSTANCE, HINSTANCE, PWSTR, int) {
    int answer = MessageBoxW(nullptr,
        L"确定要卸载 Crosshair Studio 吗？\n\n程序文件、当前配置和已保存预设都会被删除。",
        L"卸载 Crosshair Studio", MB_YESNO | MB_ICONQUESTION | MB_DEFBUTTON2);
    if (answer != IDYES) return 0;

    StopCrosshair();

    wchar_t executable[MAX_PATH] = {};
    GetModuleFileNameW(nullptr, executable, MAX_PATH);
    fs::path installDirectory = fs::path(executable).parent_path();

    std::wstring desktop = FolderPath(CSIDL_DESKTOPDIRECTORY);
    if (!desktop.empty()) DeleteShortcut(fs::path(desktop) / L"Crosshair Studio.lnk");

    std::wstring programs = FolderPath(CSIDL_PROGRAMS);
    if (!programs.empty()) {
        std::error_code error;
        fs::remove_all(fs::path(programs) / L"Crosshair Studio", error);
    }

    RegDeleteTreeW(HKEY_CURRENT_USER,
        L"Software\\Microsoft\\Windows\\CurrentVersion\\Uninstall\\CrosshairStudio");

    std::wstring command = L"/c ping 127.0.0.1 -n 2 > nul & rmdir /s /q \"" +
        installDirectory.wstring() + L"\"";
    ShellExecuteW(nullptr, L"open", L"cmd.exe", command.c_str(), nullptr, SW_HIDE);
    return 0;
}
