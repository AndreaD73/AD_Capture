#include "Log.h"
#include <windows.h>
#include <cwctype>
#include <filesystem>
#include <fstream>
#include "Config.h"

namespace {
constexpr std::uintmax_t kMaxLogBytes = 256 * 1024;

std::wstring EnvValue(const wchar_t* name) {
    wchar_t buffer[MAX_PATH];
    DWORD n = GetEnvironmentVariableW(name, buffer, MAX_PATH);
    return (n > 0 && n < MAX_PATH) ? std::wstring(buffer, n) : std::wstring();
}

std::wstring Lower(std::wstring s) {
    for (auto& c : s) c = static_cast<wchar_t>(towlower(c));
    return s;
}

// Case-insensitive replacement of every occurrence of `what`.
void ReplaceAll(std::wstring& text, const std::wstring& what, const std::wstring& with) {
    if (what.size() < 3) return;  // too short: would damage unrelated text
    std::wstring lowerWhat = Lower(what);
    size_t pos = 0;
    for (;;) {
        pos = Lower(text).find(lowerWhat, pos);
        if (pos == std::wstring::npos) break;
        text.replace(pos, what.size(), with);
        pos += with.size();
    }
}

void RotateIfTooBig(const std::filesystem::path& path) {
    std::error_code ec;
    auto size = std::filesystem::file_size(path, ec);
    if (ec || size < kMaxLogBytes) return;
    std::filesystem::path old = path;
    old.replace_extension(L".old");
    std::filesystem::remove(old, ec);
    std::filesystem::rename(path, old, ec);
}
}  // namespace

std::wstring SanitizeForLog(std::wstring text) {
    ReplaceAll(text, EnvValue(L"USERPROFILE"), L"%USERPROFILE%");
    ReplaceAll(text, EnvValue(L"USERNAME"), L"<utente>");
    ReplaceAll(text, EnvValue(L"COMPUTERNAME"), L"<pc>");
    return text;
}

void LogEvent(const std::wstring& event) {
    SYSTEMTIME t;
    GetLocalTime(&t);
    wchar_t stamp[32];
    swprintf_s(stamp, L"%02d:%02d:%02d.%03d", t.wHour, t.wMinute, t.wSecond, t.wMilliseconds);

    std::filesystem::path path(AppConfig::ConfigDir() + L"\\log.txt");
    static unsigned counter = 0;
    if (counter++ % 20 == 0) RotateIfTooBig(path);
    std::wofstream file{path, std::ios::app};
    file << stamp << L" " << SanitizeForLog(event) << L"\n";
}
