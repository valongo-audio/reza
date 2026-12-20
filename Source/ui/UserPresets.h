#pragma once

#include <JuceHeader.h>
#include "../RezaFactoryKits.h"
#include "../RezaParams.h"
#include "../RezaSessionTools.h"
#include "../RezaState.h"

#include <array>
#include <cstdint>
#include <filesystem>
#include <set>
#include <string>
#include <vector>

namespace reza::ui
{

struct UserKitEntry
{
    juce::String name;
    juce::File file;
};

struct UserVoiceEntry
{
    juce::String name;
    juce::File file;
};

inline juce::File getRezaAppDataDirectory()
{
    return juce::File::getSpecialLocation (juce::File::userApplicationDataDirectory)
        .getChildFile ("Application Support")
        .getChildFile ("Valongo Audio")
        .getChildFile ("Reza");
}

inline juce::File getUserKitsDirectory()
{
    return getRezaAppDataDirectory().getChildFile ("Kits");
}

inline juce::File getUserVoicesDirectory()
{
    return getRezaAppDataDirectory().getChildFile ("Voices");
}

inline juce::File getFavoritesFile()
{
    return getRezaAppDataDirectory().getChildFile ("favorites.txt");
}

inline juce::File getUserPreferencesFile()
{
    return getRezaAppDataDirectory().getChildFile ("preferences.xml");
}

inline reza::UserPreferences loadRezaUserPreferences()
{
    reza::UserPreferences prefs;
    const auto f = getUserPreferencesFile();
    (void) reza::loadUserPreferences (std::filesystem::path (f.getFullPathName().toStdString()), prefs);
    return prefs;
}

inline bool saveRezaUserPreferences (const reza::UserPreferences& prefs)
{
    const auto f = getUserPreferencesFile();
    return reza::saveUserPreferences (std::filesystem::path (f.getFullPathName().toStdString()), prefs);
}

inline std::set<std::string> loadFavoriteKitKeys()
{
    std::set<std::string> keys;
    const auto f = getFavoritesFile();
    if (! f.existsAsFile())
        return keys;

    juce::StringArray lines;
    f.readLines (lines);
    for (const auto& line : lines)
    {
        const auto trimmed = line.trim();
        if (trimmed.isNotEmpty())
            keys.insert (trimmed.toStdString());
    }
    return keys;
}

inline bool saveFavoriteKitKeys (const std::set<std::string>& keys)
{
    const auto f = getFavoritesFile();
    const auto parent = f.getParentDirectory();
    if (! parent.exists() && ! parent.createDirectory())
        return false;

    juce::String content;
    for (const auto& k : keys)
        content << juce::String (k) << "\n";
    return f.replaceWithText (content);
}

/** Where a user kit with this name lives when it is saved with its own name. */
inline juce::File getUserKitFile (const juce::String& kitName)
{
    return getUserKitsDirectory().getChildFile (juce::File::createLegalFileName (kitName) + ".rezakit");
}

inline std::vector<UserKitEntry> listUserKits()
{
    std::vector<UserKitEntry> result;
    const auto dir = getUserKitsDirectory();
    if (! dir.isDirectory())
        return result;

    auto files = dir.findChildFiles (juce::File::findFiles, false, "*.rezakit");
    files.sort();
    result.reserve (static_cast<std::size_t> (files.size()));
    for (const auto& f : files)
        result.push_back ({ f.getFileNameWithoutExtension(), f });
    return result;
}

inline bool saveUserKitFile (const juce::File& file,
                             const reza::KitSnapshot& snap,
                             const std::string& kitName)
{
    const auto parent = file.getParentDirectory();
    if (! parent.exists() && ! parent.createDirectory())
        return false;

    const std::string xml = reza::serializeStateXml (snap, kitName);
    return file.replaceWithText (juce::String (xml));
}

inline bool loadUserKitFile (const juce::File& file,
                             reza::KitSnapshot& outSnap,
                             std::string& outKitName)
{
    if (! file.existsAsFile())
        return false;
    const std::string xml = file.loadFileAsString().toStdString();
    return reza::deserializeStateXml (xml, outSnap, outKitName);
}

inline bool deleteUserKitFile (const juce::File& file)
{
    const auto kitsDir = getUserKitsDirectory();
    if (! file.existsAsFile() || ! file.isAChildOf (kitsDir) || ! file.hasFileExtension (".rezakit"))
        return false;
    return file.deleteFile();
}

inline std::vector<UserVoiceEntry> listUserVoices()
{
    std::vector<UserVoiceEntry> result;
    const auto dir = getUserVoicesDirectory();
    if (! dir.isDirectory())
        return result;

    auto files = dir.findChildFiles (juce::File::findFiles, false, "*.rezavoice");
    files.sort();
    result.reserve (static_cast<std::size_t> (files.size()));
    for (const auto& f : files)
        result.push_back ({ f.getFileNameWithoutExtension(), f });
    return result;
}

inline bool saveUserVoiceFile (const juce::File& file,
                                const reza::VoiceSnapshot& voice,
                                const std::string& presetName,
                                int sourceVoice = -1)
{
    const auto parent = file.getParentDirectory();
    if (! parent.exists() && ! parent.createDirectory())
        return false;

    const std::string xml = reza::serializeVoiceXml (voice, presetName, sourceVoice);
    return file.replaceWithText (juce::String (xml));
}

inline bool loadUserVoiceFile (const juce::File& file,
                                reza::VoiceSnapshot& outVoice,
                                std::string& outPresetName)
{
    if (! file.existsAsFile())
        return false;
    const std::string xml = file.loadFileAsString().toStdString();
    return reza::deserializeVoiceXml (xml, outVoice, outPresetName);
}

/** Folder that holds the factory `.rezavoice` files copied from the plugin; `Voices/` itself stays the user's. */
inline juce::File getFactoryVoicesDirectory()
{
    return getUserVoicesDirectory().getChildFile ("Factory");
}

/**
 * Writes the embedded factory voices to Voices/Factory/<type>/<id>.rezavoice so they can be browsed and dragged
 * from Finder. Only files inside Factory/ are created or refreshed (and only when their text differs); user
 * presets in Voices/ and any other file are never touched. Message thread only. Returns the number of files written.
 */
inline int installFactoryVoices()
{
    int written = 0;
    const auto root = getFactoryVoicesDirectory();
    for (const auto& fv : reza::factory_voices::all())
    {
        const auto file = root.getChildFile (fv.type).getChildFile (juce::String (fv.id) + ".rezavoice");
        const juce::String xml (reza::serializeVoiceXml (fv.build(), fv.name, reza::factory_voices::slotForType (fv.type)));
        if (file.existsAsFile() && file.loadFileAsString() == xml)
            continue;
        if (file.getParentDirectory().createDirectory().wasOk() && file.replaceWithText (xml))
            ++written;
    }
    return written;
}

inline bool deleteUserVoiceFile (const juce::File& file)
{
    const auto voicesDir = getUserVoicesDirectory();
    if (! file.existsAsFile() || ! file.isAChildOf (voicesDir) || ! file.hasFileExtension (".rezavoice")
        || file.isAChildOf (getFactoryVoicesDirectory()))
        return false;
    return file.deleteFile();
}

/** Descriptive style tags of a built-in factory kit (live search & display); they come from library/manifest.xml. */
inline const char* factoryKitStyleTags (int factoryIndex) noexcept
{
    const auto& kits = factory_kits::all();
    if (factoryIndex < 0 || factoryIndex >= static_cast<int> (kits.size()))
        return "Factory Kit";
    return kits[static_cast<std::size_t> (factoryIndex)].tags;
}

} // namespace reza::ui
