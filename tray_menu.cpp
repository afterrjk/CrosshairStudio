#include "tray_menu.h"

#include <algorithm>
#include <memory>

#include "ui_shell.h"

namespace TrayMenu {
namespace {

constexpr ULONG_PTR ITEM_MAGIC = 0x4353544D;

enum class ItemIcon {
    None,
    EyeOpen,
    EyeClosed,
    Presets,
    Settings,
    Exit,
};

struct ItemData {
    ULONG_PTR magic = ITEM_MAGIC;
    std::wstring label;
    ItemIcon icon = ItemIcon::None;
    bool separator = false;
    bool submenu = false;
    bool checked = false;
    bool enabled = true;
};

COLORREF ToColorRef(const Gdiplus::Color& color) {
    return RGB(color.GetR(), color.GetG(), color.GetB());
}

ItemData* DataFrom(ULONG_PTR value) {
    ItemData* data = reinterpret_cast<ItemData*>(value);
    return data && data->magic == ITEM_MAGIC ? data : nullptr;
}

void ConfigureMenu(HMENU menu, HBRUSH background) {
    MENUINFO info = {};
    info.cbSize = sizeof(info);
    info.fMask = MIM_BACKGROUND | MIM_STYLE;
    info.hbrBack = background;
    info.dwStyle = MNS_CHECKORBMP;
    SetMenuInfo(menu, &info);
}

void AddItem(HMENU menu, std::vector<std::unique_ptr<ItemData>>& storage,
    UINT command, const std::wstring& label, ItemIcon icon, bool enabled = true,
    bool checked = false, HMENU submenu = nullptr) {
    auto data = std::make_unique<ItemData>();
    data->label = label;
    data->icon = icon;
    data->enabled = enabled;
    data->checked = checked;
    data->submenu = submenu != nullptr;
    ItemData* raw = data.get();
    storage.push_back(std::move(data));

    MENUITEMINFOW item = {};
    item.cbSize = sizeof(item);
    item.fMask = MIIM_FTYPE | MIIM_ID | MIIM_STATE | MIIM_DATA;
    item.fType = MFT_OWNERDRAW;
    item.wID = command;
    item.fState = enabled ? MFS_ENABLED : MFS_DISABLED;
    item.dwItemData = reinterpret_cast<ULONG_PTR>(raw);
    if (submenu) {
        item.fMask |= MIIM_SUBMENU;
        item.hSubMenu = submenu;
    }
    InsertMenuItemW(menu, GetMenuItemCount(menu), TRUE, &item);
}

void AddSeparator(HMENU menu, std::vector<std::unique_ptr<ItemData>>& storage) {
    auto data = std::make_unique<ItemData>();
    data->separator = true;
    ItemData* raw = data.get();
    storage.push_back(std::move(data));
    MENUITEMINFOW item = {};
    item.cbSize = sizeof(item);
    item.fMask = MIIM_FTYPE | MIIM_DATA;
    item.fType = MFT_OWNERDRAW;
    item.dwItemData = reinterpret_cast<ULONG_PTR>(raw);
    InsertMenuItemW(menu, GetMenuItemCount(menu), TRUE, &item);
}

void DrawLineIcon(HDC dc, const RECT& bounds, ItemIcon icon, COLORREF color) {
    if (icon == ItemIcon::Settings || icon == ItemIcon::EyeOpen || icon == ItemIcon::EyeClosed) {
        Gdiplus::Graphics graphics(dc);
        graphics.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias);
        Gdiplus::Color iconColor(255, GetRValue(color), GetGValue(color), GetBValue(color));
        if (icon == ItemIcon::Settings) {
            UI::DrawIcon(graphics, UI::IconId::Settings, bounds, iconColor, 1.8f);
        } else if (icon == ItemIcon::EyeOpen) {
            UI::DrawIcon(graphics, UI::IconId::Eye, bounds, iconColor, 1.8f);
        } else {
            Gdiplus::Pen eyePen(iconColor, 1.8f);
            eyePen.SetStartCap(Gdiplus::LineCapRound);
            eyePen.SetEndCap(Gdiplus::LineCapRound);
            float left = (float)bounds.left + 3.0f;
            float right = (float)bounds.right - 3.0f;
            float centerX = ((float)bounds.left + bounds.right) / 2.0f;
            float centerY = ((float)bounds.top + bounds.bottom) / 2.0f;
            graphics.DrawBezier(&eyePen, left, centerY - 2.0f, left + 4.0f, centerY + 4.0f,
                right - 4.0f, centerY + 4.0f, right, centerY - 2.0f);
            graphics.DrawLine(&eyePen, centerX, centerY + 2.0f, centerX, centerY + 6.0f);
            graphics.DrawLine(&eyePen, centerX - 6.0f, centerY, centerX - 8.0f, centerY + 3.0f);
            graphics.DrawLine(&eyePen, centerX + 6.0f, centerY, centerX + 8.0f, centerY + 3.0f);
        }
        return;
    }

