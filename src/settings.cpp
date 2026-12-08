#include "settings.h"

#include <windows.h>

#include <cstdio>
#include <cwchar>
#include <deque>

#include "log.h"

namespace {

// The default ini: the one place every default is written down.
constexpr wchar_t kDefaultIni[] =
    L"; Camera for Assassin's Creed Odyssey (ThirdPersonCameraEditor.asi).\r\n"
    L"; Change these in the game with the ACO Mod Menu (End key): changes show at once.\r\n"
    L"\r\n"
    L"[General]\r\n"
    L"; 1 = on, 0 = the game's own camera.\r\n"
    L"Enabled=1\r\n"
    L"; The preset in use: 1 = the first line of [Presets], 2 = the second...\r\n"
    L"Preset=1\r\n"
    L"; Switches to the next preset that has \"hotkey\" in its line. (F7 is Survival Mode's, End the Mod Menu's, F9 the game's quick load.)\r\n"
    L"NextPresetKey=F4\r\n"
    L"; 1 = show the preset's name on screen when the hotkey switches to it.\r\n"
    L"ShowName=1\r\n"
    L"; How long the name stays on screen, in seconds.\r\n"
    L"NameSeconds=2\r\n"
    L"; Field of view, like the game's own slider (which stops at 115 %): 1.45 = 145 %. While the mod runs it replaces the\r\n"
    L"; game's setting (the game's slider then changes nothing). 0 = use the game's own setting.\r\n"
    L"FieldOfView=1.45\r\n"
    L"; The name for the Mod Menu's \"Save the preset in use as a new preset\" button (typed in the menu).\r\n"
    L"NewPresetName=\r\n"
    L"\r\n"
    L"[Presets]\r\n"
    L"; Name=Distance, Side, Height, then optional words:\r\n"
    L";   Distance: times the normal distance (1 = unchanged, 0.5 = half as far).\r\n"
    L";   Side: metres to the side. Height: metres up (negative = down).\r\n"
    L";   vanilla: start from the original game's camera, even with a camera mod (Ascension...) installed.\r\n"
    L";   hotkey: NextPresetKey switches to this preset.\r\n"
    L"; Each preset is also a file in plugins\\ThirdPersonCameraEditor\\Presets\\ (file name = preset name), kept in step with this list:\r\n"
    L";   share a preset by sharing its file; a file put there is added (also while the game runs);\r\n"
    L";   deleting or renaming a file deletes or renames the preset. A changed file wins over the lines here.\r\n"
    L"Game camera=1, 0, 0, hotkey\r\n"
    L"Vanilla=1, 0, 0, vanilla, hotkey\r\n"
    L"Close=0.45, 0.35, 0.31, vanilla, hotkey\r\n"
    L"My preset 1=1, 0, 0\r\n"
    L"My preset 2=1, 0, 0\r\n"
    L"My preset 3=1, 0, 0\r\n"
    L"\r\n"
    L"; ---- Per situation: a preset's camera in one situation, on top of its line in [Presets] ----\r\n"
    L"; Preset name=Distance, Side, Height: ADDED to the preset's numbers. No line, or 0, 0, 0 = the same as the preset.\r\n"
    L"; Example: under [Walking], Close=0.15, 0, -0.05 makes Close 0.60, 0.35, 0.26 while walking.\r\n"
    L"\r\n"
    L"[Walking]\r\n"
    L"; Standing still mixes the walking and running cameras.\r\n"
    L";   like running: walk with the running camera (the original game zooms in and lowers it when you walk).\r\n"
    L"Close=0, 0, 0, like running\r\n"
    L"\r\n"
    L"[Running]\r\n"
    L"\r\n"
    L"[Sneaking]\r\n"
    L"\r\n"
    L"[Swimming]\r\n"
    L"; On the water.\r\n"
    L"\r\n"
    L"[Diving]\r\n"
    L"; Under water.\r\n"
    L"\r\n"
    L"[Horse]\r\n"
    L"; Riding a horse (or another mount).\r\n"
    L"\r\n"
    L"[Boat]\r\n"
    L"; Steering the small boat (not the Adrestia).\r\n"
    L"\r\n"
    L"[Aiming]\r\n"
    L"; Aiming a bow, arrow drawn or not.\r\n"
    L"\r\n"
    L"[Arrow]\r\n"
    L"; The Hunter arrow ability, while the camera follows the arrow.\r\n";

constexpr wchar_t kLikeRunningWord[] = L"like running";  // the Walking word (also in the Mod Menu page, Word=)
constexpr wchar_t kNoChangeLine[] = L"0, 0, 0";          // a situation line that changes nothing (Mod Menu defaults)

constexpr int kMaxPresets = 50;  // the Mod Menu's range for Preset (and how many its drop-down lists)
constexpr float kMaxSearchEverySeconds = 600;
constexpr float kMinFieldOfView = 0.5f;  // FieldOfView: above 0 and below this = this (0 = the game's own setting)
constexpr float kMaxFieldOfView = 2.0f;

enum class Kind { Bool, Float, Int, Key, Text };
struct Setting {
    const wchar_t* section;
    const wchar_t* key;
    Kind kind;
    double lo, hi;
};
// Every single-value setting (the defaults are in kDefaultIni).
constexpr Setting kSettings[] = {
    {L"General", L"Enabled", Kind::Bool, 0, 1},
    {L"General", L"Preset", Kind::Int, 1, kMaxPresets},
    {L"General", L"NextPresetKey", Kind::Key, 0, 0},
    {L"General", L"ShowName", Kind::Bool, 0, 1},
    {L"General", L"NameSeconds", Kind::Float, 0.5, 10},
    {L"General", L"FieldOfView", Kind::Float, 0, kMaxFieldOfView},
    {L"General", L"NewPresetName", Kind::Text, 0, 0},
};

std::wstring Trim(const std::wstring& s) {
    const size_t a = s.find_first_not_of(L" \t\r\n"), b = s.find_last_not_of(L" \t\r\n");
    return a == std::wstring::npos ? L"" : s.substr(a, b - a + 1);
}

std::string Utf8(const std::wstring& w) {
    if (w.empty()) return {};
    const int n = WideCharToMultiByte(CP_UTF8, 0, w.c_str(), static_cast<int>(w.size()), nullptr, 0, nullptr, nullptr);
    std::string s(n, '\0');
    WideCharToMultiByte(CP_UTF8, 0, w.c_str(), static_cast<int>(w.size()), s.data(), n, nullptr, nullptr);
    return s;
}

// key=value lines of one section of the default ini, in order.
std::vector<std::pair<std::wstring, std::wstring>> DefaultLines(const wchar_t* section) {
    std::vector<std::pair<std::wstring, std::wstring>> out;
    const std::wstring text = kDefaultIni;
    bool in = false;
    for (size_t at = 0; at < text.size();) {
        size_t end = text.find(L'\n', at);
        if (end == std::wstring::npos) end = text.size();
        const std::wstring line = Trim(text.substr(at, end - at));
        at = end + 1;
        if (line.empty() || line[0] == L';') continue;
        if (line[0] == L'[') {
            in = _wcsicmp(line.substr(1, line.size() - 2).c_str(), section) == 0;
            continue;
        }
        const size_t eq = line.find(L'=');
        if (in && eq != std::wstring::npos) out.push_back({Trim(line.substr(0, eq)), Trim(line.substr(eq + 1))});
    }
    return out;
}

std::wstring DefaultValue(const wchar_t* section, const wchar_t* key) {
    for (const auto& [k, v] : DefaultLines(section))
        if (_wcsicmp(k.c_str(), key) == 0) return v;
    return L"";
}

constexpr wchar_t kMissing[] = L"\x1";
std::wstring Raw(const std::wstring& path, const wchar_t* section, const wchar_t* key) {
    wchar_t buf[512];
    GetPrivateProfileStringW(section, key, kMissing, buf, 512, path.c_str());
    return Trim(buf);
}

struct NamedKey {
    const wchar_t* name;
    int vk;
};
// Besides letters, digits, F1-F24 and Num0-Num9 (the first name of a key is the one written back).
const NamedKey kNamedKeys[] = {
    {L"Up", VK_UP},         {L"Down", VK_DOWN},   {L"Left", VK_LEFT},       {L"Right", VK_RIGHT},  {L"Insert", VK_INSERT},
    {L"Delete", VK_DELETE}, {L"Home", VK_HOME},   {L"End", VK_END},         {L"PageUp", VK_PRIOR}, {L"PageDown", VK_NEXT},
    {L"Tab", VK_TAB},       {L"Enter", VK_RETURN}, {L"Backspace", VK_BACK}, {L"Space", VK_SPACE},  {L"Shift", VK_SHIFT},
    {L"Ctrl", VK_CONTROL},  {L"Alt", VK_MENU},    {L"Mouse4", VK_XBUTTON1}, {L"Mouse5", VK_XBUTTON2},
};

int ParseKey(const std::wstring& raw) {
    std::wstring s;
    for (wchar_t c : raw)
        if (c != L' ') s += static_cast<wchar_t>(towupper(c));
    if (s.empty() || s == L"NONE") return 0;
    for (const NamedKey& k : kNamedKeys)
        if (_wcsicmp(s.c_str(), k.name) == 0) return k.vk;
    if (s.size() == 4 && s.rfind(L"NUM", 0) == 0 && iswdigit(s[3])) return VK_NUMPAD0 + (s[3] - L'0');
    if (s.size() == 1 && ((s[0] >= L'A' && s[0] <= L'Z') || (s[0] >= L'0' && s[0] <= L'9'))) return s[0];
    if (s.size() >= 2 && s[0] == L'F') {
        const int n = _wtoi(s.c_str() + 1);
        if (n >= 1 && n <= 24) return VK_F1 + n - 1;
    }
    if (s.rfind(L"0X", 0) == 0) {
        const int v = static_cast<int>(std::wcstol(s.c_str() + 2, nullptr, 16));
        if (v > 0 && v < 256) return v;
    }
    return -1;  // not a key name
}

// One setting's value: the file's, else (missing or not valid) the default's.
double Value(const std::wstring& path, const Setting& s) {
    for (int pass = 0; pass < 2; ++pass) {
        const std::wstring raw = pass == 0 ? Raw(path, s.section, s.key) : DefaultValue(s.section, s.key);
        if (raw == kMissing) continue;
        if (s.kind == Kind::Key) {
            const int vk = ParseKey(raw);
            if (vk >= 0) return vk;
        } else {
            wchar_t* end = nullptr;
            double d = std::wcstod(raw.c_str(), &end);
            if (end != raw.c_str()) {
                if (d < s.lo) d = s.lo;
                if (d > s.hi) d = s.hi;
                return s.kind == Kind::Float ? d : static_cast<double>(static_cast<long long>(d + (d < 0 ? -0.5 : 0.5)));
            }
        }
        if (pass == 0) LOG("settings: [%ls] %ls=%ls is not valid; using the default", s.section, s.key, raw.c_str());
    }
    return 0;
}

// "Name=Distance, Side, Height[, vanilla][, hotkey]"
bool ParsePreset(const std::wstring& name, const std::wstring& line, Preset& p) {
    p = Preset{};
    p.name = name;
    float* nums[3] = {&p.look.distance, &p.look.side, &p.look.height};
    int n = 0;
    size_t at = 0;
    while (at <= line.size()) {
        const size_t comma = line.find(L',', at);
        const std::wstring part = Trim(line.substr(at, comma == std::wstring::npos ? std::wstring::npos : comma - at));
        if (!_wcsicmp(part.c_str(), L"vanilla")) p.look.vanilla = true;
        else if (!_wcsicmp(part.c_str(), L"hotkey")) p.hotkey = true;
        else if (!part.empty()) {
            wchar_t* end = nullptr;
            const float v = std::wcstof(part.c_str(), &end);
            if (end == part.c_str() || n >= 3) return false;
            *nums[n++] = v;
        }
        if (comma == std::wstring::npos) break;
        at = comma + 1;
    }
    if (n < 1) return false;
    if (p.look.distance < 0) p.look.distance = 0;
    return true;
}

// "Distance, Side, Height[, like running]" (missing numbers = 0)
bool ParseChange(int situation, const std::wstring& line, camera::Change& c) {
    c = camera::Change{};
    float* nums[3] = {&c.distance, &c.side, &c.height};
    int n = 0;
    size_t at = 0;
    while (at <= line.size()) {
        const size_t comma = line.find(L',', at);
        const std::wstring part = Trim(line.substr(at, comma == std::wstring::npos ? std::wstring::npos : comma - at));
        if (!_wcsicmp(part.c_str(), kLikeRunningWord)) {
            if (situation == camera::Walking) c.likeRunning = true;
            else LOG("settings: [%ls] \"%ls\" is for [Walking] only; ignored", camera::SituationName(situation), kLikeRunningWord);
        } else if (!part.empty()) {
            wchar_t* end = nullptr;
            const float v = std::wcstof(part.c_str(), &end);
            if (end == part.c_str() || n >= 3) return false;
            *nums[n++] = v;
        }
        if (comma == std::wstring::npos) break;
        at = comma + 1;
    }
    return true;
}

// key=value lines of one section of the file (comments and blank lines left out).
std::vector<std::pair<std::wstring, std::wstring>> FileLines(const std::wstring& path, const wchar_t* section) {
    std::vector<wchar_t> buf(32768);
    const DWORD n = GetPrivateProfileSectionW(section, buf.data(), static_cast<DWORD>(buf.size()), path.c_str());
    std::vector<std::pair<std::wstring, std::wstring>> out;
    for (DWORD i = 0; i < n;) {
        const std::wstring line = buf.data() + i;
        i += static_cast<DWORD>(line.size()) + 1;
        const std::wstring t = Trim(line);
        if (t.empty() || t[0] == L';' || t[0] == L'#') continue;
        const size_t eq = t.find(L'=');
        if (eq != std::wstring::npos) out.push_back({Trim(t.substr(0, eq)), Trim(t.substr(eq + 1))});
    }
    return out;
}

bool HasSection(const std::wstring& path, const wchar_t* section) {
    std::vector<wchar_t> buf(32768);
    const DWORD n = GetPrivateProfileSectionNamesW(buf.data(), static_cast<DWORD>(buf.size()), path.c_str());
    for (DWORD i = 0; i < n;) {
        const std::wstring name = buf.data() + i;
        i += static_cast<DWORD>(name.size()) + 1;
        if (!_wcsicmp(Trim(name).c_str(), section)) return true;
    }
    return false;
}

// The situation sections ([Walking]...): each line changes the preset of the same name in that situation.
void LoadSituations(const std::wstring& path, std::vector<Preset>& presets) {
    for (int s = 0; s < camera::kSituations; ++s) {
        const wchar_t* section = camera::SituationName(s);
        for (const auto& [name, value] : FileLines(path, section)) {
            Preset* p = nullptr;
            for (Preset& q : presets)
                if (!_wcsicmp(q.name.c_str(), name.c_str())) p = &q;
            if (!p) {
                LOG("settings: [%ls] %ls: no preset of that name in [Presets]; ignored", section, name.c_str());
                continue;
            }
            if (!ParseChange(s, value, p->look.situation[s]))
                LOG("settings: [%ls] '%ls=%ls' is not Distance, Side, Height%ls; ignored", section, name.c_str(), value.c_str(),
                    s == camera::Walking ? L"[, like running]" : L"");
        }
    }
}

std::vector<Preset> LoadPresets(const std::wstring& path) {
    std::vector<wchar_t> buf(32768);
    const DWORD n = GetPrivateProfileSectionW(L"Presets", buf.data(), static_cast<DWORD>(buf.size()), path.c_str());
    std::vector<Preset> out;
    for (DWORD i = 0; i < n;) {
        const std::wstring line = buf.data() + i;
        i += static_cast<DWORD>(line.size()) + 1;
        const std::wstring t = Trim(line);
        if (t.empty() || t[0] == L';' || t[0] == L'#') continue;
        const size_t eq = t.find(L'=');
        if (eq == std::wstring::npos) continue;
        Preset p;
        if (ParsePreset(Trim(t.substr(0, eq)), Trim(t.substr(eq + 1)), p)) out.push_back(p);
        else LOG("settings: [Presets] '%ls' is not Distance, Side, Height[, vanilla][, hotkey]; skipped", t.c_str());
    }
    return out;
}

}  // namespace

