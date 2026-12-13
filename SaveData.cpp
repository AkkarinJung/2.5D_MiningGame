// SaveData.cpp
// save\settings.json and records.json in the game's folder (the working folder that holds
// asset\ and cache\). Falls back to %LOCALAPPDATA%\Deepvein\ when the game folder is read-only,
// and the first time copies the saves over from there. The format is tiny and flat,
// so it is written and read by hand here instead of pulling in a JSON library.

#include "main.h"
#include "SaveData.h"
#include "FrameRate.h"
#include "Screen.h"
#include "renderer.h"           // OptionsMenu.h includes GameObject.h, which needs it
#include "OptionsMenu.h"
#include "MouseAim.h"
#include "input.h"
#include "VFX.h"
#include <shlobj.h>
#include <string>
#include <fstream>
#include <sstream>
#include <cstdlib>
#include <cstring>

#pragma comment(lib, "shell32.lib")
#pragma comment(lib, "ole32.lib")

namespace
{
    SaveData::SettingsData g_Settings;
    SaveData::RecordsData  g_Records;
    std::wstring g_Folder;
    char g_Status[160] = "not loaded yet";

    void SetStatus(const char* text)
    {
        strncpy_s(g_Status, text, _TRUNCATE);
        OutputDebugStringA("Deepvein save: ");
        OutputDebugStringA(text);
        OutputDebugStringA("\n");
    }

    const char* const kClassKey[kClassCount] = { "warrior", "miner", "mage", "rogue" };

    // The old place: %LOCALAPPDATA%\Deepvein (empty if Windows cannot say where that is)
    std::wstring SystemFolder()
    {
        std::wstring out;
        PWSTR path = nullptr;
        if (SUCCEEDED(SHGetKnownFolderPath(FOLDERID_LocalAppData, 0, nullptr, &path)))
            out = std::wstring(path) + L"\\Deepvein";
        CoTaskMemFree(path);                                // also on failure; fine with nullptr
        return out;
    }

    // Makes the folder (fine if it already exists), then tries a test file that deletes itself
    bool Writable(const std::wstring& folder)
    {
        CreateDirectoryW(folder.c_str(), nullptr);
        const std::wstring test = folder + L"\\.write_test";
        const HANDLE h = CreateFileW(test.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS,
                                     FILE_ATTRIBUTE_TEMPORARY | FILE_FLAG_DELETE_ON_CLOSE, nullptr);
        if (h == INVALID_HANDLE_VALUE)
            return false;
        CloseHandle(h);
        return true;
    }

    bool Exists(const std::wstring& path)
    {
        return GetFileAttributesW(path.c_str()) != INVALID_FILE_ATTRIBUTES;
    }

    // save\ in the game's folder. Read-only game folder (e.g. under Program Files): the old
    // system folder instead.
    std::wstring SaveFolder()
    {
        if (!g_Folder.empty())
            return g_Folder;
        const std::wstring old = SystemFolder();
        wchar_t cwd[MAX_PATH * 2];
        const DWORD n = GetCurrentDirectoryW(MAX_PATH * 2, cwd);
        if (n > 0 && n < MAX_PATH * 2)
        {
            const std::wstring game = std::wstring(cwd) + L"\\save";
            if (Writable(game))
            {
                g_Folder = game;
                // The first time (no saves here yet): bring them over from the old system folder.
                // The old files stay where they are.
                const wchar_t* const names[2] = { L"settings.json", L"records.json" };
                if (!old.empty() && !Exists(game + L"\\" + names[0]) && !Exists(game + L"\\" + names[1]))
                    for (const wchar_t* name : names)
                        CopyFileW((old + L"\\" + name).c_str(), (game + L"\\" + name).c_str(), TRUE);
                return g_Folder;
            }
        }
        if (!old.empty())
        {
            g_Folder = old;
            CreateDirectoryW(g_Folder.c_str(), nullptr);    // fine if it already exists
            SetStatus("the game folder is read-only: saving in %LOCALAPPDATA%\\Deepvein");
        }
        else
            SetStatus("ERROR: no folder to save in (game folder read-only, no %LOCALAPPDATA%)");
        return g_Folder;
    }

    std::wstring FilePath(const wchar_t* name)
    {
        return SaveFolder() + L"\\" + name;
    }

    bool ReadFile(const std::wstring& path, std::string& out)
    {
        std::ifstream file(path.c_str(), std::ios::binary);
        if (!file)
            return false;
        std::stringstream buffer;
        buffer << file.rdbuf();
        out = buffer.str();
        return true;
    }

    // Write to name.tmp, then replace the real file in one step.
    bool WriteFileSafely(const std::wstring& path, const std::string& text)
    {
        const std::wstring tmp = path + L".tmp";
        {
            std::ofstream file(tmp.c_str(), std::ios::binary | std::ios::trunc);
            if (!file)
            {
                SetStatus("ERROR: could not create the .tmp save file");
                return false;
            }
            file << text;
            if (!file)
            {
                SetStatus("ERROR: could not write the .tmp save file");
                return false;
            }
        }
        if (!MoveFileExW(tmp.c_str(), path.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH))
        {
            char msg[96];
            sprintf_s(msg, "ERROR: could not replace the save file (Windows error %lu)", GetLastError());
            SetStatus(msg);
            return false;
        }
        return true;
    }

