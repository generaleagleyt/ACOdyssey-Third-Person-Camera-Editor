/*
 * ACO Mod Menu - plugin interface, API version 1.
 *
 * You do NOT need this file to put your mod in the Mod Menu: a menu file in plugins\ModMenu\ is enough
 * (see "Adding your mod.txt"). This header is for mods with their own .asi/.dll that want more:
 *
 *   1. Changes take effect at once: the menu tells your plugin which setting it just wrote.
 *   2. One place for types, ranges and defaults: your plugin hands them over, so the menu file only
 *      needs pages and texts (and can't disagree with your code).
 *   3. Knowing when the menu is open (to ignore your own hotkeys while the player types in it).
 *
 * Name your plugin in the menu file ([Mod] Plugin=MyMod.asi). The Mod Menu looks the functions below up
 * by name with GetProcAddress, so every one of them is optional and there is nothing to link against.
 * Plain C: usable from C, C++ or anything that can export a C function.
 */
#ifndef MODMENU_API_H
#define MODMENU_API_H

#ifdef __cplusplus
extern "C" {
#endif

#define MODMENU_API_VERSION 1

/* Setting types (ModMenuSetting.type), and how each is written in your ini. */
enum {
    MODMENU_BOOL = 1,   /* 1 or 0                                     -> a checkbox */
    MODMENU_NUMBER = 2, /* a decimal number, e.g. 0.5                 -> a drag box, kept within min..max */
    MODMENU_WHOLE = 3,  /* a whole number, e.g. 12                    -> a drag box, kept within min..max */
    MODMENU_COLOR = 4,  /* RRGGBB in hex, e.g. C9A55A                 -> a colour picker */
    MODMENU_KEY = 5,    /* a key name: A-Z, 0-9, F1-F24, Num0-Num9, Up, Down, Left, Right, Insert, Delete, Home,
                           End, PageUp, PageDown, Tab, Enter, Backspace, Space, Shift, Ctrl, Alt, Mouse4,
                           Mouse5, or 0x<hex code>                    -> a "press a key" button */
    MODMENU_PAD = 7,    /* a gamepad button: A, B, X, Y, LB, RB, LT, RT, Back, Start, LS, RS, DpadUp, DpadDown,
                           DpadLeft, DpadRight, or None               -> a "press a pad button" button */
    MODMENU_TEXT = 8,   /* a line of text, e.g. Low shoulder          -> a text box. Saved when the player presses
                           Enter or clicks elsewhere; = [ ] ; and control characters are left out, and it is cut
                           at MaxLength (menu file; 60 if not given). min/max are ignored. */
    MODMENU_ROW = 6     /* not a setting: the default line of one row of a [Table] (key = the row's name,
                           defaultValue = the text after "="). List every default row of a table: "Restore
                           defaults" then also removes rows that are not in the list (when the table has
                           a column with Empty=). min/max are ignored. */
};

typedef struct ModMenuSetting {
    const char* section;       /* the [Section] in your ini (UTF-8) */
    const char* key;           /* the Key= in that section (UTF-8) */
    int type;                  /* MODMENU_* */
    double min, max;           /* allowed values for MODMENU_NUMBER / MODMENU_WHOLE; ignored for the others */
    const char* defaultValue;  /* written as in the ini ("1", "0.5", "C9A55A", "F8"); NULL = no default */
} ModMenuSetting;

/* ---- Functions YOUR plugin may export (all optional) -------------------------------------------------
 *
 * The version shown in the menu's title. NULL or not exported = [Mod] Version= from the menu file.
 *   __declspec(dllexport) const char* ModMenu_ModVersion(void);
 *
 * Types, ranges and defaults of your settings. Return the count and point *out at an array that stays
 * valid while the game runs (a static array). Asked each time the menu opens. For a setting listed here,
 * these values win over Type/Min/Max/Default in the menu file.
 *   __declspec(dllexport) int ModMenu_GetSettings(const ModMenuSetting** out);
 *
 * Called right after the menu wrote a new value to your ini (section and key as in the ini; for a table
 * row, key is the row's name). Called on the game's render thread: do something quick, like setting a
 * flag, and re-read the value on your own thread. While a slider is dragged this comes a few times a
 * second. Exporting this also tells the menu that your changes take effect at once (no "restart" note).
 *   __declspec(dllexport) void ModMenu_SettingChanged(const char* section, const char* key);
 *
 * Called when the player clicks a [Button: Section/Key] of your menu file (after "Yes" if it has Confirm=).
 * Section and key are the button's names; they need not exist in your ini. Called on the render thread: keep
 * it short (writing an ini or a small file is fine). You may write up to messageSize-1 characters (UTF-8) to
 * `message`: the menu shows it next to the button for a few seconds ("Saved as Low shoulder"). Return 1 if it
 * worked, 0 if not (the message is then shown as a problem). Before the call the menu saves every change the
 * player made; after it, the menu reads your ini again, so lines your button added or removed show at once.
 *   __declspec(dllexport) int ModMenu_ButtonPressed(const char* section, const char* key, char* message, int messageSize);
 */
typedef const char* (*ModMenu_ModVersionFn)(void);
typedef int (*ModMenu_GetSettingsFn)(const ModMenuSetting** out);
typedef void (*ModMenu_SettingChangedFn)(const char* section, const char* key);
typedef int (*ModMenu_ButtonPressedFn)(const char* section, const char* key, char* message, int messageSize);

/* ---- Functions ModMenu.asi exports ------------------------------------------------------------------
 *
 *   int ModMenu_ApiVersion(void);   MODMENU_API_VERSION of the installed Mod Menu
 *   int ModMenu_IsOpen(void);       1 while the menu window is open (the player may be typing in it), during
 *                                   play as well as over a game menu: skip your hotkeys then
 *   void ModMenu_Refresh(const char* modName);
 *                                   you changed your own ini while the menu may be open (from any thread): the
 *                                   menu saves the player's pending changes and reads that mod's values again
 *                                   on its next frame. modName = [Mod] Name= of your menu file; NULL or "" = all
 */
typedef int (*ModMenu_ApiVersionFn)(void);
typedef int (*ModMenu_IsOpenFn)(void);
typedef void (*ModMenu_RefreshFn)(const char* modName);

#ifdef _WIN32
#ifndef MODMENU_NO_HELPERS
#include <windows.h>
/* 1 while the Mod Menu is open; 0 when it is closed or not installed. Cheap enough to call every frame. */
static inline int ModMenu_IsOpenNow(void) {
    static ModMenu_IsOpenFn fn = 0;
    static int looked = 0;
    if (!fn && looked < 600) {  /* keeps looking for ~600 calls in case ModMenu.asi loads after you */
        HMODULE m = GetModuleHandleW(L"ModMenu.asi");
        if (m) fn = (ModMenu_IsOpenFn)(void*)GetProcAddress(m, "ModMenu_IsOpen");
        ++looked;
    }
    return fn ? fn() : 0;
}
#endif
#endif

#ifdef __cplusplus
}
#endif

#endif /* MODMENU_API_H */
