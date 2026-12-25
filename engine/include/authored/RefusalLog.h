#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <initializer_list>

class ConsoleRegistry;

// Which failures of authored content are new enough to log: each distinct one once,
// and no more than kKept of them until it is cleared.
class RefusalLog
{
public:
    static constexpr std::size_t kKept = 256;
#ifdef NDEBUG
    static constexpr bool kOnByDefault = false;
#else
    static constexpr bool kOnByDefault = true;
#endif

    enum class Verdict : std::uint8_t
    {
        Known,
        New,
        // The one past the last kept: say that the rest are only counted.
        Full,
    };

    // `what` identifies the failure among all this log is asked about.
    [[nodiscard]] Verdict Ask(std::initializer_list<std::uint64_t> what);
    void Clear();

    void SetOn(bool on) { On = on; }
    [[nodiscard]] bool IsOn() const { return On; }
    // A cvar that turns it on and off. This lives as long as the console does.
    void RegisterSwitch(ConsoleRegistry& console, const char* name, const char* help);

private:
    std::array<std::uint64_t, kKept> Seen{};
    std::size_t Count = 0;
    bool SaidFull = false;
    bool On = kOnByDefault;
};
