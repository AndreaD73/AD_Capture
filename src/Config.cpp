#include "Config.h"
#include "Log.h"
#include <initguid.h>  // definisce i GUID di knownfolders.h invece di solo dichiararli
#include <knownfolders.h>
#include <shlobj.h>
#include <algorithm>
#include <filesystem>
#include <fstream>
#include <sstream>

// std::wifstream/wofstream do not accept std::wstring as a file name on every
// compiler (it is an MSVC extension, not standard): std::filesystem::path
// works everywhere and preserves path unicode (folders with
// accented letters included).

namespace {
std::wstring Trim(const std::wstring& s) {
    size_t a = s.find_first_not_of(L" \t\r\n");
    if (a == std::wstring::npos) return L"";
    size_t b = s.find_last_not_of(L" \t\r\n");
    return s.substr(a, b - a + 1);
}

std::vector<std::wstring> Split(const std::wstring& s, wchar_t sep) {
    std::vector<std::wstring> parts;
    std::wstringstream ss(s);
    std::wstring item;
    while (std::getline(ss, item, sep)) {
        if (!item.empty()) parts.push_back(item);
    }
    return parts;
}

std::wstring Join(const std::vector<std::wstring>& items, wchar_t sep) {
    std::wstring result;
    for (size_t i = 0; i < items.size(); ++i) {
        if (i) result += sep;
        result += items[i];
    }
    return result;
}

std::wstring KnownFolder(const KNOWNFOLDERID& id, const wchar_t* fallback) {
    PWSTR path = nullptr;
    std::wstring result = fallback;
    if (SUCCEEDED(SHGetKnownFolderPath(id, 0, nullptr, &path))) {
        result = path;
        CoTaskMemFree(path);
    }
    return result;
}

std::wstring DefaultSaveFolder() {
    return KnownFolder(FOLDERID_Pictures, L"C:\\") + L"\\AD_Capture";
}
}  // namespace

std::wstring AppConfig::DefaultFolder() {
    return DefaultSaveFolder();
}

std::wstring AppConfig::ConfigDir() {
    std::wstring result = KnownFolder(FOLDERID_RoamingAppData, L"C:\\") + L"\\AD_Capture";
    CreateDirectoryW(result.c_str(), nullptr);
    return result;
}

std::wstring AppConfig::ConfigPath() {
    return ConfigDir() + L"\\config.ini";
}

namespace {
// A damaged, empty or out-of-range value must NOT stop or hide
// the animation or the sheet (_wtof("abc") is 0: speed 0 = nothing to
// see, and the user thinks it does not work): the default declared
// in Config.h is kept and the key and value are logged.
int g_invalidCount = 0;

void ParseNumber(const std::wstring& key, const std::wstring& value, double minVal, double maxVal, double& target) {
    wchar_t* end = nullptr;
    double parsed = value.empty() ? 0.0 : wcstod(value.c_str(), &end);
    bool ok = !value.empty() && end && *end == L'\0' && parsed >= minVal && parsed <= maxVal;
    if (ok) {
        target = parsed;
    } else {
        ++g_invalidCount;
        LogEvent(L"config_valore_non_valido chiave=" + key + L" uso_default");
    }
}

void ParseFlag(const std::wstring& key, const std::wstring& value, bool& target) {
    if (value == L"1") target = true;
    else if (value == L"0") target = false;
    else {
        ++g_invalidCount;
        LogEvent(L"config_valore_non_valido chiave=" + key + L" uso_default");
    }
}
}  // namespace

