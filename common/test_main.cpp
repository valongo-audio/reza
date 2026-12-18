#include "check.h"

#include <algorithm>
#include <cctype>
#include <chrono>
#include <cstring>
#include <string>
#include <vector>

namespace
{

std::string toLowerAscii (std::string s)
{
    for (char& c : s)
        c = static_cast<char> (std::tolower (static_cast<unsigned char> (c)));
    return s;
}

bool containsAny (const char* name, const std::vector<std::string>& substrings)
{
    const std::string lower = toLowerAscii (name);
    for (const auto& f : substrings)
        if (lower.find (f) != std::string::npos)
            return true;
    return false;
}

// A test is selected when it matches any filter (or there are none) and no exclusion.
bool isSelected (const char* name, const std::vector<std::string>& filters, const std::vector<std::string>& exclusions)
{
    return (filters.empty() || containsAny (name, filters)) && ! containsAny (name, exclusions);
}

} // namespace

int main (int argc, char** argv)
{
    bool listOnly = false;
    std::vector<std::string> filters;
    std::vector<std::string> exclusions;

    for (int i = 1; i < argc; ++i)
    {
        const std::string arg (argv[i]);
        if (arg == "--list" || arg == "-l")
        {
            listOnly = true;
        }
        else if ((arg == "--filter" || arg == "-f") && i + 1 < argc)
        {
            filters.push_back (toLowerAscii (argv[++i]));
        }
        else if ((arg == "--exclude" || arg == "-x") && i + 1 < argc)
        {
            exclusions.push_back (toLowerAscii (argv[++i]));
        }
        else if (arg == "--help" || arg == "-h")
        {
            std::printf ("Usage: reza_tests [--list] [--filter <substr>] [--exclude <substr>] [<substr> ...]\n");
            return 0;
        }
        else if (! arg.empty() && arg[0] != '-')
        {
            filters.push_back (toLowerAscii (arg));
        }
        else
        {
            std::fprintf (stderr, "Unknown option: %s\n", arg.c_str());
            return 2;
        }
    }

    if (listOnly)
    {
        std::size_t matched = 0;
        for (const auto& c : tt::cases())
        {
            if (isSelected (c.name, filters, exclusions))
            {
                std::printf ("%s\n", c.name);
                ++matched;
            }
        }
        std::printf ("\n%zu/%zu tests listed\n", matched, tt::cases().size());
        return 0;
    }

    std::size_t runCount = 0;
    for (const auto& c : tt::cases())
    {
        if (! isSelected (c.name, filters, exclusions))
            continue;
        ++runCount;
        const int before = tt::failures();
        std::printf ("[ RUN  ] %s\n", c.name);
        const auto start = std::chrono::steady_clock::now();
        c.fn();
        const std::chrono::duration<double, std::milli> elapsed = std::chrono::steady_clock::now() - start;
        std::printf ("[ %s ] %s (%.0f ms)\n", tt::failures() == before ? " OK " : "FAIL", c.name, elapsed.count());
        std::fflush (stdout);
    }

    const bool partial = ! filters.empty() || ! exclusions.empty();

    if (partial && runCount == 0)
    {
        std::fprintf (stderr, "\n0/%zu tests matched filter\n", tt::cases().size());
        return 1;
    }

    if (! partial)
        std::printf ("\n%zu tests, %d failed checks\n", runCount, tt::failures());
    else
        std::printf ("\n%zu/%zu tests (filtered), %d failed checks\n", runCount, tt::cases().size(), tt::failures());
    return tt::failures() == 0 ? 0 : 1;
}
