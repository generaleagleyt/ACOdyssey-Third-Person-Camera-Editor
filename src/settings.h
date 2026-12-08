#pragma once
// ThirdPersonCameraEditor.ini: the settings and the presets. The default file is the text kDefaultIni in settings.cpp; it is the
// one place defaults are written down (the reader and the ACO Mod Menu both take them from it).
#include <string>
#include <vector>

#include "ModMenuAPI.h"
#include "camera.h"

struct Preset {
    std::wstring name;    // the ini key, shown on screen
    camera::Look look;
    bool hotkey = false;  // the hotkey switches to it
};

struct Settings {
    bool enabled = true;
    int preset = 1;           // 1 = the first line of [Presets]
    int nextKey = 0;          // virtual-key code; 0 = none
    bool showName = true;
    float nameSeconds = 2.0f;
    float fieldOfView = 1.45f;  // the game's FOVScale while the mod runs (1.45 = 145 %); 0 = the game's own setting
    float searchEvery = 0;  // seconds; 0 = only after loading screens
    std::wstring newPresetName;  // typed in the Mod Menu, for its "Save as a new preset" button
    std::vector<Preset> presets;
};

namespace settings {

// Writes the default file if there is none, adds settings an older file lacks (never changes the player's values),
// then reads everything. A missing or empty [Presets] gets the default lines; so does a situation section ([Walking]...)
// the file lacks entirely. Situation lines go into each preset's look.situation[] by the preset's name.
Settings Load(const std::wstring& path);
// Stores which preset is in use (after the hotkey).
void SavePreset(const std::wstring& path, int preset);
// For the ACO Mod Menu: every setting with its type, range and default, plus the default [Presets] lines and each
// situation's line for every default preset (so "Restore defaults on this page" puts them back).
const std::vector<ModMenuSetting>& Describe();
std::string KeyName(int vk);

// For the preset files (presetfiles.cpp), so both read lines the same way:
// key=value lines of one ini section, comments and blank lines left out.
std::vector<std::pair<std::wstring, std::wstring>> SectionLines(const std::wstring& path, const wchar_t* section);
// "Distance, Side, Height[, vanilla][, hotkey]" is a valid [Presets] line.
bool IsPresetLine(const std::wstring& line);
// "Distance, Side, Height[, like running]" is a valid line for that situation section.
bool IsChangeLine(int situation, const std::wstring& line);
// A situation line that changes nothing ("0, 0, 0").
const wchar_t* NoChangeLine();
// The most presets the Mod Menu's "Preset in use" can pick.
int MaxPresets();
// Writes [General] NewPresetName (emptied after "Save as a new preset").
void SaveNewPresetName(const std::wstring& path, const std::wstring& name);
std::wstring Trim(const std::wstring& s);

}  // namespace settings
