#include <render/extract/EntityImage.h>

#include <gtest/gtest.h>

#include <cstdint>

namespace
{
constexpr std::uint64_t kTopBit = std::uint64_t{ 1 } << 63;
constexpr LinkId kLink{ 7 };
// Differs from kLink only in the top bit, which a shifted packing would drop.
constexpr LinkId kTopBitLink{ 7 | kTopBit };

struct NamedImage
{
    const char* Name;
    EntityImage Image;
};
} // namespace

TEST(EntityImage, ImagesAreEqualOnlyWhenTheyNameTheSameLinkAndSide)
{
    const NamedImage images[] = {
        { "where it stands", EntityImage::WhereItStands() },
        { "none", EntityImage::None() },
        { "out of link 7's A end", EntityImage::CarriedOutOf(kLink, DockSide::A) },
        { "out of link 7's B end", EntityImage::CarriedOutOf(kLink, DockSide::B) },
        { "out of the top-bit link's A end", EntityImage::CarriedOutOf(kTopBitLink, DockSide::A) },
        { "out of the top-bit link's B end", EntityImage::CarriedOutOf(kTopBitLink, DockSide::B) },
        { "out of the top bit alone's A end", EntityImage::CarriedOutOf(LinkId{ kTopBit }, DockSide::A) },
        { "out of the largest link's B end", EntityImage::CarriedOutOf(LinkId{ UINT64_MAX }, DockSide::B) },
        { "out of the largest link but one's B end",
          EntityImage::CarriedOutOf(LinkId{ UINT64_MAX >> 1 }, DockSide::B) },
    };
    for (const NamedImage& left : images)
        for (const NamedImage& right : images)
            EXPECT_EQ(left.Image == right.Image, &left == &right) << left.Name << " against " << right.Name;
}

// Every eye against every end it can look into: the end of the link it came out of
// leads back to its camera, and any other end is a second hop no half takes.
TEST(EntityImage, AnEyeLookingThroughAnEndStandsInTheImageBeyondIt)
{
    struct Cell
    {
        const char* Eye;
        EntityImage From;
        LinkId Link;
        DockSide Near;
        EntityImage Expected;
    };
    const EntityImage outOfA = EntityImage::CarriedOutOf(kLink, DockSide::A);
    const EntityImage outOfB = EntityImage::CarriedOutOf(kLink, DockSide::B);
    const EntityImage outOfTopA = EntityImage::CarriedOutOf(kTopBitLink, DockSide::A);
    const EntityImage outOfTopB = EntityImage::CarriedOutOf(kTopBitLink, DockSide::B);
    const EntityImage home = EntityImage::WhereItStands();
    const EntityImage none = EntityImage::None();
    const Cell cells[] = {
        { "with its camera", home, kLink, DockSide::A, outOfB },
        { "with its camera", home, kLink, DockSide::B, outOfA },
        { "with its camera", home, kTopBitLink, DockSide::A, outOfTopB },
        { "with its camera", home, kTopBitLink, DockSide::B, outOfTopA },

        { "out of link 7's B end", outOfB, kLink, DockSide::B, home },
        { "out of link 7's B end", outOfB, kLink, DockSide::A, none },
        { "out of link 7's B end", outOfB, kTopBitLink, DockSide::A, none },
        { "out of link 7's B end", outOfB, kTopBitLink, DockSide::B, none },

        { "out of link 7's A end", outOfA, kLink, DockSide::A, home },
        { "out of link 7's A end", outOfA, kLink, DockSide::B, none },
        { "out of link 7's A end", outOfA, kTopBitLink, DockSide::A, none },
        { "out of link 7's A end", outOfA, kTopBitLink, DockSide::B, none },

        { "out of the top-bit link's B end", outOfTopB, kTopBitLink, DockSide::B, home },
        { "out of the top-bit link's B end", outOfTopB, kTopBitLink, DockSide::A, none },
        { "out of the top-bit link's B end", outOfTopB, kLink, DockSide::A, none },
        { "out of the top-bit link's B end", outOfTopB, kLink, DockSide::B, none },

        { "past two links", none, kLink, DockSide::A, none },
        { "past two links", none, kLink, DockSide::B, none },
        { "past two links", none, kTopBitLink, DockSide::A, none },
        { "past two links", none, kTopBitLink, DockSide::B, none },
    };
    for (const Cell& cell : cells)
        EXPECT_EQ(ImageSeenThrough(cell.From, cell.Link, cell.Near), cell.Expected)
            << "eye " << cell.Eye << ", into link " << (cell.Link == kLink ? "7" : "7 with the top bit") << "'s "
            << (cell.Near == DockSide::A ? "A" : "B") << " end";
}