    int cx = (bounds.left + bounds.right) / 2;
    int cy = (bounds.top + bounds.bottom) / 2;
    HPEN pen = CreatePen(PS_SOLID, 2, color);
    HPEN oldPen = (HPEN)SelectObject(dc, pen);
    HBRUSH oldBrush = (HBRUSH)SelectObject(dc, GetStockObject(HOLLOW_BRUSH));

    if (icon == ItemIcon::Presets) {
        Rectangle(dc, cx - 8, cy - 8, cx + 7, cy + 7);
        MoveToEx(dc, cx - 5, cy - 3, nullptr); LineTo(dc, cx + 4, cy - 3);
        MoveToEx(dc, cx - 5, cy + 2, nullptr); LineTo(dc, cx + 2, cy + 2);
    } else if (icon == ItemIcon::Exit) {
        MoveToEx(dc, cx - 6, cy - 6, nullptr); LineTo(dc, cx + 6, cy + 6);
        MoveToEx(dc, cx + 6, cy - 6, nullptr); LineTo(dc, cx - 6, cy + 6);
    }

    SelectObject(dc, oldBrush);
    SelectObject(dc, oldPen);
    DeleteObject(pen);
}

}  // namespace

UINT Show(HWND owner, POINT anchor, bool crosshairVisible,
    const std::vector<std::wstring>& presets, const std::wstring& currentPreset,
    UINT toggleCommand, UINT settingsCommand, UINT exitCommand, UINT presetBase) {
    HMENU menu = CreatePopupMenu();
    HMENU presetMenu = CreatePopupMenu();
    if (!menu || !presetMenu) {
        if (presetMenu) DestroyMenu(presetMenu);
        if (menu) DestroyMenu(menu);
        return 0;
    }

    COLORREF backgroundColor = UI::IsLightTheme() ? RGB(250, 251, 253) : RGB(24, 28, 34);
    HBRUSH background = CreateSolidBrush(backgroundColor);
    ConfigureMenu(menu, background);
    ConfigureMenu(presetMenu, background);

    std::vector<std::unique_ptr<ItemData>> items;
    items.reserve(presets.size() + 8);
    AddItem(menu, items, toggleCommand, crosshairVisible ? L"隐藏准星" : L"显示准星",
        crosshairVisible ? ItemIcon::EyeClosed : ItemIcon::EyeOpen);
    if (presets.empty()) {
        AddItem(presetMenu, items, 0, L"暂无已保存预设", ItemIcon::None, false);
    } else {
        size_t count = std::min<size_t>(presets.size(), 1000);
        for (size_t index = 0; index < count; ++index) {
            bool checked = _wcsicmp(presets[index].c_str(), currentPreset.c_str()) == 0;
            AddItem(presetMenu, items, presetBase + (UINT)index, presets[index],
                ItemIcon::None, true, checked);
        }
    }
    AddItem(menu, items, 0, L"预设准星", ItemIcon::None, true, false, presetMenu);
    AddItem(menu, items, settingsCommand, L"设置", ItemIcon::Settings);
    AddSeparator(menu, items);
    AddItem(menu, items, exitCommand, L"退出", ItemIcon::Exit);

    SetForegroundWindow(owner);
    UINT flags = TPM_RIGHTBUTTON | TPM_RETURNCMD | TPM_NONOTIFY |
        TPM_LAYOUTRTL | TPM_LEFTALIGN;
    UINT command = TrackPopupMenuEx(menu, flags, anchor.x, anchor.y, owner, nullptr);
    PostMessageW(owner, WM_NULL, 0, 0);
    DestroyMenu(menu);
    DeleteObject(background);
    return command;
}

bool HandleMeasureItem(MEASUREITEMSTRUCT* measure) {
    if (!measure || measure->CtlType != ODT_MENU) return false;
    ItemData* data = DataFrom(measure->itemData);
    if (!data) return false;
    if (data->separator) {
        measure->itemWidth = 244;
        measure->itemHeight = 14;
        return true;
    }

    HDC dc = GetDC(nullptr);
    HFONT font = CreateFontW(-18, 0, 0, 0, FW_MEDIUM, FALSE, FALSE, FALSE,
        DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY,
        DEFAULT_PITCH | FF_DONTCARE, L"Microsoft YaHei UI");
    HFONT oldFont = (HFONT)SelectObject(dc, font);
    SIZE textSize = {};
    GetTextExtentPoint32W(dc, data->label.c_str(), (int)data->label.size(), &textSize);
    SelectObject(dc, oldFont);
    DeleteObject(font);
    ReleaseDC(nullptr, dc);
    measure->itemWidth = std::max<UINT>(244, std::min<UINT>(420, textSize.cx + 92));
    measure->itemHeight = 46;
    return true;
}

