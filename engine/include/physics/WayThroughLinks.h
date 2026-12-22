#pragma once

#include <physics/LocalCollisionSets.h>

#include <array>
#include <cstddef>
#include <optional>
#include <span>

// The aperture that leads back out of the one gone in by.
[[nodiscard]] constexpr LocalCollisionKey OtherEnd(const LocalCollisionKey& end)
{
    return LocalCollisionKey{ end.Link, OtherSide(end.Side) };
}
[[nodiscard]] constexpr std::optional<LocalCollisionKey> OtherEnd(const std::optional<LocalCollisionKey>& end)
{
    return end ? std::optional(OtherEnd(*end)) : std::nullopt;
}

// The apertures gone in by from one place to another, one after the other. In by one end and straight back by the
// other is no way at all.
class WayThroughLinks
{
public:
    static constexpr std::size_t Most = 3;

    // What is at the far end went in by `end`, if anything. False, and nothing changed, past Most.
    bool Enter(const std::optional<LocalCollisionKey>& end)
    {
        if (!end)
            return true;
        if (Count > 0 && OtherEnd(Ends[Count - 1]) == *end)
            --Count;
        else if (Count == Most)
            return false;
        else
            Ends[Count++] = *end;
        return true;
    }
    [[nodiscard]] std::span<const LocalCollisionKey> Entered() const { return std::span(Ends).first(Count); }

private:
    std::array<LocalCollisionKey, Most> Ends{};
    std::size_t Count = 0;
};
