#pragma once

#include <ecs/EntityId.h>
#include <ecs/Query.h>
#include <math/Vec.h>
#include <world/transform/TransformComponents.h>

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <type_traits>
#include <vector>

struct DockEndpoint;
class RuntimeWorld;
class World;

// Who registered a rule. A table asks a game's rules before the engine's, each
// owner's in registration order, so a game replaces an engine default by
// registering its own (docs/zone/membership.md, "Rules other modules give").
enum class ZoneRuleOwner : std::uint8_t
{
    Game,
    Engine,
};

template <typename Rule>
class ZoneRuleTable
{
public:
    // Registering the same rule again changes nothing.
    void Register(Rule rule, ZoneRuleOwner owner = ZoneRuleOwner::Game)
    {
        if (std::ranges::find(Rules, rule) != Rules.end())
            return;
        if (owner == ZoneRuleOwner::Game)
            Rules.insert(Rules.begin() + static_cast<std::ptrdiff_t>(GameRules++), rule);
        else
            Rules.push_back(rule);
    }

    // A game's rules first.
    [[nodiscard]] std::span<const Rule> Ordered() const { return Rules; }

    // The first rule's answer that has a value, asked in order; nullopt when none answers.
    template <typename... Args>
    [[nodiscard]] std::invoke_result_t<Rule, const Args&...> FirstAnswer(const Args&... args) const
    {
        for (const Rule rule : Rules)
            if (auto answer = rule(args...); answer.has_value())
                return answer;
        return std::nullopt;
    }

private:
    std::vector<Rule> Rules;
    std::size_t GameRules = 0;
};

// Ordered by restriction: where two modules claim one entity, the stricter rule
// holds.
enum class ZoneCrossingRule : std::uint8_t
{
    Unclaimed,
    Crosses,
    // Crosses only with CrossesZones; otherwise held at the plane.
    HomeBound,
    // Stays stored where it is, wherever it goes.
    Never,
};

struct ZoneCrossingRow
{
    ZoneCrossingRule Rule = ZoneCrossingRule::Unclaimed;
    // The shape kept clear of the plane when the entity is put back.
    float CapsuleRadius = 0.0f;
    float CapsuleHalfHeight = 0.0f;
    // Its facing is held about world up, so an edge that turns it otherwise refuses it.
    bool Upright = false;
    // Its logic runs in the zone that stores it, so it moves only into a zone in Logic.
    bool CarriesLogic = false;

    void Claim(ZoneCrossingRule rule) { Rule = std::max(Rule, rule); }
};

// A run of rows of one chunk, as a crossing rule reads them: row `i` here is
// `rows[i]` of the span the rule fills.
class ZoneCrossingChunk
{
public:
    using View = ChunkView<Read<WorldTransform>>;

    ZoneCrossingChunk(const View& view) : Chunk(view), Rows(view.Count()) {}
    ZoneCrossingChunk(const View& view, std::uint32_t first, std::uint32_t count)
        : Chunk(view), First(first), Rows(count)
    {
    }

    [[nodiscard]] std::uint32_t Count() const { return Rows; }
    [[nodiscard]] EntityId Entity(std::uint32_t row) const { return Chunk.Entity(First + row); }

    template <typename T>
    [[nodiscard]] std::span<const T> TryRead() const
    {
        const std::span<const T> column = Chunk.template TryRead<T>();
        return column.empty() ? column : column.subspan(First, Rows);
    }

private:
    View Chunk;
    std::uint32_t First = 0;
    std::uint32_t Rows = 0;
};

// Claims the rows of `chunk` whose components the registering module owns.
using ZoneCrossingClassifyFn = void (*)(const ZoneCrossingChunk& chunk, std::span<ZoneCrossingRow> rows);

// How a hunter travels, read from it while it lives as its zone unloads and
// kept with its hunt.
struct ZoneHunterTraits
{
    // The navigation profile it walks on, by gameplay tag name; empty for none.
    std::string Profile;
    // Metres its root stands above its feet.
    float Lift = 0.0f;
    // Metres a second it covers when its ZoneHunt names no speed: its own top speed.
    float Speed = 0.0f;

    friend bool operator==(const ZoneHunterTraits&, const ZoneHunterTraits&) = default;
};

using ZoneHunterTraitsFn = std::optional<ZoneHunterTraits> (*)(const World& world, EntityId hunter);

// Whom `hunter` hunts of `subjects`, each the subject of a streaming focus. An
// invalid id answers that it does not hunt; nullopt leaves the answer to the
// next rule.
using ZoneHuntQuarryFn = std::optional<EntityId> (*)(const World& world, EntityId hunter,
                                                     std::span<const EntityId> subjects);

// Tells `hunter`, just made in a zone that thinks, whom it hunts, so it goes on
// after `quarry` by its own means. False leaves it to the next rule.
using ZoneHuntHandOffFn = bool (*)(World& world, EntityId hunter, EntityId quarry);

// Where a hunter with `traits` stands, its root, after going through `dock`
// into the resident zone beyond it; nullopt when this rule cannot say.
using ZoneLandingFn = std::optional<Vec3d> (*)(const RuntimeWorld& runtime, const DockEndpoint& dock,
                                               const ZoneHunterTraits& traits);

// A World resource: what the modules that move and sense entities tell the zone
// layer, so it reads none of their components. `Crossing` rules all claim and
// the stricter claim holds; HuntHandOff stops at the first rule that acts; every
// other table takes the first answer.
struct ZoneRules
{
    ZoneRuleTable<ZoneCrossingClassifyFn> Crossing;
    ZoneRuleTable<ZoneHunterTraitsFn> HunterTraits;
    ZoneRuleTable<ZoneHuntQuarryFn> HuntQuarry;
    ZoneRuleTable<ZoneHuntHandOffFn> HuntHandOff;
    ZoneRuleTable<ZoneLandingFn> Landing;
};

ZoneRules& EnsureZoneRules(World& world);

// Fills `rows` (one per row of `chunk`) from every crossing rule, then applies
// CrossesZones. False when no row is a candidate.
bool ClassifyZoneCrossings(const World& world, const ZoneRules& rules, const ZoneCrossingChunk& chunk,
                           std::span<ZoneCrossingRow> rows);
// The row `entity` has, classified alone; Unclaimed when it has no WorldTransform.
[[nodiscard]] ZoneCrossingRow ClassifyZoneCrossing(const World& world, const ZoneRules& rules, EntityId entity);
