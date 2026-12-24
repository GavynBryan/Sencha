// Which links Kyusu and the cook advise against because they stand whoever falls into a floor on something else
// (docs/zone/links.md, "Validation").

#include "document/LinkCook.h"

#include <zone/WorldConnectionComponents.h>
#include <zone/WorldLinkValidation.h>
#include <zone/WorldPartitionManifest.h>
#include <zone/WorldTopologyCook.h>

#include <gtest/gtest.h>

#include <algorithm>
#include <cstdint>
#include <iterator>
#include <string>
#include <vector>

namespace
{
constexpr ZoneId kRoom{ 1 };
constexpr ZoneId kHall{ 2 };
constexpr float kWall = 0.0f;
constexpr float kFloor = 90.0f;
constexpr float kCeiling = -90.0f;

struct LinkedWorld
{
    std::vector<AuthoredLinkCookInput> Links;
    std::vector<AuthoredApertureCookInput> Apertures;

    void Join(std::uint64_t link, float pitchA, float pitchB, LinkGravity gravity, std::uint32_t directions)
    {
        const PersistentEntityId a = AddAperture(kRoom, pitchA, 0.0f);
        const PersistentEntityId b = AddAperture(kHall, pitchB, 100.0f);
        WorldLink joined;
        joined.Id = LinkId{ link };
        joined.ZoneA = kRoom;
        joined.ZoneB = kHall;
        joined.EndpointA.Target = a;
        joined.EndpointB.Target = b;
        joined.Gravity = gravity;
        joined.Directions = directions;
        Links.push_back({ .Link = joined, .AuthoredEntity = link });
    }

    PersistentEntityId AddAperture(ZoneId zone, float pitchDegrees, float x)
    {
        const PersistentEntityId id{ Apertures.size() + 1 };
        Apertures.push_back({ .Id = id,
                              .Zone = zone,
                              .Aperture = LinkAperture{ Vec2d{ 1.0f, 1.5f } },
                              .Transform = Transform3f{ Vec3d(x, 0.0f, 0.0f),
                                                        Quatf::FromPitchYawRollDegrees({ pitchDegrees, 0.0f, 0.0f }),
                                                        Vec3d::One() } });
        return id;
    }

    [[nodiscard]] std::vector<ContentRiskRecord> TiltWarnings() const
    {
        WorldPartitionManifest manifest;
        manifest.Zones = { ZoneHeader{ .Id = kRoom, .Name = "Room" }, ZoneHeader{ .Id = kHall, .Name = "Hall" } };
        const std::vector<ZoneId> zones{ kRoom, kHall };
        std::vector<ContentRiskRecord> tilting;
        std::ranges::copy_if(JudgeAuthoredLinks(manifest, {}, Links, Apertures, zones), std::back_inserter(tilting),
                             [](const ContentRiskRecord& record) { return record.RuleId == LinkRule::ArrivesTilted; });
        return tilting;
    }
};

std::vector<std::string> MessagesOf(const std::vector<ContentRiskRecord>& records)
{
    std::vector<std::string> messages;
    std::ranges::transform(records, std::back_inserter(messages), &ContentRiskRecord::Message);
    return messages;
}
}

TEST(LinkTiltWarning, ComesByLinkAndThenEndWhateverOrderTheLinksComeIn)
{
    LinkedWorld world;
    world.Join(0xe2, kFloor, kFloor, LinkGravity::Carried, DockDirectionBoth);
    world.Join(0xe3, kWall, kFloor, LinkGravity::Carried, DockDirectionBoth);
    world.Join(0xe1, kFloor, kWall, LinkGravity::Carried, DockDirectionBoth);
    const std::vector<ContentRiskRecord> warnings = world.TiltWarnings();

    std::vector<std::uint64_t> links;
    std::ranges::transform(warnings, std::back_inserter(links), &ContentRiskRecord::SourceId);
    ASSERT_EQ(links, (std::vector<std::uint64_t>{ 0xe1, 0xe2, 0xe2, 0xe3 }));
    EXPECT_NE(warnings[1].Message.find("end A lies"), std::string::npos) << warnings[1].Message;
    EXPECT_NE(warnings[2].Message.find("end B lies"), std::string::npos) << warnings[2].Message;

    std::ranges::reverse(world.Links);
    std::ranges::reverse(world.Apertures);
    EXPECT_EQ(MessagesOf(world.TiltWarnings()), MessagesOf(warnings));
}

TEST(LinkTiltWarning, IsNeverGivenForALinkThatKeepsGravityOrGoesOneWay)
{
    LinkedWorld world;
    std::uint64_t link = 0;
    const auto everyDirection = { DockDirectionBoth, DockDirectionAToB, DockDirectionBToA };
    for (const float a : { kWall, kFloor, kCeiling, 50.0f, 40.0f })
        for (const float b : { kWall, kFloor, kCeiling, 50.0f, 40.0f })
            for (const std::uint32_t directions : everyDirection)
            {
                world.Join(++link, a, b, LinkGravity::Preserved, directions);
                if (directions != DockDirectionBoth)
                    world.Join(++link, a, b, LinkGravity::Carried, directions);
            }
    EXPECT_EQ(MessagesOf(world.TiltWarnings()), std::vector<std::string>{});
}

TEST(LinkTiltWarning, SaysWhatTheyComeOutStandingOn)
{
    struct Case
    {
        float OtherEnd;
        const char* StandsOn;
    };
    for (const Case c : { Case{ kWall, "a wall" }, Case{ kFloor, "the ceiling" }, Case{ -50.0f, "a slope" } })
    {
        LinkedWorld world;
        world.Join(0xe1, kFloor, c.OtherEnd, LinkGravity::Carried, DockDirectionBoth);
        const std::vector<ContentRiskRecord> warnings = world.TiltWarnings();
        ASSERT_FALSE(warnings.empty()) << c.StandsOn;
        EXPECT_NE(warnings.front().Message.find(std::string("comes out standing on ") + c.StandsOn),
                  std::string::npos)
            << warnings.front().Message;
    }
}