    void KeepBadFile(const std::wstring& path)
    {
        const std::wstring bak = path + L".bak";
        MoveFileExW(path.c_str(), bak.c_str(), MOVEFILE_REPLACE_EXISTING);
        OutputDebugStringA("Deepvein: a save file could not be read; renamed to .bak and reset\n");
    }

    // Finds "key": and reads the number after it. Searches from 'from' onwards.
    bool ReadInt(const std::string& json, const char* key, int& out, size_t from = 0)
    {
        const std::string quoted = std::string("\"") + key + "\"";
        size_t pos = json.find(quoted, from);
        if (pos == std::string::npos)
            return false;
        pos = json.find(':', pos + quoted.size());
        if (pos == std::string::npos)
            return false;
        char* end = nullptr;
        const long value = strtol(json.c_str() + pos + 1, &end, 10);
        if (end == json.c_str() + pos + 1)
            return false;
        out = (int)value;
        return true;
    }

    void SaveRecords()
    {
        std::ostringstream s;
        s << "{\n  \"version\": 1,\n  \"deepestFloor\": " << g_Records.deepestFloor << ",\n  \"deepestByClass\": { ";
        for (int i = 0; i < kClassCount; i++)
            s << "\"" << kClassKey[i] << "\": " << g_Records.deepestByClass[i] << (i + 1 < kClassCount ? ", " : " ");
        s << "},\n  \"runs\": " << g_Records.runs << "\n}\n";
        if (WriteFileSafely(FilePath(L"records.json"), s.str()))
        {
            char msg[96];
            sprintf_s(msg, "saved records.json (deepest floor %d, runs %d)", g_Records.deepestFloor, g_Records.runs);
            SetStatus(msg);
        }
    }
}

namespace SaveData
{
    void Load()
    {
        // Settings: language. First run: follow the Windows display language.
        std::string text;
        const std::wstring settingsPath = FilePath(L"settings.json");
        if (ReadFile(settingsPath, text))
        {
            int version = 0;
            if (ReadInt(text, "version", version) && text.find("\"language\"") != std::string::npos)
            {
                g_Settings.language = text.find("\"ja\"") != std::string::npos ? Language::Japanese : Language::English;
                int tutorial = 0;
                if (ReadInt(text, "tutorialDone", tutorial))
                    g_Settings.tutorialDone = tutorial != 0;

                // Frame rate (optional: files from before it was saved keep the defaults)
                FrameRate::Settings& frameRate = FrameRate::GetSettings();
                int limit = 0, vsync = 0;
                if (ReadInt(text, "fpsLimit", limit) && limit >= 0 && limit <= 1000)
                    frameRate.limit = limit;
                if (ReadInt(text, "vsync", vsync))
                    frameRate.vsync = vsync != 0;

                // Screen (optional too): windowed resolution and window mode
                Screen::Settings& screen = Screen::GetSettings();
                int w = 0, h = 0, mode = 0;
                if (ReadInt(text, "screenWidth", w) && ReadInt(text, "screenHeight", h) &&
                    w >= 640 && h >= 360 && w <= 7680 && h <= 4320)
                {
                    screen.width = w;
                    screen.height = h;
                }
                if (ReadInt(text, "screenMode", mode))
                    screen.mode = mode == 1 ? Screen::Mode::Borderless : Screen::Mode::Windowed;

                // C9 player options, under their own "options" key (missing keys keep the defaults)
                const size_t opt = text.find("\"options\"");
                if (opt != std::string::npos)
                {
                    PlayerOptions& o = Options();
                    int v = 0;
                    if (ReadInt(text, "brightness", v, opt))     o.brightness = v;
                    if (ReadInt(text, "quality", v, opt))        o.quality = v;
                    if (ReadInt(text, "shadows", v, opt))        o.shadows = v != 0;
                    if (ReadInt(text, "cameraDistance", v, opt)) o.cameraDistance = v;
                    if (ReadInt(text, "shake", v, opt))          o.shake = v;
                    if (ReadInt(text, "damageNumbers", v, opt))  o.damageNumbers = v != 0;
                    if (ReadInt(text, "weaknessMarkers", v, opt)) o.weaknessMarkers = v != 0;
                    if (ReadInt(text, "uiScale", v, opt))        o.uiScale = v;
                    if (ReadInt(text, "mouseAim", v, opt))       MouseAim::GetSettings().enabled = v != 0;
                    if (ReadInt(text, "holdToAim", v, opt))      MouseAim::GetSettings().holdToAim = v != 0;
                    if (ReadInt(text, "rumble", v, opt))         Input::RumbleEnabled() = v != 0;
                    if (ReadInt(text, "controls", v, opt))       Input::ControlModeSetting() = v;
                    if (ReadInt(text, "reachRing", v, opt) && v >= 0 && v <= 2) VFX::GetSettings().reachRing = v;
                }
                ApplyOptions();                 // clamps bad values and pushes them into the systems
            }
            else
                KeepBadFile(settingsPath);
        }
        else
            g_Settings.language = PRIMARYLANGID(GetUserDefaultUILanguage()) == LANG_JAPANESE
            ? Language::Japanese : Language::English;

        // Records
        const std::wstring recordsPath = FilePath(L"records.json");
        if (ReadFile(recordsPath, text))
        {
            RecordsData r;
            int version = 0;
            bool ok = ReadInt(text, "version", version) && ReadInt(text, "deepestFloor", r.deepestFloor) &&
                ReadInt(text, "runs", r.runs);
            const size_t byClass = text.find("\"deepestByClass\"");
            for (int i = 0; ok && byClass != std::string::npos && i < kClassCount; i++)
                ReadInt(text, kClassKey[i], r.deepestByClass[i], byClass);
            if (ok)
            {
                g_Records = r;
                char msg[96];
                sprintf_s(msg, "loaded records.json (deepest floor %d, runs %d)", r.deepestFloor, r.runs);
                SetStatus(msg);
            }
            else
            {
                KeepBadFile(recordsPath);
                SetStatus("records.json was unreadable: renamed to .bak, starting fresh");
            }
        }
        else
            SetStatus("no records.json yet (it is written on a new deepest floor, death or restart)");
    }

