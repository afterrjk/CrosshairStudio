#define UNICODE
#define _UNICODE

#include "preset_store.h"

#include <windows.h>

#include <algorithm>

namespace PresetStore {

std::wstring PathFor(const std::wstring& directory, const std::wstring& name) {
    if (directory.empty() || name.empty()) return L"";
    return directory + L"\\" + name + L".ini";
}

std::vector<std::wstring> List(const std::wstring& directory) {
    std::vector<std::wstring> result;
    if (directory.empty()) return result;
    WIN32_FIND_DATA data = {};
    HANDLE find = FindFirstFile((directory + L"\\*.ini").c_str(), &data);
    if (find == INVALID_HANDLE_VALUE) return result;
    do {
        if (data.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) continue;
        std::wstring name = data.cFileName;
        if (name.size() >= 4 && name.compare(name.size() - 4, 4, L".ini") == 0) {
            name.resize(name.size() - 4);
        }
        if (!name.empty()) result.push_back(name);
    } while (FindNextFile(find, &data));
    FindClose(find);
    std::sort(result.begin(), result.end());
    return result;
}

bool Remove(const std::wstring& directory, const std::wstring& name) {
    std::wstring path = PathFor(directory, name);
    return !path.empty() && DeleteFile(path.c_str()) != FALSE;
}

bool Rename(const std::wstring& directory, const std::wstring& oldName,
    const std::wstring& newName) {
    std::wstring oldPath = PathFor(directory, oldName);
    std::wstring newPath = PathFor(directory, newName);
    if (oldPath.empty() || newPath.empty() || GetFileAttributes(oldPath.c_str()) == INVALID_FILE_ATTRIBUTES) {
        return false;
    }
    if (!CopyFile(oldPath.c_str(), newPath.c_str(), FALSE)) return false;
    if (DeleteFile(oldPath.c_str())) return true;
    DeleteFile(newPath.c_str());
    return false;
}

}  // namespace PresetStore