AppConfig AppConfig::Load() {
    AppConfig config;
    config.saveFolder = DefaultSaveFolder();
    g_invalidCount = 0;
    bool anyKey = false;

    std::wifstream file{std::filesystem::path(ConfigPath())};
    if (file) {
        config.loadState = L"vuoto";
        // If the file was touched by an external editor (Notepad
        // writes UTF-8 with BOM by default) the first three bytes are not text:
        // without skipping them the very first key of the first line comes out
        // corrupted and that line is silently lost.
        if (file.peek() == 0xEF) {
            file.get();
            file.get();
            file.get();
        }
        std::wstring line;
        while (std::getline(file, line)) {
            line = Trim(line);
            size_t eq = line.find(L'=');
            if (eq == std::wstring::npos) continue;
            std::wstring key = Trim(line.substr(0, eq));
            std::wstring value = Trim(line.substr(eq + 1));
            anyKey = true;
            if (key == L"SelectedMonitors") config.selectedMonitors = Split(value, L';');
            else if (key == L"SaveFolder" && !value.empty()) config.saveFolder = value;
            else if (key == L"FreezeVeilPercent") {
                double v = config.freezeVeilPercent;
                ParseNumber(key, value, 0, 60, v);  // same range of values as the slider
                config.freezeVeilPercent = static_cast<int>(v);
            }
            else if (key == L"StartWithWindows") ParseFlag(key, value, config.startWithWindows);
            else if (key == L"ShowCharacter") ParseFlag(key, value, config.showCharacter);
            else if (key == L"AudioCharacter") ParseFlag(key, value, config.audioCharacter);
            // The ranges are those of the sliders in Settings.cpp.
            else if (key == L"CharacterSpeed") ParseNumber(key, value, 0.3, 4.0, config.characterSpeed);
            else if (key == L"ExplosionSpeed") ParseNumber(key, value, 0.3, 4.0, config.explosionSpeed);
            else if (key == L"SheetSize") ParseNumber(key, value, 0.5, 2.0, config.sheetSize);
            else if (key == L"SheetFlutterSpeed") ParseNumber(key, value, 0.5, 2.0, config.sheetFlutterSpeed);
            else if (key == L"AudioOffsetMs") ParseNumber(key, value, -3000, 3000, config.audioOffsetMs);
            else if (key == L"ShowFloatingCapture") ParseFlag(key, value, config.showFloatingCapture);
            else if (key == L"AnimateFloatingCapture") ParseFlag(key, value, config.animateFloatingCapture);
        }
    }
    if (anyKey) config.loadState = L"valido";
    config.invalidValues = g_invalidCount;
    CreateDirectoryW(config.saveFolder.c_str(), nullptr);
    return config;
}

void AppConfig::Save() const {
    std::wofstream file{std::filesystem::path(ConfigPath()), std::ios::trunc};
    file << L"SelectedMonitors=" << Join(selectedMonitors, L';') << L"\n";
    file << L"SaveFolder=" << saveFolder << L"\n";
    file << L"FreezeVeilPercent=" << freezeVeilPercent << L"\n";
    file << L"StartWithWindows=" << (startWithWindows ? 1 : 0) << L"\n";
    file << L"ShowCharacter=" << (showCharacter ? 1 : 0) << L"\n";
    file << L"AudioCharacter=" << (audioCharacter ? 1 : 0) << L"\n";
    file << L"CharacterSpeed=" << characterSpeed << L"\n";
    file << L"ExplosionSpeed=" << explosionSpeed << L"\n";
    file << L"SheetSize=" << sheetSize << L"\n";
    file << L"SheetFlutterSpeed=" << sheetFlutterSpeed << L"\n";
    file << L"AudioOffsetMs=" << audioOffsetMs << L"\n";
    file << L"ShowFloatingCapture=" << (showFloatingCapture ? 1 : 0) << L"\n";
    file << L"AnimateFloatingCapture=" << (animateFloatingCapture ? 1 : 0) << L"\n";
}

bool AppConfig::IsSelected(const std::wstring& deviceName) const {
    return std::find(selectedMonitors.begin(), selectedMonitors.end(), deviceName) != selectedMonitors.end();
}

bool AppConfig::HasSavedSelectionAmong(const std::vector<std::wstring>& presentNames) const {
    for (const auto& name : presentNames) {
        if (IsSelected(name)) return true;
    }
    return false;
}

bool AppConfig::IsSelectedAmong(const std::wstring& deviceName, const std::vector<std::wstring>& presentNames) const {
    return HasSavedSelectionAmong(presentNames) ? IsSelected(deviceName) : true;
}

namespace {
bool FolderIsWritable(const std::wstring& folder) {
    if (folder.empty()) return false;
    std::error_code ec;
    std::filesystem::create_directories(std::filesystem::path(folder), ec);
    std::filesystem::path probe = std::filesystem::path(folder) / L"._prova_scrittura";
    {
        std::wofstream f{probe, std::ios::trunc};
        if (!f) return false;
        f << L"x";
        if (!f.good()) return false;
    }
    std::filesystem::remove(probe, ec);
    return true;
}
}  // namespace

std::wstring AppConfig::WritableSaveFolder() const {
    if (FolderIsWritable(saveFolder)) return saveFolder;

    std::wstring pictures = DefaultSaveFolder();
    wchar_t temp[MAX_PATH] = L"";
    GetTempPathW(MAX_PATH, temp);
    std::wstring tempFolder = std::wstring(temp) + L"AD_Capture";

    std::wstring chosen;
    if (pictures != saveFolder && FolderIsWritable(pictures)) chosen = pictures;
    else if (FolderIsWritable(tempFolder)) chosen = tempFolder;
    LogEvent(std::wstring(L"cartella_salvataggio_non_scrivibile ripiego=") +
             (chosen.empty() ? L"nessuno" : (chosen == pictures ? L"immagini" : L"temp")));
    return chosen.empty() ? saveFolder : chosen;
}
