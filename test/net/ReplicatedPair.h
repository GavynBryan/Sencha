#pragma once

#include <ecs/World.h>
#include <ecs/WorldComponentSchema.h>
#include <net/ReplicationChangeStore.h>
#include <net/ReplicationInterpolation.h>
#include <net/ReplicationSnapshot.h>
#include <world/ComponentRegistrar.h>
#include <world/RuntimeComponentSchema.h>
#include <world/RuntimeWorld.h>

#include <gtest/gtest.h>

#include <cstddef>
#include <cstdint>
#include <memory>
#include <span>
#include <vector>

struct ReplicatedTables
{
    ReplicatedTables()
    {
        ComponentRegistrar components(&Schema, nullptr, &Layout);
        RegisterEngineComponents(components);
        Schema.Seal();
        Layout.Seal();
    }

    WorldComponentSchema Schema;
    ReplicationLayout Layout;
};

// Two worlds from one sealed schema, with a snapshot carried between them as
// bytes; see ReplicationSnapshotTests for the harness this is the shape of. The
// authority is a runtime world, with zones and links, when asked for one.
struct ReplicatedPair
{
    explicit ReplicatedPair(bool runtime = false)
        : Runtime(runtime ? std::make_unique<RuntimeWorld>(Tables.Schema) : nullptr)
        , Authority(Runtime != nullptr ? Runtime->Entities() : Plain)
    {
        if (Runtime == nullptr)
            Schema.Apply(Plain);
        Schema.Apply(Client);
    }

    ReplicatedTables Tables;
    WorldComponentSchema& Schema = Tables.Schema;
    ReplicationLayout& Layout = Tables.Layout;
    std::unique_ptr<RuntimeWorld> Runtime;
    World Plain;
    World& Authority;
    World Client;
    ReplicationAuthorityIdentity Identity;
    ReplicationChangeStore Changes;
    std::uint64_t Generation = 0;
    ReplicationPeerState Peer;
    ReplicationClientIdentity ClientIdentity;
    NetSnapshotAck ClientAck;
    std::vector<std::byte> Scratch = std::vector<std::byte>(64 * 1024);

    void Replicate(std::uint64_t tick, INetPrefabSpawner& prefabs, ReplicationInterpolation& interpolation)
    {
        Changes.Update(Authority, Layout, Identity, ++Generation);
        SnapshotWriteRequest write;
        write.Changes = &Changes;
        write.Layout = &Layout;
        write.Peer = &Peer;
        write.Tick = tick;
        write.Sequence = Peer.NextSnapshotSequence();
        const SnapshotWriteResult written = ReplicationWriteSnapshot(write, std::span(Scratch));
        ASSERT_TRUE(written.Ok);

        SnapshotApplyRequest apply;
        apply.Target = &Client;
        apply.Schema = &Schema;
        apply.Layout = &Layout;
        apply.Identity = &ClientIdentity;
        apply.Prefabs = &prefabs;
        apply.Interpolation = &interpolation;
        const SnapshotApplyResult applied =
            ReplicationApplySnapshot(apply, std::span(Scratch).subspan(0, written.BytesWritten));
        ASSERT_TRUE(applied.Ok()) << SnapshotApplyErrorToString(applied.Error);
        if (applied.Complete())
        {
            ClientAck.Observe(applied.Sequence);
            Peer.Acknowledge(ClientAck);
        }
    }

    [[nodiscard]] EntityId Mirror(EntityId authorityEntity) const
    {
        const NetEntityId id = Identity.TryFind(authorityEntity);
        return id.IsValid() ? ClientIdentity.TryResolve(id) : EntityId{};
    }
};
