// Two bodies without a pair filter skip the channel rule, which is sound only if the
// default profiles meet wherever the object layers pair. The table is the layer pair
// table as it stood before channels, row by row.

#include <physics/PhysicsTypes.h>

#include <gtest/gtest.h>

#include <array>
#include <string_view>

namespace
{
struct LayerKind
{
    std::string_view Name;
    CollisionFilter Default;
};

// Static, Moving, Character (a mover's sweep), Trigger, LocalCollision, CharacterBody,
// MovingAtLocalCollision, with a sensor in both motions.
constexpr std::array<LayerKind, 8> kKinds = { {
    { "Static", kWorldCollision },
    { "Moving", kPropCollision },
    { "Character", kCharacterCollision },
    { "static Trigger", kWorldCollision },
    { "moving Trigger", kPropCollision },
    { "LocalCollision", kWorldCollision },
    { "CharacterBody", kCharacterCollision },
    { "MovingAtLocalCollision", kPropCollision },
} };

// Rows and columns in kKinds order; both Trigger kinds are the Trigger layer.
constexpr std::array<std::array<bool, 8>, 8> kLayersPaired = { {
    // Sta    Mov    Chr    TrS    TrM    Loc    ChB    MaL
    { false, true, true, false, false, false, false, false },  // Static
    { true, true, true, true, true, false, false, true },      // Moving
    { true, true, false, true, true, false, false, true },     // Character
    { false, true, true, false, false, false, false, true },   // static Trigger
    { false, true, true, false, false, false, false, true },   // moving Trigger
    { false, false, false, false, false, false, false, true }, // LocalCollision
    { false, false, false, false, false, false, false, false }, // CharacterBody
    { false, true, true, true, true, true, false, true },      // MovingAtLocalCollision
} };
} // namespace

TEST(CollisionChannelTable, DefaultProfilesMeetWhereverTheOldLayerTablePairs)
{
    for (std::size_t a = 0; a < kKinds.size(); ++a)
        for (std::size_t b = 0; b < kKinds.size(); ++b)
        {
            ASSERT_EQ(kLayersPaired[a][b], kLayersPaired[b][a]) << "the old table is symmetric";
            EXPECT_TRUE(!kLayersPaired[a][b] || FiltersMeet(kKinds[a].Default, kKinds[b].Default))
                << kKinds[a].Name << " and " << kKinds[b].Name;
        }
}

TEST(CollisionChannelTable, WhatNoLayerPairsStaysApartByChannelToo)
{
    EXPECT_FALSE(FiltersMeet(kWorldCollision, kWorldCollision)) << "static geometry never meets itself";
    EXPECT_FALSE(FiltersMeet(kCharacterCollision, kCharacterCollision)) << "characters pass through each other";
}

TEST(CollisionChannelTable, DefaultQueriesMeetEveryDefaultProfileAndShotsAndSightToo)
{
    for (const CollisionFilter query : { kAnyQuery, kShotQuery, kSightQuery })
        for (const LayerKind& kind : kKinds)
            EXPECT_TRUE(FiltersMeet(query, kind.Default)) << kind.Name;
}
