#include "presetfiles.h"

#include <windows.h>

#include <algorithm>
#include <cwchar>
#include <cwctype>
#include <map>
#include <set>

#include "camera.h"
#include "log.h"
#include "settings.h"

namespace {

// ---- Names and texts (the file's own comments are the instructions a player gets with a shared preset) ----
constexpr wchar_t kFolderName[] = L"ThirdPersonCameraEditor\\Presets";      // under plugins
constexpr wchar_t kKnownFileName[] = L"ThirdPersonCameraEditor\\PresetFiles.txt";
constexpr wchar_t kFileSection[] = L"Preset";                  // [Preset] in a preset file
constexpr wchar_t kMainKey[] = L"Camera";                      // its line for the preset's own numbers
constexpr wchar_t kExtension[] = L".ini";
constexpr wchar_t kTempExtension[] = L".tmp";
constexpr wchar_t kBadNameChars[] = L"\\/:*?\"<>|";             // not allowed in a Windows file name
constexpr size_t kMaxFileBytes = 64 * 1024;                    // a preset file is under 2 KB; bigger = not one
constexpr size_t kMaxNameLength = 80;
constexpr wchar_t kFileHeader[] =
    L"; Third Person Camera Editor preset (Assassin's Creed Odyssey). The file name is the preset's name.\r\n"
    L"; To use it: put this file in the game's plugins\\ThirdPersonCameraEditor\\Presets\\ folder (the game may be running).\r\n"
    L"; It shows up in the preset list (Mod Menu: Camera > Preset in use).\r\n"
    L";\r\n"
    L"; Camera=Distance, Side, Height[, vanilla][, hotkey]\r\n"
    L";   Distance: times the normal distance. Side, Height: metres. vanilla: start from the original game's camera.\r\n"
    L";   hotkey: the Next preset key (F4) switches to it.\r\n"
    L"; The other lines change the camera in one situation, ADDED to the Camera line (0, 0, 0 = no change).\r\n"
    L";   Horse = riding, Boat = steering the small boat, Aiming = aiming a bow, Arrow = the Hunter arrow.\r\n"
    L"; Walking may end with \"like running\": walk with the running camera.\r\n";
constexpr wchar_t kKnownFileHeader[] =
    L"; Third Person Camera Editor: the presets that had a file in ThirdPersonCameraEditor\\Presets (written by the mod; do not edit).\r\n"
    L"; It tells a preset whose file you deleted (removed) from a preset you added to ThirdPersonCameraEditor.ini by hand (gets a file).\r\n";

// One preset as text: its [Presets] line and one line per situation (no line = NoChangeLine()).
struct Text {
    std::wstring main;
    std::wstring situation[camera::kSituations];
};

struct Stamp {
    ULONGLONG time = 0, size = 0;
    bool operator==(const Stamp&) const = default;
};

// What this module last saw of one preset's file.
struct Known {
    bool seen = false;    // false = the file had existed (PresetFiles.txt), its state is not known yet: it wins
    Stamp stamp;          // the file as last read or written
    Text text;            // its contents then
    bool broken = false;  // the file is not a valid preset: left alone (never written over) until it changes
};

struct FileEntry {
    std::wstring name;  // the preset name (file name without .ini)
    Stamp stamp;
};

std::wstring g_ini, g_dir, g_knownPath, g_pluginDir;
std::map<std::wstring, Known> g_known;    // key: Lower(name)
std::set<std::wstring> g_unusableNames;   // presets whose name can't be a file name (logged once)

std::wstring Lower(const std::wstring& s) {
    std::wstring out = s;
    for (wchar_t& c : out) c = static_cast<wchar_t>(towlower(c));
    return out;
}

bool Same(const std::wstring& a, const std::wstring& b) { return _wcsicmp(a.c_str(), b.c_str()) == 0; }

// A line in a canonical form, so "0,0,0" and "0, 0, 0.000" count as the same: numbers in order, then the words
// (lower case, sorted).
std::wstring Canon(const std::wstring& line) {
    std::wstring nums, words;
    std::vector<std::wstring> w;
    size_t at = 0;
    while (at <= line.size()) {
        const size_t comma = line.find(L',', at);
        const std::wstring part = settings::Trim(line.substr(at, comma == std::wstring::npos ? std::wstring::npos : comma - at));
        if (!part.empty()) {
            wchar_t* end = nullptr;
            const float v = std::wcstof(part.c_str(), &end);
            if (end && *end == 0) {
                wchar_t buf[32];
                swprintf(buf, 32, L"%.6g,", v == 0 ? 0.0f : v);
                nums += buf;
            } else {
                w.push_back(Lower(part));
            }
        }
        if (comma == std::wstring::npos) break;
        at = comma + 1;
    }
    std::sort(w.begin(), w.end());
    for (const auto& x : w) words += x + L",";
    return nums + L"|" + words;
}

bool SameText(const Text& a, const Text& b) {
    if (Canon(a.main) != Canon(b.main)) return false;
    for (int s = 0; s < camera::kSituations; ++s)
        if (Canon(a.situation[s]) != Canon(b.situation[s])) return false;
    return true;
}

bool UsableAsPresetName(const std::wstring& name) {
    if (name.empty() || name.size() > kMaxNameLength || settings::Trim(name) != name) return false;
    if (name[0] == L';' || name[0] == L'#' || name[0] == L'[') return false;
    return name.find(L'=') == std::wstring::npos && name.find(L']') == std::wstring::npos;
}

bool UsableAsFileName(const std::wstring& name) {
    if (!UsableAsPresetName(name) || name.back() == L'.') return false;
    return name.find_first_of(kBadNameChars) == std::wstring::npos;
}

std::wstring FilePath(const std::wstring& name) { return g_dir + name + kExtension; }

Stamp StampOf(const WIN32_FILE_ATTRIBUTE_DATA& a) {
    return {(static_cast<ULONGLONG>(a.ftLastWriteTime.dwHighDateTime) << 32) | a.ftLastWriteTime.dwLowDateTime,
            (static_cast<ULONGLONG>(a.nFileSizeHigh) << 32) | a.nFileSizeLow};
}

// The *.ini files in the folder, by Lower(name).
std::map<std::wstring, FileEntry> ListFolder() {
    std::map<std::wstring, FileEntry> out;
    WIN32_FIND_DATAW fd;
    HANDLE h = FindFirstFileW((g_dir + L"*").c_str(), &fd);
    if (h == INVALID_HANDLE_VALUE) return out;
    const size_t ext = wcslen(kExtension);
    do {
        if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) continue;
        const std::wstring file = fd.cFileName;
        if (file.size() <= ext || !Same(file.substr(file.size() - ext), kExtension)) continue;
        FileEntry e;
        e.name = file.substr(0, file.size() - ext);
        WIN32_FILE_ATTRIBUTE_DATA a{};
        a.ftLastWriteTime = fd.ftLastWriteTime;
        a.nFileSizeHigh = fd.nFileSizeHigh;
        a.nFileSizeLow = fd.nFileSizeLow;
        e.stamp = StampOf(a);
        out[Lower(e.name)] = e;
    } while (FindNextFileW(h, &fd));
    FindClose(h);
    return out;
}

