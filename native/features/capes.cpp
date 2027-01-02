// SPDX-License-Identifier: GPL-3.0-or-later
#include "capes.h"
#include "cape_sim.h"
#include "../sdk/world.h"
#include <wincodec.h>
#include <algorithm>
#include <chrono>
#include <fstream>
#include <map>
#include <mutex>
#include <sstream>

namespace vareon::capes {
namespace {
std::mutex lock; // the render thread and the menu both read what follows
std::vector<cosmetics::Item> items;
std::map<std::string, std::shared_ptr<const Texture>> images;
cosmetics::State state;
std::wstring folder; // next to the DLL
uint64_t stateStamp, customStamp;
std::vector<uint32_t> sharedSkin;

std::wstring UserFile(const wchar_t* name) {
    wchar_t root[MAX_PATH]{}; GetEnvironmentVariableW(L"LOCALAPPDATA", root, MAX_PATH);
    std::wstring dir = std::wstring(root) + L"\\Vareon"; CreateDirectoryW(dir.c_str(), nullptr);
    return dir + L"\\" + name;
}
std::string ReadText(const std::wstring& path) {
    std::ifstream in(path.c_str(), std::ios::binary); if (!in) return "";
    std::stringstream s; s << in.rdbuf(); return s.str();
}
uint64_t Stamp(const std::wstring& path) { // 0 when the file isn't there
    WIN32_FILE_ATTRIBUTE_DATA d{};
    if (!GetFileAttributesExW(path.c_str(), GetFileExInfoStandard, &d)) return 0;
    return (uint64_t(d.ftLastWriteTime.dwHighDateTime) << 32 | d.ftLastWriteTime.dwLowDateTime) + d.nFileSizeLow;
}

// A cape PNG as RGBA, using the decoder built into Windows. "<name>.anim" beside it times the frames.
std::shared_ptr<const Texture> Load(const std::wstring& path) {
    HRESULT init = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    std::shared_ptr<Texture> out;
    IWICImagingFactory* factory = nullptr; IWICBitmapDecoder* decoder = nullptr; IWICBitmapFrameDecode* frame = nullptr; IWICFormatConverter* rgba = nullptr;
    UINT w = 0, h = 0;
    if (SUCCEEDED(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&factory))) &&
        SUCCEEDED(factory->CreateDecoderFromFilename(path.c_str(), nullptr, GENERIC_READ, WICDecodeMetadataCacheOnLoad, &decoder)) &&
        SUCCEEDED(decoder->GetFrame(0, &frame)) && SUCCEEDED(frame->GetSize(&w, &h)) &&
        (w == 64 || w == 128 || w == 256 || w == 512) && h >= w / 2 && h % (w / 2) == 0 && h / (w / 2) <= 64 && h <= 8192 &&
        SUCCEEDED(factory->CreateFormatConverter(&rgba)) &&
        SUCCEEDED(rgba->Initialize(frame, GUID_WICPixelFormat32bppRGBA, WICBitmapDitherTypeNone, nullptr, 0, WICBitmapPaletteTypeCustom))) {
        out = std::make_shared<Texture>();
        out->width = (int)w; out->pixels.resize((size_t)w * h);
        if (FAILED(rgba->CopyPixels(nullptr, w * 4, w * h * 4, reinterpret_cast<BYTE*>(out->pixels.data())))) out = nullptr;
        else out->delays = cosmetics::ParseDelays(ReadText(path.substr(0, path.find_last_of(L'.')) + L".anim"), (int)(h / (w / 2)));
    }
    if (rgba) rgba->Release(); if (frame) frame->Release(); if (decoder) decoder->Release(); if (factory) factory->Release();
    if (SUCCEEDED(init)) CoUninitialize();
    return out;
}

// The player's own cape, imported in the launcher. Call with the lock held.
void LoadCustom() {
    items.erase(std::remove_if(items.begin(), items.end(), [](const auto& i) { return i.id == "custom"; }), items.end());
    images.erase("custom");
    if (auto image = Load(UserFile(L"cape.png"))) { items.push_back({"custom", "Your cape", "cape.png", true}); images["custom"] = image; }
}