    SettingsData& Settings()
    {
        return g_Settings;
    }

    const RecordsData& Records()
    {
        return g_Records;
    }

    void SaveSettings()
    {
        const FrameRate::Settings& frameRate = FrameRate::GetSettings();
        std::string text = "{\n  \"version\": 1,\n  \"language\": \"";
        text += g_Settings.language == Language::Japanese ? "ja" : "en";
        text += "\",\n  \"tutorialDone\": " + std::string(g_Settings.tutorialDone ? "1" : "0");
        text += ",\n  \"fpsLimit\": " + std::to_string(frameRate.limit);     // 0 = unlimited
        text += ",\n  \"vsync\": " + std::string(frameRate.vsync ? "1" : "0");
        const Screen::Settings& screen = Screen::GetSettings();
        text += ",\n  \"screenWidth\": " + std::to_string(screen.width);
        text += ",\n  \"screenHeight\": " + std::to_string(screen.height);
        text += ",\n  \"screenMode\": " + std::to_string((int)screen.mode);    // 0 windowed, 1 borderless
        // C9: the options menu's own values, in one object
        const PlayerOptions& o = Options();
        text += ",\n  \"options\": { \"brightness\": " + std::to_string(o.brightness) +
            ", \"quality\": " + std::to_string(o.quality) +
            ", \"shadows\": " + std::string(o.shadows ? "1" : "0") +
            ", \"cameraDistance\": " + std::to_string(o.cameraDistance) +
            ", \"shake\": " + std::to_string(o.shake) +
            ", \"damageNumbers\": " + std::string(o.damageNumbers ? "1" : "0") +
            ", \"weaknessMarkers\": " + std::string(o.weaknessMarkers ? "1" : "0") +
            ", \"uiScale\": " + std::to_string(o.uiScale) +
            ", \"mouseAim\": " + std::string(MouseAim::GetSettings().enabled ? "1" : "0") +
            ", \"holdToAim\": " + std::string(MouseAim::GetSettings().holdToAim ? "1" : "0") +
            ", \"rumble\": " + std::string(Input::RumbleEnabled() ? "1" : "0") +
            ", \"controls\": " + std::to_string(Input::ControlModeSetting()) +
            ", \"reachRing\": " + std::to_string(VFX::GetSettings().reachRing) + " }";
        text += "\n}\n";
        if (WriteFileSafely(FilePath(L"settings.json"), text))
            SetStatus(g_Settings.language == Language::Japanese ? "saved settings.json (ja)" : "saved settings.json (en)");
    }

    void RecordFloor(PlayerClass cls, int floor)
    {
        bool changed = false;
        if (floor > g_Records.deepestFloor)
        {
            g_Records.deepestFloor = floor;
            changed = true;
        }
        if (floor > g_Records.deepestByClass[(int)cls])
        {
            g_Records.deepestByClass[(int)cls] = floor;
            changed = true;
        }
        if (changed)
            SaveRecords();
    }

    void RecordRunEnd(PlayerClass cls, int floor)
    {
        g_Records.runs++;
        RecordFloor(cls, floor);
        SaveRecords();
    }

    const wchar_t* Folder()
    {
        SaveFolder();                   // fills g_Folder the first time
        return g_Folder.c_str();
    }

    const char* LastStatus()
    {
        return g_Status;
    }

    void ResetRecords()
    {
        g_Records = RecordsData();
        SaveRecords();
    }
}
