// Refreshes the installed factory kits folder after `make build`.
#include "RezaFactoryKitFiles.h"

#include <cstdio>

int main (int argc, char** argv)
{
    if (argc != 2 || argv[1][0] == '\0')
    {
        std::fprintf (stderr, "usage: reza_factory_kits_install <factory kits dir>\n");
        return 2;
    }

    const int written = reza::factory_kits::writeFactoryKitFiles (argv[1]);
    if (written < 0)
    {
        std::fprintf (stderr, "reza_factory_kits_install: could not install the factory kits in %s\n", argv[1]);
        return 1;
    }
    std::printf ("Factory kits in %s (%d updated)\n", argv[1], written);
    return 0;
}