unsigned Shade(uint32_t c, float light) {
    return 0xFF000000u | unsigned(((c >> 16) & 255) * light) << 16 | unsigned(((c >> 8) & 255) * light) << 8 | unsigned((c & 255) * light);
}

void Draw(const sdk::WorldPlayer& player, std::vector<sdk::WorldQuad>& out) {
    using namespace cape;
    static Classic classic; static Cloth cloth; static std::chrono::steady_clock::time_point last;
    std::shared_ptr<const Texture> image; bool physics;
    {
        std::lock_guard<std::mutex> g(lock);
        auto found = images.find(state.cape);
        if (found != images.end() && cosmetics::Owned(items, state.cape)) image = found->second;
        physics = state.physics;
    }
    auto now = std::chrono::steady_clock::now();
    float seconds = std::chrono::duration<float>(now - last).count(); last = now;
    if (seconds > 0.5f) { classic.Reset(); cloth.Reset(); } // first frame, or nothing was drawn for a while
    if (!image) return;
    Wearer wearer{{player.feet[0], player.feet[1], player.feet[2]}, player.bodyYaw, player.sneaking, player.prone, player.pitch};
    Shape s = physics ? cloth.Update(wearer, seconds) : classic.Update(wearer, seconds);

    // which way each row of the sheet faces, away from the body
    Vec normal[Segments + 1];
    for (int i = 0; i <= Segments; ++i) {
        int a = (std::min)(i, Segments - 1);
        Vec n = Unit(Cross(s.across[i], s.point[a + 1] - s.point[a]), s.back);
        normal[i] = Dot(n, s.back) < 0 ? n * -1 : n;
    }
    // row is 0 to 16 down the cape, column 0 to 10 from the player's left, depth out of or into the body
    auto corner = [&](float row, float column, float depth) {
        int i = (std::min)((int)row, Segments - 1); float k = row - i;
        Vec point = s.point[i] + (s.point[i + 1] - s.point[i]) * k, across = s.across[i] + (s.across[i + 1] - s.across[i]) * k;
        return point + across * (column * Pixel - Width / 2) + normal[k < 0.5f ? i : i + 1] * (depth * Pixel / 2);
    };
    const int scale = image->Scale(), frame = Frame(*image);
    auto add = [&](Vec a, Vec b, Vec c, Vec d, uint32_t texel, float light) {
        if ((texel >> 24) < 128) return;
        sdk::WorldQuad q; Vec p[] = {a, b, c, d};
        for (int k = 0; k < 4; ++k) { q.p[k][0] = p[k].x; q.p[k][1] = p[k].y; q.p[k][2] = p[k].z; }
        q.rgba = Shade(texel, light); out.push_back(q);
    };
    // One side of the sheet with "detail" squares per skin pixel. Runs of one colour become one quad.
    auto side = [&](int detail, int u, bool mirrored, float depth, float light) {
        const int step = scale / detail, columns = 10 * detail;
        for (int y = 0; y < 16 * detail; ++y) {
            auto texel = [&](int column) { return image->At(frame, u * scale + (mirrored ? columns - 1 - column : column) * step, scale + y * step); };
            for (int x = 0, end = 0; x < columns; x = end) {
                uint32_t colour = texel(x);
                for (end = x + 1; end < columns && texel(end) == colour; ++end) {}
                float top = (float)y / detail, bottom = (float)(y + 1) / detail, from = (float)x / detail, to = (float)end / detail;
                add(corner(top, from, depth), corner(top, to, depth), corner(bottom, to, depth), corner(bottom, from, depth), colour, light);
            }
        }
    };
    // capped in the world, where every square is geometry: 4x outside, 2x against the back
    side((std::min)(scale, 4), 1, false, 1, 0.85f);
    side((std::min)(scale, 2), 12, true, -1, 0.6f);
    auto at = [&](int u, int v) { return image->At(frame, u * scale, v * scale); };
    for (int i = 0; i < Segments; ++i) {
        float r = (float)i;
        add(corner(r, 0, 1), corner(r, 0, -1), corner(r + 1, 0, -1), corner(r + 1, 0, 1), at(0, 1 + i), 0.7f);
        add(corner(r, 10, 1), corner(r, 10, -1), corner(r + 1, 10, -1), corner(r + 1, 10, 1), at(11, 1 + i), 0.7f);
    }
    for (int j = 0; j < 10; ++j) {
        float c = (float)j;
        add(corner(0, c, 1), corner(0, c + 1, 1), corner(0, c + 1, -1), corner(0, c, -1), at(1 + j, 0), 1.0f);
        add(corner(Segments, c, 1), corner(Segments, c + 1, 1), corner(Segments, c + 1, -1), corner(Segments, c, -1), at(11 + j, 0), 0.5f);
    }
    // farthest first, in case the material doesn't write depth
    auto away = [&](const sdk::WorldQuad& q) {
        float sum = 0;
        for (int axis = 0; axis < 3; ++axis) { float m = (q.p[0][axis] + q.p[2][axis]) / 2 - player.camera[axis]; sum += m * m; }
        return sum;
    };
    std::sort(out.begin(), out.end(), [&](const auto& a, const auto& b) { return away(a) > away(b); });
}

