// Camera for Assassin's Creed Odyssey (Steam 1.5.6) - ASI plugin entry point.
// Presets of the camera's distance, side and height, switched in the game with a hotkey or the ACO Mod Menu.
#include <windows.h>

#include <algorithm>
#include <atomic>
#include <cstdio>
#include <string>
#include <vector>

#include "imgui.h"

#include "camera.h"
#include "fov.h"
#include "gameevents.h"
#include "log.h"
#include "overlay.h"
#include "presetfiles.h"
#include "settings.h"
#include "startup.h"

#define CAMERA_VERSION "0.1.0"

namespace {

// ---- Tuning: the preset name shown on screen ----
constexpr float kNameTop = 0.10f;          // from the top, as a fraction of the screen height
constexpr float kNameSize = 26.0f;         // text size, pixels at 1080 lines (scaled with the screen)
constexpr float kNoteSize = 17.0f;         // the "finding the camera" line under it
constexpr float kPadX = 18.0f, kPadY = 9.0f;
constexpr float kRounding = 6.0f;
constexpr ImU32 kBack = IM_COL32(0, 0, 0, 150);
constexpr ImU32 kText = IM_COL32(235, 225, 200, 255);
constexpr ImU32 kNoteText = IM_COL32(200, 190, 170, 255);
constexpr float kFadeSeconds = 0.4f;       // fading out at the end
constexpr float kMaxSearchShowSeconds = 40.0f;  // the "finding" line keeps the name up at most this long
constexpr char kSearchNote[] = "Finding the camera data, a few seconds...";
constexpr float kPresetPollSeconds = 2.0f;  // how often the Presets folder is checked for added, changed or deleted files
// True First Person Camera (TrueFirstPersonCamera.asi): while its first person is on, the camera is its own.
constexpr wchar_t kFirstPersonPlugin[] = L"TrueFirstPersonCamera.asi";
constexpr char kFirstPersonExport[] = "TFPC_FirstPersonOn";
constexpr char kMsgFirstPerson[] = "First person is on: presets wait until it is off";

// ---- The Mod Menu's buttons (data\ModMenu\Third Person Camera Editor.ini): names and the answers shown beside them ----
constexpr char kModMenuName[] = "Third Person Camera Editor";  // [Mod] Name= of the menu file (for ModMenu_Refresh)
constexpr char kButtonSection[] = "General";
constexpr char kSaveButton[] = "SaveAsNewPreset";
constexpr char kDeleteButton[] = "DeletePreset";
constexpr char kMsgSaved[] = "Saved as \"%s\" (file plugins\\ThirdPersonCameraEditor\\Presets\\%s.ini).";
constexpr char kMsgNoName[] = "Type a name in \"New preset name\" first (then press Enter).";
constexpr char kMsgBadName[] = "\"%s\" can't be a preset name: leave out \\ / : * ? \" < > | and a dot at the end.";
constexpr char kMsgTaken[] = "There is already a preset called \"%s\".";
constexpr char kMsgFull[] = "The list is full (%d presets): delete one first.";
constexpr char kMsgNoPreset[] = "No preset is in use.";
constexpr char kMsgSaveFailed[] = "Could not save it: see plugins\\ThirdPersonCameraEditor.log.";
constexpr char kMsgDeleted[] = "Deleted \"%s\". Now in use: \"%s\".";
constexpr char kMsgDeletedFileKept[] = "\"%s\" is off the list, but its file could not be deleted: see plugins\\ThirdPersonCameraEditor.log.";
constexpr char kMsgLastPreset[] = "\"%s\" is the only preset: it can't be deleted.";

// The game events the mod listens to (index = kind).
enum Kind : int { ControlBack, kKindCount };
const gameevents::Watch kEvents[kKindCount] = {
    {"WorldTransitionEndEvent", "SurvivalTest_WorldTransitionEndCtor"},  // the player has control after a loading screen
};

std::wstring g_ini;
Settings g_cfg;
std::atomic<bool> g_reload{false};  // the Mod Menu changed something
using TestKeyFn = int (*)(int);
TestKeyFn g_testKey = nullptr;  // the stand-in game's keyboard
std::string g_name;             // on screen
float g_nameLeft = 0, g_nameShown = 0;
float g_pollLeft = kPresetPollSeconds;
bool g_firstPerson = false;  // True First Person Camera's first person is on (render thread)
// Stand-in test only: [Test] Buttons=<button> <seconds>, ... presses the Mod Menu buttons at those times after the
// first frame (read only if present, never written; scripts\test-preset-files.py).
struct TestPress {
    std::string key;
    float at;
};
std::vector<TestPress> g_testPresses;
float g_frameTime = 0;

void ApplyCurrent(const char* why);

// Reads the ini, then brings the preset files and the ini in step (presetfiles.h) and reads again if that changed
// it. The preset in use is kept by name, so it stays the same preset when a file before it is deleted or it is renamed.
void Reload(bool menuOpen) {
    g_cfg = settings::Load(g_ini);
    std::wstring inUse;
    if (g_cfg.preset >= 1 && g_cfg.preset <= static_cast<int>(g_cfg.presets.size())) inUse = g_cfg.presets[g_cfg.preset - 1].name;
    bool changed = false;
    for (int pass = 0; pass < 3; ++pass) {  // a second pass writes the files of default presets put back by Load
        const presetfiles::Result r = presetfiles::Sync(menuOpen);
        for (const auto& [from, to] : r.renamed)
            if (!_wcsicmp(from.c_str(), inUse.c_str())) inUse = to;
        if (!r.iniChanged) break;
        g_cfg = settings::Load(g_ini);
        changed = true;
    }
    if (!changed || inUse.empty()) return;
    int at = 0;
    for (size_t i = 0; i < g_cfg.presets.size(); ++i)
        if (!_wcsicmp(g_cfg.presets[i].name.c_str(), inUse.c_str())) at = static_cast<int>(i) + 1;
    if (!at) LOG("presets: the preset in use (%ls) is gone; using the first one", inUse.c_str());
    if (!at) at = 1;
    if (at != g_cfg.preset) {
        g_cfg.preset = at;
        settings::SavePreset(g_ini, at);
    }
}

void ApplyCurrent(const char* why) {
    camera::Look look;
    const Preset* p = nullptr;
    if (g_cfg.enabled && g_cfg.preset >= 1 && g_cfg.preset <= static_cast<int>(g_cfg.presets.size())) p = &g_cfg.presets[g_cfg.preset - 1];
    if (p && !g_firstPerson) look = p->look;  // first person: the game's own camera numbers, whatever the preset
    LOG("camera: %s: %s%s%ls", why, g_cfg.enabled ? "" : "mod off, ", g_firstPerson ? "first person on (the game's camera), preset " : "",
        p ? p->name.c_str() : L"(no such preset: the game's camera)");
    camera::SetSearchEvery(g_cfg.searchEvery);
    camera::Set(look);
}

std::string Utf8(const std::wstring& w) {
    if (w.empty()) return {};
    const int n = WideCharToMultiByte(CP_UTF8, 0, w.c_str(), static_cast<int>(w.size()), nullptr, 0, nullptr, nullptr);
    std::string s(n, '\0');
    WideCharToMultiByte(CP_UTF8, 0, w.c_str(), static_cast<int>(w.size()), s.data(), n, nullptr, nullptr);
    return s;
}

// The preset in use (nullptr = none).
const Preset* InUse() {
    if (g_cfg.preset >= 1 && g_cfg.preset <= static_cast<int>(g_cfg.presets.size())) return &g_cfg.presets[g_cfg.preset - 1];
    return nullptr;
}

// Makes preset `name` the one in use (after the list changed under the Mod Menu's buttons).
void UsePreset(const std::wstring& name) {
    for (size_t i = 0; i < g_cfg.presets.size(); ++i)
        if (!_wcsicmp(g_cfg.presets[i].name.c_str(), name.c_str())) {
            g_cfg.preset = static_cast<int>(i) + 1;
            settings::SavePreset(g_ini, g_cfg.preset);
        }
}

// "Save the preset in use as a new preset": a copy named as typed in "New preset name", made the one in use.
bool SaveAsNewPreset(std::string& msg) {
    char buf[512];
    Reload(true);  // the menu saved the player's changes (the typed name included) just before the call
    const Preset* p = InUse();
    const std::wstring name = g_cfg.newPresetName;
    const std::string name8 = Utf8(name);
    bool ok = false;
    if (!p) std::snprintf(buf, sizeof buf, "%s", kMsgNoPreset);
    else if (name.empty()) std::snprintf(buf, sizeof buf, "%s", kMsgNoName);
    else if (!presetfiles::UsableName(name)) std::snprintf(buf, sizeof buf, kMsgBadName, name8.c_str());
    else if (std::any_of(g_cfg.presets.begin(), g_cfg.presets.end(), [&](const Preset& q) { return !_wcsicmp(q.name.c_str(), name.c_str()); }))
        std::snprintf(buf, sizeof buf, kMsgTaken, name8.c_str());
    else if (static_cast<int>(g_cfg.presets.size()) >= settings::MaxPresets()) std::snprintf(buf, sizeof buf, kMsgFull, settings::MaxPresets());
    else if (!presetfiles::CopyInIni(p->name, name)) std::snprintf(buf, sizeof buf, "%s", kMsgSaveFailed);
    else {
        settings::SaveNewPresetName(g_ini, L"");
        Reload(true);  // writes the new preset's file
        UsePreset(name);
        ApplyCurrent("saved as a new preset");
        std::snprintf(buf, sizeof buf, kMsgSaved, name8.c_str(), name8.c_str());
        ok = true;
    }
    msg = buf;
    return ok;
}

// "Delete the preset in use": its line, its situation lines and its file; the preset before it is then in use.
bool DeletePreset(std::string& msg) {
    char buf[512];
    Reload(true);
    const Preset* p = InUse();
    if (!p) {
        msg = kMsgNoPreset;
        return false;
    }
    const std::wstring name = p->name;
    const std::string name8 = Utf8(name);
    if (g_cfg.presets.size() <= 1) {
        std::snprintf(buf, sizeof buf, kMsgLastPreset, name8.c_str());
        msg = buf;
        return false;
    }
    const int next = g_cfg.preset > 1 ? g_cfg.preset - 1 : 2;  // the one before it (the second if it was the first)
    const std::wstring nextName = g_cfg.presets[next - 1].name;
    const bool fileGone = presetfiles::Remove(name);
    Reload(true);
    UsePreset(nextName);
    ApplyCurrent("preset deleted");
    if (fileGone) std::snprintf(buf, sizeof buf, kMsgDeleted, name8.c_str(), Utf8(nextName).c_str());
    else std::snprintf(buf, sizeof buf, kMsgDeletedFileKept, name8.c_str());
    msg = buf;
    return fileGone;
}

// ModMenu_Refresh of the installed Mod Menu (nullptr = an older Mod Menu, or none).
ModMenu_RefreshFn MenuRefresh() {
    static ModMenu_RefreshFn fn = nullptr;
    if (!fn)
        if (HMODULE m = GetModuleHandleW(L"ModMenu.asi")) fn = reinterpret_cast<ModMenu_RefreshFn>(GetProcAddress(m, "ModMenu_Refresh"));
    return fn;
}

bool Pressed(int vk, bool focused) {
    static bool was[256] = {};
    if (vk <= 0 || vk > 255) return false;
    const bool down = g_testKey ? g_testKey(vk) != 0 : focused && (GetAsyncKeyState(vk) & 0x8000) != 0;
    const bool edge = down && !was[vk];
    was[vk] = down;
    return edge;
}

void NextPreset() {
    const int n = static_cast<int>(g_cfg.presets.size());
    for (int step = 1; step <= n; ++step) {
        const int i = (g_cfg.preset - 1 + step) % n;  // works when preset is out of range too
        if (!g_cfg.presets[(i + n) % n].hotkey) continue;
        g_cfg.preset = (i + n) % n + 1;
        settings::SavePreset(g_ini, g_cfg.preset);
        ApplyCurrent("hotkey");
        if (g_cfg.showName) {
            g_name = Utf8(g_cfg.presets[g_cfg.preset - 1].name);
            g_nameLeft = g_cfg.nameSeconds;
            g_nameShown = 0;
        }
        return;
    }
    LOG("camera: hotkey: no preset has \"hotkey\" in its line");
}

void DrawName(float dt, HWND hwnd) {
    if (g_nameLeft <= 0) return;
    const bool searching = camera::Searching();
    g_nameShown += dt;
    if (!searching || g_nameShown > kMaxSearchShowSeconds) g_nameLeft -= dt;
    RECT rc{};
    GetClientRect(hwnd, &rc);
    const float W = static_cast<float>(rc.right), H = static_cast<float>(rc.bottom);
    const float scale = H / 1080.0f;
    const float alpha = g_nameLeft < kFadeSeconds ? g_nameLeft / kFadeSeconds : 1.0f;
    ImFont* font = ImGui::GetFont();
    const float big = kNameSize * scale, small = kNoteSize * scale;
    const ImVec2 a = font->CalcTextSizeA(big, FLT_MAX, 0.0f, g_name.c_str());
    ImVec2 b(0, 0);
    if (searching) b = font->CalcTextSizeA(small, FLT_MAX, 0.0f, kSearchNote);
    const float w = (a.x > b.x ? a.x : b.x) + 2 * kPadX * scale;
    const float h = a.y + (searching ? b.y + 4 * scale : 0) + 2 * kPadY * scale;
    const float x = (W - w) / 2, y = H * kNameTop;
    auto fade = [&](ImU32 c) { return (c & 0x00FFFFFF) | (static_cast<ImU32>(((c >> 24) & 0xFF) * alpha) << 24); };
    ImDrawList* dl = ImGui::GetForegroundDrawList();
    dl->AddRectFilled(ImVec2(x, y), ImVec2(x + w, y + h), fade(kBack), kRounding * scale);
    dl->AddText(font, big, ImVec2((W - a.x) / 2, y + kPadY * scale), fade(kText), g_name.c_str());
    if (searching) dl->AddText(font, small, ImVec2((W - b.x) / 2, y + kPadY * scale + a.y + 4 * scale), fade(kNoteText), kSearchNote);
}

extern "C" __declspec(dllexport) int ModMenu_ButtonPressed(const char* section, const char* key, char* message, int messageSize);

void ReadTestPresses() {
    wchar_t buf[512];
    GetPrivateProfileStringW(L"Test", L"Buttons", L"", buf, 512, g_ini.c_str());
    const std::string line = Utf8(buf);
    size_t at = 0;
    while (at < line.size()) {
        size_t comma = line.find(',', at);
        if (comma == std::string::npos) comma = line.size();
        char key[64] = {};
        float t = 0;
        if (std::sscanf(line.substr(at, comma - at).c_str(), " %63s %f", key, &t) == 2) g_testPresses.push_back({key, t});
        at = comma + 1;
    }
    if (!g_testPresses.empty()) LOG("test: %zu button press(es) from [Test] Buttons", g_testPresses.size());
}

// True First Person Camera's first person on/off (0 = that plugin is not installed, or too old to say).
bool FirstPersonOn() {
    using Fn = int (*)();
    static Fn fn = nullptr;
    static int tries = 0;
    if (!fn && tries < 600) {  // it may load after us: keep looking for a while
        ++tries;
        if (HMODULE m = GetModuleHandleW(kFirstPersonPlugin)) fn = reinterpret_cast<Fn>(GetProcAddress(m, kFirstPersonExport));
    }
    return fn && fn() != 0;
}

void Frame(float dt, HWND hwnd) {
    if (const bool fp = FirstPersonOn(); fp != g_firstPerson) {
        g_firstPerson = fp;
        ApplyCurrent(fp ? "first person on" : "first person off");
    }
    g_frameTime += dt;
    for (TestPress& tp : g_testPresses)
        if (tp.at > 0 && g_frameTime >= tp.at) {
            tp.at = 0;
            char msg[256];
            ModMenu_ButtonPressed(kButtonSection, tp.key.c_str(), msg, sizeof msg);
        }
    for (const gameevents::Event& e : gameevents::Poll())
        if (e.kind == ControlBack) camera::LoadingEnded();
    if (g_reload.exchange(false)) {
        Reload(ModMenu_IsOpenNow() != 0);
        ApplyCurrent("changed in the Mod Menu");
    }
    // Preset files added, changed or deleted (also while playing). While the Mod Menu is open only if it can be told
    // to read the list again (ModMenu_Refresh); an older Mod Menu would show, and could write back, the old list.
    g_pollLeft -= dt;
    if (g_pollLeft <= 0) {
        g_pollLeft = kPresetPollSeconds;
        const bool open = ModMenu_IsOpenNow() != 0;
        if ((!open || MenuRefresh()) && presetfiles::FolderChanged()) {
            Reload(false);
            ApplyCurrent("preset files changed");
            if (open) MenuRefresh()(kModMenuName);
        }
    }
    fov::Update(g_cfg.enabled ? g_cfg.fieldOfView : 0);  // ours, or the game's own back when off
    const bool focused = GetForegroundWindow() == hwnd;
    if (Pressed(g_cfg.nextKey, focused) && g_cfg.enabled && !ModMenu_IsOpenNow()) {
        if (!g_firstPerson) NextPreset();
        else if (g_cfg.showName) {  // say why nothing happens
            g_name = kMsgFirstPerson;
            g_nameLeft = g_cfg.nameSeconds;
            g_nameShown = 0;
        }
    }
    DrawName(dt, hwnd);
}

DWORD WINAPI InitThread(LPVOID) {
    const std::wstring dir = startup::PluginDir();
    LOG("Third Person Camera Editor " CAMERA_VERSION " starting");
    const HWND gameWindow = startup::WaitForGameWindow();
    if (!gameWindow) return 0;  // launcher copy: exits without ever writing the log
    logx::Commit(dir + L"ThirdPersonCameraEditor.log");
    LOG("game window found (%p)", gameWindow);
    g_ini = dir + L"ThirdPersonCameraEditor.ini";
    presetfiles::Init(dir, g_ini);
    Reload(false);
    ReadTestPresses();
    LOG("settings: %s, preset %d of %zu, next-preset key %s", g_cfg.enabled ? "on" : "off", g_cfg.preset, g_cfg.presets.size(),
        settings::KeyName(g_cfg.nextKey).c_str());
    g_testKey = reinterpret_cast<TestKeyFn>(GetProcAddress(GetModuleHandleW(nullptr), "SurvivalTest_KeyDown"));
    Sleep(2000);  // let the game finish creating its renderer

    startup::HookSetupLock hookLock;
    if (!camera::Install()) return 0;
    gameevents::Install(kEvents, kKindCount);
    ApplyCurrent("start");  // before the overlay: from then on only the render thread touches g_cfg
    const bool overlayOk = overlay::Install(nullptr, Frame, L"");
    hookLock.Release();
    if (!overlayOk) LOG("overlay could not be installed: no hotkey and no name on screen (the Mod Menu still works)");
    LOG("startup complete");
    return 0;
}

}  // namespace

