#pragma once

#include <optional>
#include <string>
#include <string_view>

// The flags every game process takes: whether anybody sits in front of it, and where it may
// write. The rest of the command line is the console's.
struct HostArguments
{
    bool Headless = false;
    // A directory, or `none`. Unset takes the default for the posture.
    std::optional<std::string> Settings;
    std::optional<std::string> Saves;
    std::optional<std::string> Logs;
};

// Takes them out of argv.
[[nodiscard]] HostArguments TakeHostArguments(int& argc, char** argv);

// Where each is kept, or empty for nowhere. What the command line says wins over
// `platformRoot`. A headless host keeps neither settings nor saves unless told to: what
// whoever last played on the machine saved has no business overriding its operator.
[[nodiscard]] std::string ResolveSettingsRoot(const HostArguments& arguments, std::string_view platformRoot);
[[nodiscard]] std::string ResolveSavesRoot(const HostArguments& arguments, std::string_view platformRoot);
// A headless host keeps logs: nobody is watching it when it goes wrong.
[[nodiscard]] std::string ResolveLogRoot(const HostArguments& arguments, std::string_view platformRoot);
