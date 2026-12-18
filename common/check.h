#pragma once

// Minimal zero-dependency test harness (adapted from casal-trado).

#include <cstdio>
#include <vector>

namespace tt
{
struct Case
{
    const char* name;
    void (*fn)();
};

inline std::vector<Case>& cases()
{
    static std::vector<Case> list;
    return list;
}

inline int& failures()
{
    static int count = 0;
    return count;
}

struct Registrar
{
    Registrar (const char* name, void (*fn)()) { cases().push_back ({ name, fn }); }
};
} // namespace tt

#define TEST(name)                                             \
    static void name();                                        \
    static const tt::Registrar registrar_##name (#name, name); \
    static void name()

#define CHECK(cond)                                                              \
    do                                                                           \
    {                                                                            \
        if (! (cond))                                                            \
        {                                                                        \
            std::printf ("    FAIL %s:%d  %s\n", __FILE__, __LINE__, #cond);     \
            ++tt::failures();                                                    \
        }                                                                        \
    } while (false)
