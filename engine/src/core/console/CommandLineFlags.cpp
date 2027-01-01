#include <core/console/CommandLineFlags.h>

#include <algorithm>
#include <cstring>
#include <string_view>

namespace
{
    void RemoveArguments(int& argc, char** argv, int first, int count)
    {
        std::copy(argv + first + count, argv + argc, argv + first);
        argc -= count;
        argv[argc] = nullptr;
    }
}

bool TakeFlag(int& argc, char** argv, const char* flag)
{
    bool given = false;
    for (int i = 1; i < argc;)
    {
        if (std::strcmp(argv[i], flag) != 0)
        {
            ++i;
            continue;
        }
        given = true;
        RemoveArguments(argc, argv, i, 1);
    }
    return given;
}

std::vector<std::string> TakeFlagValues(int& argc, char** argv, const char* flag)
{
    std::vector<std::string> values;
    for (int i = 1; i + 1 < argc;)
    {
        if (std::strcmp(argv[i], flag) != 0 || std::string_view(argv[i + 1]).starts_with("--"))
        {
            ++i;
            continue;
        }
        values.emplace_back(argv[i + 1]);
        RemoveArguments(argc, argv, i, 2);
    }
    return values;
}
