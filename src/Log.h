#pragma once
#include <string>

// Minimal diagnostic log: one line per event in %APPDATA%\AD_Capture\log.txt.
// The log never contains the user name, the computer name, full file paths or
// details about other programs. It is capped at 256 KB: when the limit is
// reached the file is renamed to log.old (replacing the previous one) and a new
// log.txt is started.
void LogEvent(const std::wstring& event);

// Replaces the user profile path, the user name and the computer name found in
// `text` with neutral placeholders. Used on every line written to the log and on
// every line copied by "Copia diagnostica" (so lines written by older versions
// are cleaned as well).
std::wstring SanitizeForLog(std::wstring text);
