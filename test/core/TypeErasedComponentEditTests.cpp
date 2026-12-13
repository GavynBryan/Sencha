#include <ecs/World.h>

#include <gtest/gtest.h>

#include <cstddef>
#include <cstring>
#include <vector>

struct EditTarget { float A = 0.f; int B = 0; };
SENCHA_DECLARE_COMPONENT_TYPE(EditTarget, "test.edit_target");

namespace
{
std::vector<std::byte> Snapshot(const World& w, EntityId e, ComponentId id, std::size_t size)
{
    const void* src = w.GetComponentRaw(e, id);
    std::vector<std::byte> bytes(size);
    std::memcpy(bytes.data(), src, size);
    return bytes;
}
} // namespace

TEST(TypeErasedComponentEdit, RawAccessRoundTripsByComponentId)
{
    World w;
    w.RegisterComponent<EditTarget>();
    const EntityId e = w.CreateEntity();
    w.AddComponent<EditTarget>(e, { 1.5f, 7 });

    const ComponentId id = w.GetComponentIdByType(MakeComponentTypeId("test.edit_target"));
    ASSERT_NE(id, InvalidComponentId);
    ASSERT_NE(std::as_const(w).GetComponentRaw(e, id), nullptr);

    auto* typed = static_cast<const EditTarget*>(std::as_const(w).GetComponentRaw(e, id));
    EXPECT_FLOAT_EQ(typed->A, 1.5f);
    EXPECT_EQ(typed->B, 7);
}

TEST(TypeErasedComponentEdit, SnapshotReplaceRestoreMatchesUndoRedo)
{
    World w;
    w.RegisterComponent<EditTarget>();
    const EntityId e = w.CreateEntity();
    w.AddComponent<EditTarget>(e, { 1.5f, 7 });

    const ComponentId id   = w.GetComponentId<EditTarget>();
    const std::size_t size = w.GetMeta(id)->Size;

    const std::vector<std::byte> before = Snapshot(w, e, id, size);
    EditTarget edited{ 9.0f, 42 };
    std::vector<std::byte> after(size);
    std::memcpy(after.data(), &edited, size);

    ASSERT_TRUE(w.ReplaceComponentRaw(e, id, after.data()));
    EXPECT_FLOAT_EQ(std::as_const(w).TryGet<EditTarget>(e)->A, 9.0f);
    EXPECT_EQ(std::as_const(w).TryGet<EditTarget>(e)->B, 42);

    ASSERT_TRUE(w.ReplaceComponentRaw(e, id, before.data()));
    EXPECT_FLOAT_EQ(std::as_const(w).TryGet<EditTarget>(e)->A, 1.5f);
    EXPECT_EQ(std::as_const(w).TryGet<EditTarget>(e)->B, 7);

    ASSERT_TRUE(w.ReplaceComponentRaw(e, id, after.data()));
    EXPECT_EQ(std::as_const(w).TryGet<EditTarget>(e)->B, 42);
}

TEST(TypeErasedComponentEdit, RawAccessIsNullForAbsentOrInvalidComponent)
{
    World w;
    w.RegisterComponent<EditTarget>();
    const EntityId e = w.CreateEntity();
    EXPECT_EQ(w.GetComponentRaw(e, w.GetComponentId<EditTarget>()), nullptr);
    EXPECT_EQ(w.GetComponentRaw(e, InvalidComponentId), nullptr);
    EXPECT_EQ(std::as_const(w).GetComponentRaw(e, InvalidComponentId), nullptr);
}