// A file's text, whatever it was saved as: UTF-16 (with BOM), UTF-8 (with or without BOM), else the Windows code page.
bool ReadText(const std::wstring& path, std::wstring& out) {
    HANDLE f = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING, 0, nullptr);
    if (f == INVALID_HANDLE_VALUE) return false;
    LARGE_INTEGER size{};
    GetFileSizeEx(f, &size);
    if (size.QuadPart > static_cast<LONGLONG>(kMaxFileBytes)) {
        CloseHandle(f);
        return false;
    }
    std::string bytes(static_cast<size_t>(size.QuadPart), '\0');
    DWORD got = 0;
    const BOOL ok = bytes.empty() || ReadFile(f, bytes.data(), static_cast<DWORD>(bytes.size()), &got, nullptr);
    CloseHandle(f);
    if (!ok) return false;
    bytes.resize(got);
    if (bytes.size() >= 2 && static_cast<unsigned char>(bytes[0]) == 0xFF && static_cast<unsigned char>(bytes[1]) == 0xFE) {
        out.assign(reinterpret_cast<const wchar_t*>(bytes.data() + 2), (bytes.size() - 2) / 2);
        return true;
    }
    size_t skip = 0;
    if (bytes.size() >= 3 && bytes.compare(0, 3, "\xEF\xBB\xBF") == 0) skip = 3;
    const char* p = bytes.data() + skip;
    const int n = static_cast<int>(bytes.size() - skip);
    UINT cp = CP_UTF8;
    int len = n ? MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, p, n, nullptr, 0) : 0;
    if (n && len == 0) {
        cp = CP_ACP;
        len = MultiByteToWideChar(CP_ACP, 0, p, n, nullptr, 0);
    }
    out.assign(static_cast<size_t>(len), L'\0');
    if (len) MultiByteToWideChar(cp, cp == CP_UTF8 ? MB_ERR_INVALID_CHARS : 0, p, n, out.data(), len);
    return true;
}

