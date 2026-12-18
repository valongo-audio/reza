#pragma once

#include "RezaFactoryKits.h"
#include "RezaState.h"

#include <filesystem>
#include <fstream>
#include <sstream>
#include <string>
#include <system_error>

namespace reza::factory_kits
{

/**
 * Installs the embedded kits as files without rewriting unchanged kits or deleting files.
 * Returns the number written, or -1 on failure.
 */
inline int writeFactoryKitFiles (const std::filesystem::path& factoryDir)
{
    namespace fs = std::filesystem;
    const auto ensureDirectory = [] (const fs::path& dir)
    {
        std::error_code ec;
        fs::create_directories (dir, ec);
        return ! ec && fs::is_directory (fs::symlink_status (dir, ec)) && ! ec;
    };

    if (! ensureDirectory (factoryDir))
        return -1;

    int written = 0;
    for (const auto& kit : all())
    {
        const auto dir = factoryDir / kit.genreId;
        if (! ensureDirectory (dir))
            return -1;

        const auto file = dir / (std::string (kit.id) + ".rezakit");
        const std::string xml = serializeStateXml (kit.build(), kit.name);

        std::error_code ec;
        const auto status = fs::symlink_status (file, ec);
        if (status.type() != fs::file_type::not_found)
        {
            if (ec || ! fs::is_regular_file (status))
                return -1;
            std::ifstream in { file, std::ios::binary };
            if (! in)
                return -1;
            std::ostringstream current;
            current << in.rdbuf();
            if (current.str() == xml)
                continue;
            if (fs::hard_link_count (file, ec) != 1 || ec)
                return -1;
        }

        std::ofstream out (file, std::ios::binary | std::ios::trunc);
        if (! out)
            return -1;
        out.write (xml.data(), static_cast<std::streamsize> (xml.size()));
        out.close();
        if (! out)
            return -1;
        ++written;
    }
    return written;
}

} // namespace reza::factory_kits
