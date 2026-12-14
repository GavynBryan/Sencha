#pragma once

#include <cstdlib>
#include <optional>
#include <string>

// The environment is process state; a test that changes it puts it back.
class ScopedEnv
{
public:
    ScopedEnv(const char* name, const char* value)
        : Name(name)
    {
        if (const char* old = std::getenv(name))
            Previous = old;
        Write(name, value);
    }

    ~ScopedEnv()
    {
        Write(Name, Previous.has_value() ? Previous->c_str() : nullptr);
    }

    ScopedEnv(const ScopedEnv&) = delete;
    ScopedEnv& operator=(const ScopedEnv&) = delete;

private:
    static void Write(const char* name, const char* value)
    {
#if defined(_WIN32)
        // An empty value removes the entry.
        _putenv_s(name, value != nullptr ? value : "");
#else
        if (value != nullptr)
            setenv(name, value, 1);
        else
            unsetenv(name);
#endif
    }

    const char* Name;
    std::optional<std::string> Previous;
};