bool HandleDrawItem(DRAWITEMSTRUCT* draw) {
    if (!draw || draw->CtlType != ODT_MENU) return false;
    ItemData* data = DataFrom(draw->itemData);
    if (!data) return false;

    DWORD previousLayout = GetLayout(draw->hDC);
    SetLayout(draw->hDC, 0);

    bool light = UI::IsLightTheme();
    COLORREF background = light ? RGB(250, 251, 253) : RGB(24, 28, 34);
    COLORREF selected = light ? RGB(226, 239, 255) : RGB(39, 55, 72);
    COLORREF text = light ? RGB(25, 32, 42) : RGB(239, 243, 248);
    COLORREF muted = light ? RGB(120, 128, 140) : RGB(143, 153, 166);
    COLORREF accent = ToColorRef(UI::ACCENT);

    HBRUSH base = CreateSolidBrush(background);
    FillRect(draw->hDC, &draw->rcItem, base);
    DeleteObject(base);
    if (data->separator) {
        HPEN pen = CreatePen(PS_SOLID, 1, light ? RGB(220, 225, 232) : RGB(52, 59, 68));
        HPEN oldPen = (HPEN)SelectObject(draw->hDC, pen);
        int y = (draw->rcItem.top + draw->rcItem.bottom) / 2;
        MoveToEx(draw->hDC, draw->rcItem.left + 18, y, nullptr);
        LineTo(draw->hDC, draw->rcItem.right - 18, y);
        SelectObject(draw->hDC, oldPen);
        DeleteObject(pen);
        SetLayout(draw->hDC, previousLayout);
        return true;
    }

    bool highlighted = (draw->itemState & ODS_SELECTED) && data->enabled;
    if (highlighted) {
        HBRUSH fill = CreateSolidBrush(selected);
        HPEN oldPen = (HPEN)SelectObject(draw->hDC, GetStockObject(NULL_PEN));
        HBRUSH oldBrush = (HBRUSH)SelectObject(draw->hDC, fill);
        RoundRect(draw->hDC, draw->rcItem.left + 6, draw->rcItem.top + 3,
            draw->rcItem.right - 6, draw->rcItem.bottom - 3, 8, 8);
        SelectObject(draw->hDC, oldBrush);
        SelectObject(draw->hDC, oldPen);
        DeleteObject(fill);
    }

    COLORREF foreground = data->enabled ? (highlighted ? accent : text) : muted;
    RECT iconRect = {draw->rcItem.left + 14, draw->rcItem.top + 11,
        draw->rcItem.left + 38, draw->rcItem.bottom - 11};
    if (data->checked) {
        HPEN pen = CreatePen(PS_SOLID, 2, accent);
        HPEN oldPen = (HPEN)SelectObject(draw->hDC, pen);
        MoveToEx(draw->hDC, iconRect.left + 4, iconRect.top + 11, nullptr);
        LineTo(draw->hDC, iconRect.left + 9, iconRect.top + 16);
        LineTo(draw->hDC, iconRect.left + 19, iconRect.top + 5);
        SelectObject(draw->hDC, oldPen);
        DeleteObject(pen);
    } else {
        DrawLineIcon(draw->hDC, iconRect, data->icon, foreground);
    }

    HFONT font = CreateFontW(-18, 0, 0, 0, highlighted ? FW_SEMIBOLD : FW_MEDIUM,
        FALSE, FALSE, FALSE, DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
        CLEARTYPE_QUALITY, DEFAULT_PITCH | FF_DONTCARE, L"Microsoft YaHei UI");
    HFONT oldFont = (HFONT)SelectObject(draw->hDC, font);
    SetBkMode(draw->hDC, TRANSPARENT);
    SetTextColor(draw->hDC, foreground);
    RECT textRect = {draw->rcItem.left + 42, draw->rcItem.top,
        draw->rcItem.right - 42, draw->rcItem.bottom};
    DrawTextW(draw->hDC, data->label.c_str(), -1, &textRect,
        DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX);
    SelectObject(draw->hDC, oldFont);
    DeleteObject(font);
    SetLayout(draw->hDC, previousLayout);
    return true;
}

}  // namespace TrayMenu
