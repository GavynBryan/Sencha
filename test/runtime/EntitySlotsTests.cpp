#include <core/json/JsonParser.h>
#include <core/logging/LoggingProvider.h>
#include <core/serialization/JsonArchive.h>
#include <logic/EntitySlots.h>
#include <logic/EntitySlotsSerializer.h>
#include <world/identity/PersistentEntityIndex.h>
#include <world/identity/PersistentIdComponent.h>
#include <world/registry/Registry.h>
#include <world/serialization/SceneSerializationContext.h>

#include <gtest/gtest.h>

#include <algorithm>
#include <array>
#include <format>
#include <memory>
#include <string>
#include <utility>

// The slots an entity carries: what is written of them, and whom each copy names.

namespace
{
constexpr PersistentEntityId kGate{ 0x21 };
constexpr PersistentEntityId kLamp{ 0x22 };

struct SlotsScene
{
    Registry Scene;
    World& Entities = Scene.Components;
    LoggingProvider Logging;
    SceneSerializationContext Context{ Logging };
    std::unique_ptr<IComponentSerializer> Serializer = MakeEntitySlotsSerializer();
    EntityId Lever;

    SlotsScene()
    {
        Entities.RegisterComponent<PersistentIdComponent>();
        Entities.RegisterComponent<EntitySlots>();
        Entities.AddResource<PersistentEntityIndex>();
        Lever = Entities.CreateEntity();
    }

    bool Load(const JsonValue& json)
    {
        JsonReadArchive archive(json);
        return Serializer->LoadIntoWorld(archive, Lever, Entities, Context) && archive.Ok();
    }

    JsonValue Save()
    {
        JsonWriteArchive archive;
        EXPECT_TRUE(Serializer->Save(archive, Lever, Entities, Context));
        return archive.TakeValue();
    }

    [[nodiscard]] std::span<const EntitySlot> Slots() const { return EntitySlotsOf(Entities, Lever); }
};

std::string GateAndLamps()
{
    return std::format(R"({{"slots": [{{"key": "gate", "entities": ["{}"]}}, {{"key": "lamps", "entities": ["{}", "{}"]}},
                                      {{"key": "maybe"}}]}})",
                       PersistentEntityIdToString(kGate), PersistentEntityIdToString(kLamp),
                       PersistentEntityIdToString(kGate));
}

std::string WithEntities(std::size_t count)
{
    std::string entities;
    for (std::size_t i = 0; i < count; ++i)
        entities += std::format(R"({}"{}")", i == 0 ? "" : ", ", PersistentEntityIdToString({ 0x100 + i }));
    return std::format(R"({{"slots": [{{"key": "many", "entities": [{}]}}]}})", entities);
}

std::string WithSlots(std::size_t count)
{
    std::string slots;
    for (std::size_t i = 0; i < count; ++i)
        slots += std::format(R"({}{{"key": "s{}"}})", i == 0 ? "" : ", ", i);
    return std::format(R"({{"slots": [{}]}})", slots);
}
} // namespace

TEST(EntitySlots, KeepTheirNamesAndEntitiesThroughASaveAndLoad)
{
    SlotsScene first;
    ASSERT_TRUE(first.Load(*JsonParse(GateAndLamps())));
    SlotsScene second;
    ASSERT_TRUE(second.Load(first.Save()));
    ASSERT_EQ(second.Slots().size(), 3u);
    EXPECT_TRUE(std::ranges::equal(first.Slots(), second.Slots()));
    EXPECT_EQ(second.Slots()[1].Entities[0].Target, kLamp);
    EXPECT_TRUE(second.Slots()[2].Entities.empty());
}

TEST(EntitySlots, ACopyNamesItsOwnMembers)
{
    SlotsScene spawn;
    const EntityId gate = spawn.Entities.CreateEntity();
    const std::array members{ PackageMember{ kGate, gate, {} } };
    spawn.Context.PackageMembers = members;
    ASSERT_TRUE(spawn.Load(*JsonParse(GateAndLamps())));
    EXPECT_EQ(spawn.Slots()[0].Entities[0].Entity, gate);
    EXPECT_FALSE(spawn.Slots()[0].Entities[0].Target.IsValid()) << "it still names what it was copied from";
    EXPECT_EQ(spawn.Slots()[1].Entities[0].Target, kLamp) << "the lamp is not one of the copied entities";
}

TEST(EntitySlots, AreRefusedPastTheirLimitsOrUnderNamesThatWillNotDo)
{
    const std::pair<std::string, bool> forms[] = {
        { WithEntities(kEntitySlotMost), true },
        { WithEntities(kEntitySlotMost + 1), false },
        { WithSlots(kEntitySlotCapacity), true },
        { WithSlots(kEntitySlotCapacity + 1), false },
        { R"({"slots": [{"key": "two words"}]})", false },
        { R"({"slots": [{"key": "gate"}, {"key": "gate"}]})", false },
        { R"({"slots": [{"key": "gate", "entities": ["the gate"]}]})", false },
        { R"({})", true },
    };
    for (const auto& [form, loads] : forms)
    {
        SlotsScene scene;
        EXPECT_EQ(scene.Load(*JsonParse(form)), loads) << form;
    }
}
