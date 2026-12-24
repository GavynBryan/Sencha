#include <logic/ResponseMemory.h>

#include <ecs/World.h>
#include <world/serialization/RemainingTicks.h>

#include <algorithm>
#include <optional>
#include <string>
#include <string_view>
#include <utility>

namespace
{
constexpr std::string_view kInstigator = "instigator";
constexpr std::string_view kTurn = "turn";

// By identity where either has one, so that whoever comes back under it is the same.
bool IsSameInstigator(const PersistableRef& a, const PersistableRef& b)
{
    return a.Target.IsValid() || b.Target.IsValid() ? a.Target == b.Target : a.Entity == b.Entity;
}

std::uint64_t WholeNumber(const JsonValue& from, std::string_view key)
{
    const JsonValue* number = from.Find(key);
    return number != nullptr && number->IsNumber() && number->AsNumber() > 0.0
        ? static_cast<std::uint64_t>(number->AsNumber())
        : 0;
}

JsonValue WithTurn(JsonValue occurrence, std::uint64_t turn, std::uint64_t remaining)
{
    occurrence.AsObject().emplace_back(std::string(kTurn), static_cast<double>(turn));
    if (remaining != 0)
        occurrence.AsObject().emplace_back(std::string(kRemainingTicks), static_cast<double>(remaining));
    return occurrence;
}

// Nothing for one that holds back somebody who cannot come back.
std::optional<JsonValue> SavedCooldown(const ResponseCooldown& cooldown, std::int64_t now)
{
    const std::int64_t remaining = static_cast<std::int64_t>(cooldown.Until) - now;
    if (remaining <= 0 || (cooldown.Instigator.Entity.IsValid() && !cooldown.Instigator.Target.IsValid()))
        return std::nullopt;
    JsonValue::Object saved;
    saved.emplace_back(std::string(kRemainingTicks), static_cast<double>(remaining));
    if (cooldown.Instigator.Target.IsValid())
        saved.emplace_back(std::string(kInstigator), PersistentEntityIdToString(cooldown.Instigator.Target));
    return saved;
}

void SaveWaiting(const ResponseMemory& memory, const World& world, EntityId entity, std::uint64_t keyHash,
                 JsonValue::Array& out)
{
    std::uint64_t turn = 0;
    for (const LoadedResponse& loaded : memory.Loaded)
    {
        turn = std::max(turn, loaded.Turn + 1);
        if (loaded.Recipient == entity && loaded.KeyHash == keyHash)
            out.push_back(WithTurn(SavedFormOfOccurrence(*loaded.Recalled.Occurrence, loaded.Recalled.Source, world),
                                   loaded.Turn, loaded.RemainingTicks));
    }
    for (const std::vector<WaitingResponse>* list : { &memory.Asleep, &memory.Waiting })
        for (const WaitingResponse& waiting : *list)
        {
            const std::uint64_t at = turn++;
            if (waiting.Recipient != entity || waiting.KeyHash != keyHash || !waiting.Occurrence)
                continue;
            out.push_back(WithTurn(SavedFormOfOccurrence(*waiting.Occurrence, waiting.Source, world), at,
                                   static_cast<std::uint64_t>(std::max<std::int64_t>(waiting.Tick - memory.Tick, 0))));
        }
}
} // namespace

bool ResponseMemory::IsCooling(EntityId recipient, std::uint64_t keyHash, const PersistableRef& instigator,
                               std::uint64_t tick) const
{
    const auto found = Cooling.find(recipient);
    return found != Cooling.end() && std::ranges::any_of(found->second, [&](const ResponseCooldown& cooldown) {
        return cooldown.Until > tick && cooldown.KeyHash == keyHash && IsSameInstigator(cooldown.Instigator, instigator);
    });
}

void ResponseMemory::Cool(EntityId recipient, const ResponseCooldown& cooldown)
{
    std::vector<ResponseCooldown>& cooling = Cooling[recipient];
    const auto found = std::ranges::find_if(cooling, [&](const ResponseCooldown& other) {
        return other.KeyHash == cooldown.KeyHash && IsSameInstigator(other.Instigator, cooldown.Instigator);
    });
    if (found != cooling.end())
        *found = cooldown;
    else
        cooling.push_back(cooldown);
}

void ResponseMemory::Forget(EntityId entity)
{
    std::erase_if(Waiting, [&](const WaitingResponse& waiting) { return waiting.Recipient == entity; });
    std::erase_if(Asleep, [&](const WaitingResponse& waiting) { return waiting.Recipient == entity; });
    std::erase_if(Loaded, [&](const LoadedResponse& loaded) { return loaded.Recipient == entity; });
    Cooling.erase(entity);
}

void ResponseMemory::Clear()
{
    Waiting.clear();
    Asleep.clear();
    Loaded.clear();
    Cooling.clear();
    Remembering.clear();
}

ResponseMemory& ResponseMemoryOf(World& world)
{
    ResponseMemory* memory = world.TryGetResource<ResponseMemory>();
    return memory != nullptr ? *memory : world.AddResource<ResponseMemory>();
}

SavedResponseMemory SaveResponseMemory(const World& world, EntityId entity, std::uint64_t keyHash)
{
    SavedResponseMemory saved;
    const ResponseMemory* memory = world.TryGetResource<ResponseMemory>();
    if (memory == nullptr)
        return saved;
    if (const auto cooling = memory->Cooling.find(entity); cooling != memory->Cooling.end())
        for (const ResponseCooldown& cooldown : cooling->second)
            if (cooldown.KeyHash == keyHash)
                if (std::optional<JsonValue> one = SavedCooldown(cooldown, memory->Tick))
                    saved.Cooling.push_back(std::move(*one));
    SaveWaiting(*memory, world, entity, keyHash, saved.Waiting);
    return saved;
}

bool LoadResponseMemory(World& world, EntityId entity, std::uint64_t keyHash, const SavedResponseMemory& saved)
{
    ResponseMemory& memory = ResponseMemoryOf(world);
    bool any = false;
    for (const JsonValue& cooldown : saved.Cooling)
    {
        const std::uint64_t remaining = WholeNumber(cooldown, kRemainingTicks);
        if (remaining == 0)
            continue;
        const JsonValue* instigator = cooldown.Find(kInstigator);
        const PersistentEntityId whose = instigator != nullptr && instigator->IsString()
            ? PersistentEntityIdFromString(instigator->AsString()).value_or(PersistentEntityId{})
            : PersistentEntityId{};
        memory.Cool(entity, { .KeyHash = keyHash,
                              .Instigator = { .Entity = {}, .Target = whose },
                              .Until = static_cast<std::uint64_t>(memory.Tick + static_cast<std::int64_t>(remaining)) });
        any = true;
    }
    for (const JsonValue& waiting : saved.Waiting)
    {
        RecalledOccurrence recalled = OccurrenceFromSavedForm(waiting, memory.Recalled, world);
        if (!recalled.Occurrence)
            continue;
        memory.Loaded.push_back({ .Recipient = entity,
                                  .KeyHash = keyHash,
                                  .Recalled = std::move(recalled),
                                  .Turn = WholeNumber(waiting, kTurn),
                                  .RemainingTicks = WholeNumber(waiting, kRemainingTicks) });
        any = true;
    }
    return any;
}
