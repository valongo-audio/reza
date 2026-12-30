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

// text/uri-list line (RFC 2483) for an absolute POSIX path: its UTF-8 bytes percent-encoded (RFC 3986, '/' stays) and CRLF.
inline juce::String encodeFileUriListEntry (const juce::String& fullPath)
{
    static constexpr char hex[] = "0123456789ABCDEF";
    juce::String uri ("file://");

    for (const char* p = fullPath.toRawUTF8(); *p != 0; ++p)
    {
        const auto byte = (unsigned char) *p;
        const bool plain = (byte >= 'A' && byte <= 'Z') || (byte >= 'a' && byte <= 'z') || (byte >= '0' && byte <= '9')
                           || byte == '-' || byte == '.' || byte == '_' || byte == '~' || byte == '/';
        if (plain)
            uri << (char) byte;
        else
            uri << '%' << hex[byte >> 4] << hex[byte & 15];
    }

    return uri + "\r\n";
}

// What juce::DragAndDropContainer::performExternalDragDropOfFiles has to receive for one file. On Linux JUCE writes
// "file://" + path as it is, without the final CRLF, and REAPER refuses it; an entry that is already a URI passes untouched.
// One file per drag: JUCE joins entries with CRLF, so several of these would leave empty lines in the list.
inline juce::String externalDragFileEntry (const juce::File& file)
{
#if JUCE_LINUX
    return encodeFileUriListEntry (file.getFullPathName());
#else
    return file.getFullPathName();
#endif
}
} // namespace valongo
