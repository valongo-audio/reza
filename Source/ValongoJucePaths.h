#pragma once

// The same root as ValongoPaths.h, as a juce::File, for the plug-ins and their tools.
#include "ValongoPaths.h"

#include <juce_core/juce_core.h>

namespace valongo
{
inline juce::File userDataDirectory()
{
#if defined(__APPLE__)
    return juce::File::getSpecialLocation (juce::File::userApplicationDataDirectory) // ~/Library
        .getChildFile ("Application Support").getChildFile ("Valongo Audio");
#elif defined(_WIN32)
    return juce::File::getSpecialLocation (juce::File::userApplicationDataDirectory) // %APPDATA%
        .getChildFile ("Valongo Audio");
#else
    // Not userApplicationDataDirectory: on Linux it is ~/.config, and Pazo keeps the data in the XDG data home.
    const auto path = userDataPath().u8string();
    return path.empty() ? juce::File() : juce::File::getCurrentWorkingDirectory().getChildFile (juce::String::fromUTF8 (path.c_str()));
#endif
}

// For std:: file APIs: the text of a juce::File is UTF-8, which a plain std::string path would read as ANSI on Windows.
inline std::filesystem::path toStdPath (const juce::File& file)
{
    return std::filesystem::u8path (file.getFullPathName().toStdString());
}
} // namespace valongo