// Reads a preset file into t. False (with the reason) = not a preset file.
bool ReadPresetFile(const std::wstring& name, Text& t, std::wstring& why) {
    std::wstring text;
    if (!ReadText(FilePath(name), text)) {
        why = L"could not be read (or is over 64 KB)";
        return false;
    }
    t = Text{};
    for (auto& s : t.situation) s = settings::NoChangeLine();
    bool inSection = false, hasMain = false;
    for (size_t at = 0; at < text.size();) {
        size_t end = text.find(L'\n', at);
        if (end == std::wstring::npos) end = text.size();
        const std::wstring line = settings::Trim(text.substr(at, end - at));
        at = end + 1;
        if (line.empty() || line[0] == L';' || line[0] == L'#') continue;
        if (line[0] == L'[') {
            const size_t close = line.find(L']');
            inSection = close != std::wstring::npos && Same(settings::Trim(line.substr(1, close - 1)), kFileSection);
            continue;
        }
        const size_t eq = line.find(L'=');
        if (!inSection || eq == std::wstring::npos) continue;
        const std::wstring key = settings::Trim(line.substr(0, eq)), value = settings::Trim(line.substr(eq + 1));
        if (Same(key, kMainKey)) {
            if (!settings::IsPresetLine(value)) {
                why = L"its Camera line is not Distance, Side, Height[, vanilla][, hotkey]";
                return false;
            }
            t.main = value;
            hasMain = true;
            continue;
        }
        for (int s = 0; s < camera::kSituations; ++s)
            if (Same(key, camera::SituationName(s))) {
                if (!settings::IsChangeLine(s, value)) {
                    why = std::wstring(L"its ") + camera::SituationName(s) + L" line is not Distance, Side, Height";
                    return false;
                }
                t.situation[s] = value;
            }
    }
    if (!hasMain) {
        why = std::wstring(L"it has no [") + kFileSection + L"] " + kMainKey + L"= line";
        return false;
    }
    return true;
}

bool StampNow(const std::wstring& path, Stamp& st) {
    WIN32_FILE_ATTRIBUTE_DATA a{};
    if (!GetFileAttributesExW(path.c_str(), GetFileExInfoStandard, &a)) return false;
    st = StampOf(a);
    return true;
}

