#pragma once

#include <core/identity/StrongId.h>
#include <core/metadata/NamedIdField.h>
#include <physics/PhysicsTypes.h>

#include <cstdint>
#include <span>
#include <string>
#include <string_view>
#include <vector>

class World;

// A named collision filter, by registration order: the engine's profiles, then a
// game's as its content declares them. Zero names none (docs/physics/collision-channels.md).
using CollisionProfileId = StrongId<struct CollisionProfileIdTag, std::uint32_t>;

template <>
struct NamedIdField<CollisionProfileId>
{
    static constexpr NamedIdKind Kind = NamedIdKind::RegisteredName;
    static const NamedIdVocabulary& Vocabulary();
};

struct CollisionProfile
{
    std::string Name;
    CollisionFilter Filter;
};

// A World's channel names and profiles. A World without one has the engine's alone.
class CollisionProfiles
{
public:
    CollisionProfiles();

    // Both are false, with why, when refused. Declaring the same again is not refused.
    bool AddChannel(std::string_view name, std::string& refusal);
    bool AddProfile(std::string_view name, std::span<const std::string> is, std::span<const std::string> meets,
                    std::string& refusal);

    [[nodiscard]] CollisionProfileId Find(std::string_view name) const;
    [[nodiscard]] const CollisionProfile* Find(CollisionProfileId id) const;
    [[nodiscard]] std::span<const CollisionProfile> Profiles() const { return Entries; }
    [[nodiscard]] CollisionFilter FilterOr(CollisionProfileId id, CollisionFilter derived) const;

private:
    [[nodiscard]] bool ChannelsNamed(std::span<const std::string> names, std::uint32_t& mask,
                                     std::string& refusal) const;

    std::vector<std::string> Channels; // by bit; empty for a reserved one
    std::vector<CollisionProfile> Entries; // by id less one
};

[[nodiscard]] const CollisionProfiles& CollisionProfilesOf(const World& world);
