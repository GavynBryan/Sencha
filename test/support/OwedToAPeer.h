#pragma once

#include <ecs/ComponentTypeId.h>
#include <net/ReplicationChangeStore.h>
#include <net/ReplicationCodec.h>
#include <net/ReplicationImage.h>
#include <net/ReplicationLayout.h>
#include <net/ReplicationSnapshot.h>

#include <gtest/gtest.h>

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <vector>

// What the next snapshot carries of one component of an entity, for a peer that does not own it: the snapshot writer's
// own rule and encoder, without the envelope around them. Nothing where the snapshot would not mention the component.
struct OwedToAPeer
{
    std::vector<std::byte> Bytes;
    std::size_t Bits = 0;
    // A run mask for each element of its lists that are sent, and the same by list, empty for one that is not sent.
    std::vector<std::uint64_t> Elements;
    std::vector<std::vector<std::uint64_t>> Lists;
};

template <typename Component>
[[nodiscard]] OwedToAPeer OwedOf(const ReplicationLayout& layout, const ReplicationChangeStore& changes,
                                 const ReplicationPeerState& peer, NetEntityId entity)
{
    const ReplicatedComponent& component = *layout.Find(ResolveComponentTypeId<Component>());
    const std::vector<ReplicationChangeStore::ComponentState>& components = changes.Find(entity)->Components;
    const auto held = std::ranges::find_if(components, [&](const ReplicationChangeStore::ComponentState& each) {
        return layout.At(each.WireIndex) == &component;
    });
    OwedToAPeer owed;
    if (held == components.end())
    {
        ADD_FAILURE() << component.Name << " is not published";
        return owed;
    }
    const std::uint64_t floor = peer.Floor(entity);
    const std::uint64_t fields = ReplicationOwedFields(component, *held, floor, false, false, &owed.Elements);
    ReplicationImageParts parts;
    EXPECT_TRUE(ReplicationSplitImage(component, held->Bytes, parts));
    owed.Lists.resize(component.Lists.size());
    auto masks = owed.Elements.begin();
    for (std::size_t list = 0; list < component.Lists.size(); ++list)
    {
        if ((fields & (std::uint64_t{ 1 } << (component.Fields.size() + list))) == 0)
            continue;
        const auto end = masks + static_cast<std::ptrdiff_t>(parts.Lists[list].Count);
        owed.Lists[list].assign(masks, end);
        masks = end;
    }
    if (fields == 0 && !ReplicationIntroduces(component, *held, floor, false, false))
        return owed;
    owed.Bytes.resize(ReplicationMaxComponentBits(component) / 8 + 1);
    NetBitWriter writer(owed.Bytes);
    EXPECT_TRUE(ReplicationEncodeComponent(component, held->Bytes, fields, writer, owed.Elements));
    owed.Bits = writer.BitsWritten();
    return owed;
}
