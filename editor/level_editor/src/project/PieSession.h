#pragma once

#include <chrono>
#include <optional>
#include <string>
#include <vector>

// One game process that Play started, so a crash in play never takes the editor down.
class PieSession
{
public:
    ~PieSession();

    // False, and sets *error, if a session is already running or the spawn fails.
    bool Launch(const std::string& appPath, const std::vector<std::string>& arguments, std::string* error);

    // Asks the child to quit (SIGTERM, which the runtime takes as an ordinary
    // exit) and waits up to `grace` for it, then kills it.
    void Stop(std::chrono::milliseconds grace = kStopGrace);
    [[nodiscard]] bool IsRunning();

    // A one-shot description if the child ended abnormally (non-zero exit or a
    // signal other than the SIGTERM Stop sends) since the last call, including
    // during a stop, or had to be killed. Poll this beside IsRunning so an
    // instant post-launch death (bad content, failed device init) surfaces
    // instead of the Play button just going dark.
    [[nodiscard]] std::optional<std::string> TakeExitReport();

    static constexpr std::chrono::milliseconds kStopGrace{ 5000 };

private:
    void RecordExit(int status);

    // pid_t kept as long to keep the platform header out of this interface; -1 is
    // "no child".
    long ChildPid = -1;
    std::optional<std::string> PendingExitReport;
};