void Store() { // call with the lock held
    std::wstring file = UserFile(L"cosmetics.txt"), temp = file + L".client.tmp";
    { std::ofstream out(temp.c_str(), std::ios::binary | std::ios::trunc); out << cosmetics::WriteState(state); if (!out) return; }
    if (MoveFileExW(temp.c_str(), file.c_str(), MOVEFILE_REPLACE_EXISTING)) stateStamp = Stamp(file);
}
}

void Start(HMODULE self) {
    wchar_t path[MAX_PATH]{}; GetModuleFileNameW(self, path, MAX_PATH);
    std::wstring dll = path;
    {
        std::lock_guard<std::mutex> g(lock);
        folder = dll.substr(0, dll.find_last_of(L'\\')) + L"\\capes\\";
        items = cosmetics::ParseCatalogue(ReadText(folder + L"catalogue.txt"));
        for (const auto& item : items)
            if (auto image = Load(folder + std::wstring(item.file.begin(), item.file.end()))) images[item.id] = image;
        LoadCustom();
        customStamp = Stamp(UserFile(L"cape.png")) + Stamp(UserFile(L"cape.anim"));
        stateStamp = Stamp(UserFile(L"cosmetics.txt"));
        state = cosmetics::ParseState(ReadText(UserFile(L"cosmetics.txt")));
    }
    sdk::SetWorldDrawer(&Draw);
}

void Poll() {
    static ULONGLONG checked;
    if (GetTickCount64() - checked < 500) return;
    checked = GetTickCount64();
    std::lock_guard<std::mutex> g(lock);
    if (folder.empty()) return; // still loading
    uint64_t custom = Stamp(UserFile(L"cape.png")) + Stamp(UserFile(L"cape.anim")), saved = Stamp(UserFile(L"cosmetics.txt"));
    if (custom != customStamp) { customStamp = custom; LoadCustom(); }
    if (saved && saved != stateStamp) { stateStamp = saved; state = cosmetics::ParseState(ReadText(UserFile(L"cosmetics.txt"))); }
}

int Frame(const Texture& texture) { return cosmetics::FrameAt(texture.delays, GetTickCount64()); }

void ShareSkin(const std::vector<uint32_t>& skin) {
    if (skin.size() != 64 * 64 || skin == sharedSkin) return;
    std::ofstream out(UserFile(L"game-skin.raw").c_str(), std::ios::binary | std::ios::trunc);
    out.write(reinterpret_cast<const char*>(skin.data()), (std::streamsize)(skin.size() * 4));
    if (out) sharedSkin = skin;
}

std::vector<cosmetics::Item> Items() { std::lock_guard<std::mutex> g(lock); return items; }
std::shared_ptr<const Texture> Image(const std::string& id) {
    std::lock_guard<std::mutex> g(lock);
    auto found = images.find(id); return found == images.end() ? nullptr : found->second;
}
cosmetics::State Current() { std::lock_guard<std::mutex> g(lock); return state; }
bool Equip(const std::string& id) {
    std::lock_guard<std::mutex> g(lock);
    if (!id.empty() && !cosmetics::Owned(items, id)) return false;
    state.cape = id; Store(); return true;
}
void SetPhysics(bool on) { std::lock_guard<std::mutex> g(lock); state.physics = on; Store(); }
}