// Writes the whole file (UTF-16 with BOM) through a temporary file, so a reader never sees half of it.
bool WriteWhole(const std::wstring& path, const std::wstring& text) {
    const std::wstring tmp = path + kTempExtension;
    HANDLE f = CreateFileW(tmp.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (f == INVALID_HANDLE_VALUE) return false;
    DWORD n = 0;
    const unsigned short bom = 0xFEFF;
    BOOL ok = WriteFile(f, &bom, 2, &n, nullptr);
    ok = ok && WriteFile(f, text.data(), static_cast<DWORD>(text.size() * sizeof(wchar_t)), &n, nullptr);
    CloseHandle(f);
    if (ok && MoveFileExW(tmp.c_str(), path.c_str(), MOVEFILE_REPLACE_EXISTING)) return true;
    DeleteFileW(tmp.c_str());
    return false;
}

bool WritePresetFile(const std::wstring& name, const Text& t, Stamp& st) {
    std::wstring s = kFileHeader;
    s += L"\r\n[";
    s += kFileSection;
    s += L"]\r\n";
    s += std::wstring(kMainKey) + L"=" + t.main + L"\r\n";
    for (int i = 0; i < camera::kSituations; ++i) s += std::wstring(camera::SituationName(i)) + L"=" + t.situation[i] + L"\r\n";
    const std::wstring path = FilePath(name);
    return WriteWhole(path, s) && StampNow(path, st);
}

// The valid presets of the ini, in order.
std::vector<std::pair<std::wstring, Text>> ReadIni() {
    std::vector<std::pair<std::wstring, Text>> out;
    for (const auto& [name, line] : settings::SectionLines(g_ini, L"Presets")) {
        if (!settings::IsPresetLine(line)) continue;
        Text t;
        t.main = line;
        for (auto& s : t.situation) s = settings::NoChangeLine();
        out.push_back({name, t});
    }
    for (int s = 0; s < camera::kSituations; ++s)
        for (const auto& [name, line] : settings::SectionLines(g_ini, camera::SituationName(s)))
            for (auto& [n, t] : out)
                if (Same(n, name)) t.situation[s] = line;
    return out;
}

void WriteIniSituations(const std::wstring& name, const Text& t, const Text* before) {
    for (int s = 0; s < camera::kSituations; ++s) {
        if (before && Canon(before->situation[s]) == Canon(t.situation[s])) continue;
        // No line for "no change" on a new preset (the Mod Menu shows 0, 0, 0 for a missing line anyway).
        if (!before && Canon(t.situation[s]) == Canon(settings::NoChangeLine())) continue;
        WritePrivateProfileStringW(camera::SituationName(s), name.c_str(), t.situation[s].c_str(), g_ini.c_str());
    }
}

void RemoveFromIni(const std::wstring& name) {
    WritePrivateProfileStringW(L"Presets", name.c_str(), nullptr, g_ini.c_str());
    for (int s = 0; s < camera::kSituations; ++s) WritePrivateProfileStringW(camera::SituationName(s), name.c_str(), nullptr, g_ini.c_str());
}

// Renames a [Presets] line where it stands (so the list keeps its order and "Preset in use" its number).
void RenameInIni(const std::wstring& from, const std::wstring& to, const Text& t) {
    std::vector<wchar_t> buf(32768);
    const DWORD n = GetPrivateProfileSectionW(L"Presets", buf.data(), static_cast<DWORD>(buf.size()), g_ini.c_str());
    std::wstring out;
    for (DWORD i = 0; i < n;) {
        std::wstring line = buf.data() + i;
        i += static_cast<DWORD>(line.size()) + 1;
        const size_t eq = line.find(L'=');
        const std::wstring t0 = settings::Trim(line);
        if (eq != std::wstring::npos && !t0.empty() && t0[0] != L';' && t0[0] != L'#' && Same(settings::Trim(line.substr(0, eq)), from))
            line = to + L"=" + t.main;
        out += line;
        out += L'\0';
    }
    out += L'\0';
    WritePrivateProfileSectionW(L"Presets", out.c_str(), g_ini.c_str());
    for (int s = 0; s < camera::kSituations; ++s) WritePrivateProfileStringW(camera::SituationName(s), from.c_str(), nullptr, g_ini.c_str());
    WriteIniSituations(to, t, nullptr);
}

void SaveKnownList() {
    std::wstring s = kKnownFileHeader;
    for (const auto& [lower, k] : g_known) {
        (void)k;
        s += lower + L"\r\n";
    }
    WriteWhole(g_knownPath, s);
}

std::set<std::wstring> KnownNames() {
    std::set<std::wstring> out;
    for (const auto& [lower, k] : g_known) out.insert(lower);
    return out;
}

}  // namespace

