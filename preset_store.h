#pragma once

#include <string>
#include <vector>

namespace PresetStore {

std::wstring PathFor(const std::wstring& directory, const std::wstring& name);
std::vector<std::wstring> List(const std::wstring& directory);
bool Remove(const std::wstring& directory, const std::wstring& name);
bool Rename(const std::wstring& directory, const std::wstring& oldName,
    const std::wstring& newName);

}  // namespace PresetStore