// ---- ACO Mod Menu (optional; see ModMenuAPI.h). The texts are in plugins\ModMenu\Third Person Camera Editor.ini. ----
extern "C" __declspec(dllexport) const char* ModMenu_ModVersion() { return CAMERA_VERSION; }
extern "C" __declspec(dllexport) int ModMenu_GetSettings(const ModMenuSetting** out) {
    const auto& list = settings::Describe();
    *out = list.data();
    return static_cast<int>(list.size());
}
extern "C" __declspec(dllexport) void ModMenu_SettingChanged(const char*, const char*) { g_reload = true; }
// The buttons on Camera's page (render thread, the same one that runs Frame; the menu reads the ini again after).
extern "C" __declspec(dllexport) int ModMenu_ButtonPressed(const char* section, const char* key, char* message, int messageSize) {
    std::string msg;
    int ok = 0;
    if (section && key && !_stricmp(section, kButtonSection) && !_stricmp(key, kSaveButton)) ok = SaveAsNewPreset(msg) ? 1 : 0;
    else if (section && key && !_stricmp(section, kButtonSection) && !_stricmp(key, kDeleteButton)) ok = DeletePreset(msg) ? 1 : 0;
    else LOG("Mod Menu: unknown button %s/%s", section ? section : "?", key ? key : "?");
    LOG("Mod Menu button %s/%s: %s", section ? section : "?", key ? key : "?", msg.c_str());
    if (message && messageSize > 0) std::snprintf(message, static_cast<size_t>(messageSize), "%s", msg.c_str());
    return ok;
}

// ---- For ACO Research (optional): the numbers the game loaded into a camera data object (36 floats), so it can name
// camera objects while a preset has changed them. 1 = copied, 0 = not an object this mod manages.
extern "C" __declspec(dllexport) int TPCE_GameNumbers(const void* object, float* out36) {
    return object && out36 && camera::GameNumbers(reinterpret_cast<uintptr_t>(object), out36) ? 1 : 0;
}

BOOL APIENTRY DllMain(HMODULE module, DWORD reason, LPVOID) {
    if (reason == DLL_PROCESS_ATTACH) {
        DisableThreadLibraryCalls(module);
        if (HANDLE t = CreateThread(nullptr, 0, InitThread, nullptr, 0, nullptr)) CloseHandle(t);
    }
    return TRUE;
}