namespace settings {

std::string KeyName(int vk) {
    if (!vk) return "None";
    if ((vk >= 'A' && vk <= 'Z') || (vk >= '0' && vk <= '9')) return std::string(1, static_cast<char>(vk));
    if (vk >= VK_F1 && vk <= VK_F24) return "F" + std::to_string(vk - VK_F1 + 1);
    if (vk >= VK_NUMPAD0 && vk <= VK_NUMPAD9) return "Num" + std::to_string(vk - VK_NUMPAD0);
    for (const NamedKey& k : kNamedKeys)
        if (k.vk == vk) return Utf8(k.name);
    char hex[8];
    std::snprintf(hex, sizeof hex, "0x%02X", vk);
    return hex;
}

Settings Load(const std::wstring& path) {
    // First start: the default file, UTF-16 with a BOM (CREATE_NEW never replaces a file the player has).
    HANDLE f = CreateFileW(path.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (f != INVALID_HANDLE_VALUE) {
        DWORD n = 0;
        const unsigned short bom = 0xFEFF;
        WriteFile(f, &bom, 2, &n, nullptr);
        WriteFile(f, kDefaultIni, static_cast<DWORD>(wcslen(kDefaultIni) * sizeof(wchar_t)), &n, nullptr);
        CloseHandle(f);
        LOG("settings: wrote a new ThirdPersonCameraEditor.ini with the defaults");
    } else {
        // An older file: add the settings it lacks, with their defaults.
        for (const Setting& s : kSettings)
            if (Raw(path, s.section, s.key) == kMissing) {
                WritePrivateProfileStringW(s.section, s.key, DefaultValue(s.section, s.key).c_str(), path.c_str());
                LOG("settings: added [%ls] %ls", s.section, s.key);
            }
    }
    Settings c;
    for (const Setting& s : kSettings) {
        if (s.kind == Kind::Text) {
            const std::wstring raw = Raw(path, s.section, s.key);
            if (!_wcsicmp(s.key, L"NewPresetName")) c.newPresetName = raw == kMissing ? L"" : raw;
            continue;
        }
        const double v = Value(path, s);
        if (!_wcsicmp(s.key, L"Enabled")) c.enabled = v != 0;
        else if (!_wcsicmp(s.key, L"Preset")) c.preset = static_cast<int>(v);
        else if (!_wcsicmp(s.key, L"NextPresetKey")) c.nextKey = static_cast<int>(v);
        else if (!_wcsicmp(s.key, L"ShowName")) c.showName = v != 0;
        else if (!_wcsicmp(s.key, L"NameSeconds")) c.nameSeconds = static_cast<float>(v);
        else if (!_wcsicmp(s.key, L"FieldOfView")) c.fieldOfView = v > 0 && v < kMinFieldOfView ? kMinFieldOfView : static_cast<float>(v);
    }
    // Developer only (never written, not in the Mod Menu): [Advanced] SearchEverySeconds = search memory again this
    // often while a look is on. Off by default: the game makes no new camera objects while playing (tested 0.1.1).
    const std::wstring every = Raw(path, L"Advanced", L"SearchEverySeconds");
    if (every != kMissing) {
        const float v = std::wcstof(every.c_str(), nullptr);
        c.searchEvery = v > 0 && v <= kMaxSearchEverySeconds ? v : 0;
        LOG("settings: [Advanced] SearchEverySeconds=%.0f (developer setting)", c.searchEvery);
    }
    c.presets = LoadPresets(path);
    if (c.presets.empty()) {
        // No presets at all (section removed or emptied): the default lines.
        for (const auto& [k, v] : DefaultLines(L"Presets")) WritePrivateProfileStringW(L"Presets", k.c_str(), v.c_str(), path.c_str());
        c.presets = LoadPresets(path);
        LOG("settings: [Presets] was empty; wrote the default presets");
    }
    // A situation section the file does not have at all (an ini from before per-situation settings) gets its
    // default lines; an existing one is the player's, even if empty.
    for (int s = 0; s < camera::kSituations; ++s) {
        const wchar_t* section = camera::SituationName(s);
        if (HasSection(path, section)) continue;
        const auto lines = DefaultLines(section);
        for (const auto& [k, v] : lines) WritePrivateProfileStringW(section, k.c_str(), v.c_str(), path.c_str());
        if (!lines.empty()) LOG("settings: added [%ls] with its default lines", section);
    }
    LoadSituations(path, c.presets);
    return c;
}

std::vector<std::pair<std::wstring, std::wstring>> SectionLines(const std::wstring& path, const wchar_t* section) {
    return FileLines(path, section);
}

bool IsPresetLine(const std::wstring& line) {
    Preset p;
    return ParsePreset(L"", line, p);
}

bool IsChangeLine(int situation, const std::wstring& line) {
    camera::Change c;
    return ParseChange(situation, line, c);
}

const wchar_t* NoChangeLine() { return kNoChangeLine; }

int MaxPresets() { return kMaxPresets; }

void SaveNewPresetName(const std::wstring& path, const std::wstring& name) {
    WritePrivateProfileStringW(L"General", L"NewPresetName", name.c_str(), path.c_str());
}

std::wstring Trim(const std::wstring& s) { return ::Trim(s); }

void SavePreset(const std::wstring& path, int preset) {
    WritePrivateProfileStringW(L"General", L"Preset", std::to_wstring(preset).c_str(), path.c_str());
}

const std::vector<ModMenuSetting>& Describe() {
    static std::deque<std::string> strings;  // the UTF-8 copies the list points into (a deque never moves them)
    static const std::vector<ModMenuSetting> list = [] {
        std::vector<ModMenuSetting> out;
        auto keep = [](const std::wstring& w) {
            strings.push_back(Utf8(w));
            return strings.back().c_str();
        };
        for (const Setting& s : kSettings) {
            ModMenuSetting m{};
            m.section = keep(s.section);
            m.key = keep(s.key);
            m.type = s.kind == Kind::Bool    ? MODMENU_BOOL
                     : s.kind == Kind::Float ? MODMENU_NUMBER
                     : s.kind == Kind::Int   ? MODMENU_WHOLE
                     : s.kind == Kind::Text  ? MODMENU_TEXT
                                             : MODMENU_KEY;
            m.min = s.lo;
            m.max = s.hi;
            m.defaultValue = keep(DefaultValue(s.section, s.key));
            out.push_back(m);
        }
        // The default [Presets] lines, so "Restore defaults" can put them back.
        const auto presets = DefaultLines(L"Presets");
        for (const auto& [k, v] : presets) {
            const char* section = keep(L"Presets");
            const char* line = keep(v);
            out.push_back(ModMenuSetting{section, keep(k), MODMENU_ROW, 0, 0, line});
        }
        // Each situation's line for every default preset: its default line, else "no change".
        for (int s = 0; s < camera::kSituations; ++s) {
            const wchar_t* section = camera::SituationName(s);
            const auto lines = DefaultLines(section);
            for (const auto& [name, unused] : presets) {
                std::wstring line = kNoChangeLine;
                for (const auto& [k, v] : lines)
                    if (!_wcsicmp(k.c_str(), name.c_str())) line = v;
                out.push_back(ModMenuSetting{keep(section), keep(name), MODMENU_ROW, 0, 0, keep(line)});
            }
        }
        return out;
    }();
    return list;
}

}  // namespace settings
