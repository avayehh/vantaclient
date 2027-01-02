// SPDX-License-Identifier: GPL-3.0-or-later
#include "game_icon.h"
#include <shellapi.h>
#include <shobjidl.h>
#include <string>

namespace vareon::game_icon {
void Apply(HWND window) {
    // vareon.ico sits next to the DLL
    HMODULE self = GetModuleHandleW(L"Vareon.dll");
    wchar_t path[MAX_PATH]{};
    if (!window || !self || !GetModuleFileNameW(self, path, MAX_PATH)) return;
    std::wstring icon = path; icon = icon.substr(0, icon.find_last_of(L'\\')) + L"\\vareon.ico";
    auto load = [&](int size) { return LoadImageW(nullptr, icon.c_str(), IMAGE_ICON, size, size, LR_LOADFROMFILE); };
    HANDLE big = load(256), small_ = load(GetSystemMetrics(SM_CXSMICON));
    if (!big || !small_) return;
    PostMessageW(window, WM_SETICON, ICON_BIG, reinterpret_cast<LPARAM>(big));
    PostMessageW(window, WM_SETICON, ICON_SMALL, reinterpret_cast<LPARAM>(small_));
    // The taskbar uses the installed app's icon unless the window has its own identity
    IPropertyStore* store = nullptr;
    if (FAILED(SHGetPropertyStoreForWindow(window, IID_PPV_ARGS(&store)))) return;
    const PROPERTYKEY appId{{0x9F4C2855, 0x9F79, 0x4B39, {0xA8, 0xD0, 0xE1, 0xD4, 0x2D, 0xE1, 0xD5, 0xF3}}, 5};
    wchar_t name[] = L"Vareon.Minecraft";
    PROPVARIANT value{}; value.vt = VT_LPWSTR; value.pwszVal = name;
    store->SetValue(appId, value); store->Commit(); store->Release();
}
}