namespace presetfiles {

const std::wstring& Folder() { return g_dir; }

bool UsableName(const std::wstring& name) { return UsableAsFileName(name); }

bool CopyInIni(const std::wstring& from, const std::wstring& to) {
    for (const auto& [name, t] : ReadIni()) {
        if (!Same(name, from)) continue;
        WritePrivateProfileStringW(L"Presets", to.c_str(), t.main.c_str(), g_ini.c_str());
        WriteIniSituations(to, t, nullptr);
        LOG("presets: '%ls' saved as a new preset '%ls'", from.c_str(), to.c_str());
        return true;
    }
    return false;
}

bool Remove(const std::wstring& name) {
    RemoveFromIni(name);
    g_known.erase(Lower(name));
    SaveKnownList();
    const std::wstring path = FilePath(name);
    const bool deleted = DeleteFileW(path.c_str()) != 0;
    const DWORD err = deleted ? 0 : GetLastError();
    const bool ok = deleted || err == ERROR_FILE_NOT_FOUND;
    if (ok) LOG("presets: '%ls' deleted (Mod Menu), with its file", name.c_str());
    else LOG("presets: '%ls' removed from the list, but %ls could not be deleted (error %lu)", name.c_str(), path.c_str(), err);
    return ok;
}

void Init(const std::wstring& pluginDir, const std::wstring& ini) {
    g_pluginDir = pluginDir;
    g_ini = ini;
    g_dir = pluginDir + kFolderName + L"\\";
    g_knownPath = pluginDir + kKnownFileName;
    g_known.clear();
    const DWORD attr = GetFileAttributesW(g_dir.c_str());
    if (attr == INVALID_FILE_ATTRIBUTES || !(attr & FILE_ATTRIBUTE_DIRECTORY)) {
        // First start with preset files (or the folder was deleted): make it; the first Sync fills it from the ini.
        CreateDirectoryW((pluginDir + L"ThirdPersonCameraEditor").c_str(), nullptr);
        CreateDirectoryW(g_dir.c_str(), nullptr);
        LOG("presets: made %ls; every preset gets its file there", g_dir.c_str());
        return;
    }
    // The presets that had a file last time: one missing now was deleted by the player.
    std::wstring text;
    if (!ReadText(g_knownPath, text)) return;
    for (size_t at = 0; at < text.size();) {
        size_t end = text.find(L'\n', at);
        if (end == std::wstring::npos) end = text.size();
        const std::wstring line = settings::Trim(text.substr(at, end - at));
        at = end + 1;
        if (!line.empty() && line[0] != L';') g_known[Lower(line)] = Known{};
    }
}

bool FolderChanged() {
    const auto files = ListFolder();
    for (const auto& [lower, f] : files) {
        const auto k = g_known.find(lower);
        if (k == g_known.end() || !k->second.seen || !(k->second.stamp == f.stamp)) return true;
    }
    for (const auto& [lower, k] : g_known)
        if (k.seen && !files.count(lower)) return true;
    return false;
}

Result Sync(bool menuOpen) {
    Result r;
    const std::set<std::wstring> knownBefore = KnownNames();
    const auto files = ListFolder();
    const auto ini = ReadIni();
    auto iniIndex = [&](const std::wstring& name) -> int {
        for (size_t i = 0; i < ini.size(); ++i)
            if (Same(ini[i].first, name)) return static_cast<int>(i);
        return -1;
    };

    // 1. Files new or changed on disk: they win (unless the Mod Menu is open; then they wait).
    struct Incoming {
        std::wstring name;
        Stamp stamp;
        Text text;
    };
    std::vector<Incoming> fresh;
    for (const auto& [lower, f] : files) {
        const auto k = g_known.find(lower);
        if (k != g_known.end() && k->second.seen && k->second.stamp == f.stamp) continue;
        if (menuOpen) continue;
        if (!UsableAsPresetName(f.name)) {
            if (k == g_known.end() || !(k->second.stamp == f.stamp)) LOG("presets: '%ls%ls': the file name can't be a preset name (no = ; [ ]); skipped", f.name.c_str(), kExtension);
            Known& kk = g_known[lower];
            kk = Known{true, f.stamp, {}, true};
            continue;
        }
        Incoming in{f.name, f.stamp, {}};
        std::wstring why;
        if (!ReadPresetFile(f.name, in.text, why)) {
            LOG("presets: %ls%ls is not a preset file: %ls; left as it is", f.name.c_str(), kExtension, why.c_str());
            const int at = iniIndex(f.name);
            g_known[lower] = Known{true, f.stamp, at >= 0 ? ini[at].second : Text{}, true};
            continue;
        }
        fresh.push_back(in);
    }

    // 2. Presets whose file was there before and is gone: deleted, or renamed.
    std::vector<std::wstring> gone;
    if (!menuOpen)
        for (const auto& [name, t] : ini)
            if (!files.count(Lower(name)) && g_known.count(Lower(name))) gone.push_back(name);

    // 3. Renames: a deleted preset whose contents are exactly those of one new file (not a preset yet), and that file
    // matches no other deleted preset (two deleted presets with the same numbers: no way to tell, so delete + add).
    std::set<std::wstring> renamedTo;  // Lower(new name)
    auto matchesOfFile = [&](const Incoming& in) {
        int n = 0;
        for (const std::wstring& g : gone) n += SameText(in.text, ini[iniIndex(g)].second) ? 1 : 0;
        return n;
    };
    for (const std::wstring& old : gone) {
        const Text& was = ini[iniIndex(old)].second;
        const Incoming* match = nullptr;
        int matches = 0;
        for (const Incoming& in : fresh)
            if (iniIndex(in.name) < 0 && !renamedTo.count(Lower(in.name)) && SameText(in.text, was)) match = &in, ++matches;
        if (matches == 1 && matchesOfFile(*match) == 1) {
            RenameInIni(old, match->name, match->text);
            LOG("presets: '%ls' renamed to '%ls' (its file was renamed)", old.c_str(), match->name.c_str());
            g_known.erase(Lower(old));
            g_known[Lower(match->name)] = Known{true, match->stamp, match->text, false};
            renamedTo.insert(Lower(match->name));
            r.renamed.push_back({old, match->name});
        } else {
            RemoveFromIni(old);
            LOG("presets: '%ls' removed (its file %ls%ls was deleted)", old.c_str(), old.c_str(), kExtension);
            g_known.erase(Lower(old));
        }
        r.iniChanged = true;
    }

    // 4. The other new or changed files: add the preset, or replace the ini's lines with the file's.
    for (const Incoming& in : fresh) {
        if (renamedTo.count(Lower(in.name))) continue;
        const int at = iniIndex(in.name);
        if (at < 0) {
            WritePrivateProfileStringW(L"Presets", in.name.c_str(), in.text.main.c_str(), g_ini.c_str());
            WriteIniSituations(in.name, in.text, nullptr);
            LOG("presets: '%ls' added from its file", in.name.c_str());
            r.iniChanged = true;
        } else if (!SameText(in.text, ini[at].second)) {
            const std::wstring& key = ini[at].first;  // the ini's spelling of the name
            WritePrivateProfileStringW(L"Presets", key.c_str(), in.text.main.c_str(), g_ini.c_str());
            WriteIniSituations(key, in.text, &ini[at].second);
            LOG("presets: '%ls' changed from its file", key.c_str());
            r.iniChanged = true;
        }
        g_known[Lower(in.name)] = Known{true, in.stamp, in.text, false};
    }

    // 5. The ini wins for the rest: write the file of a preset changed in the Mod Menu, or of one that never had one.
    const auto now = r.iniChanged ? ReadIni() : ini;
    const auto filesNow = r.iniChanged ? ListFolder() : files;
    for (const auto& [name, t] : now) {
        const std::wstring lower = Lower(name);
        auto k = g_known.find(lower);
        const auto f = filesNow.find(lower);
        bool write = false;
        if (f == filesNow.end()) {
            write = k == g_known.end();  // known but missing: deleted, handled above (or waits for the menu to close)
        } else if (k != g_known.end() && k->second.seen) {
            write = !k->second.broken && k->second.stamp == f->second.stamp && !SameText(k->second.text, t);
        }
        if (!write) continue;
        if (!UsableAsFileName(name)) {
            if (g_unusableNames.insert(lower).second) LOG("presets: '%ls' can't be a file name (no \\ / : * ? \" < > |); it stays in ThirdPersonCameraEditor.ini only", name.c_str());
            continue;
        }
        Known kn{true, {}, t, false};
        if (WritePresetFile(name, t, kn.stamp)) {
            LOG("presets: wrote %ls%ls", name.c_str(), kExtension);
            g_known[lower] = kn;
        } else {
            LOG("presets: could not write %ls (error %lu)", FilePath(name).c_str(), GetLastError());
        }
    }

    // Forget files that are gone and whose preset is gone too (e.g. a broken file the player deleted).
    for (auto it = g_known.begin(); it != g_known.end();) {
        const bool inIni = std::any_of(now.begin(), now.end(), [&](const auto& p) { return Lower(p.first) == it->first; });
        if (!filesNow.count(it->first) && !inIni && !menuOpen) it = g_known.erase(it);
        else ++it;
    }
    if (KnownNames() != knownBefore) SaveKnownList();
    return r;
}

}  // namespace presetfiles
