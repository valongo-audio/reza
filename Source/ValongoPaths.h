#pragma once

// The root of Valongo Audio's user data, without JUCE (pazo-link). The same folder as valongo_app_support_dir() in Pazo's
// paths.py:
//   macOS    ~/Library/Application Support/Valongo Audio
//   Windows  %APPDATA%\Valongo Audio
//   Linux    $XDG_DATA_HOME/Valongo Audio, or ~/.local/share/Valongo Audio
// JUCE code uses ValongoJucePaths.h. Paths travel as std::filesystem::path: on Windows a narrow string is read in the ANSI code
// page, which loses the accented user names, so environment variables are read wide and UTF-8 goes through u8path / u8string.

#include <cstdlib>
#include <filesystem>
#include <string>

namespace valongo
{
// The value of an environment variable as a path; empty if it is unset or empty.
inline std::filesystem::path environmentPath (const char* name)
{
#if defined(_WIN32)
    const std::wstring wide (name, name + std::char_traits<char>::length (name)); // the names are ASCII
    const wchar_t* value = _wgetenv (wide.c_str());
    return value != nullptr ? std::filesystem::path (value) : std::filesystem::path();
#else
    const char* value = std::getenv (name);
    return value != nullptr ? std::filesystem::path (value) : std::filesystem::path();
#endif
}

// Empty if the system gives no home folder to build it from.
inline std::filesystem::path userDataPath()
{
#if defined(_WIN32)
    auto base = environmentPath ("APPDATA");
    if (base.empty())
        if (const auto profile = environmentPath ("USERPROFILE"); ! profile.empty())
            base = profile / "AppData" / "Roaming";
#elif defined(__APPLE__)
    auto base = environmentPath ("HOME");
    if (! base.empty())
        base = base / "Library" / "Application Support";
#else
    auto base = environmentPath ("XDG_DATA_HOME");
    if (base.empty())
        if (const auto home = environmentPath ("HOME"); ! home.empty())
            base = home / ".local" / "share";
#endif
    return base.empty() ? base : base / "Valongo Audio";
}
} // namespace valongo
