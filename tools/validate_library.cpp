// reza_validate_library: checks library/ against the library format rules. Pure C++17, no JUCE.
// Usage: reza_validate_library [library-dir]   (default: library)
// Exit code: 0 = no errors (warnings do not count), 1 = errors found.

#include "audit/LibraryValidator.h"

#include <iostream>

int main (int argc, char** argv)
{
    if (argc > 2)
    {
        std::cerr << "Usage: reza_validate_library [library-dir]\n";
        return 2;
    }

    const std::filesystem::path root = argc == 2 ? argv[1] : "library";
    const auto report = reza::audit::validateLibrary (root);

    for (const auto& w : report.warnings)
        std::cout << "WARN  " << w << '\n';
    for (const auto& e : report.errors)
        std::cout << "ERROR " << e << '\n';
    std::cout << root.string() << ": " << report.errors.size() << " errors, " << report.warnings.size() << " warnings\n";
    return report.errors.empty() ? 0 : 1;
}
