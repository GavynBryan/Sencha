#include "../support/WalledRooms.h"

#include <assets/cook/AcousticBake.h>
#include <spatial/acoustic/AcousticZoneFile.h>

#include <gtest/gtest.h>

#include <algorithm>
#include <array>
#include <functional>
#include <limits>
#include <ostream>
#include <span>
#include <string>
#include <utility>
#include <vector>

using namespace WalledRooms;

namespace
{
    constexpr float kNotANumber = std::numeric_limits<float>::quiet_NaN();

    // Two rooms and their doorway, the first half of its surfaces of wood.
    AcousticZoneFile RoomsFile()
    {
        const Level level = TwoRooms(std::array{ kDoor });
        std::vector<std::uint8_t> materials(level.Triangles.size(), 0);
        std::fill_n(materials.begin(), materials.size() / 2, std::uint8_t{ 1 });
        TriangleBvh geometry;
        geometry.Build(level.Triangles);
        const auto own = static_cast<std::uint32_t>(level.Triangles.size());
        AcousticBakeResult result = BakeAcousticZone(
            { .Geometry = geometry, .OwnTriangleCount = own, .Materials = materials, .Zone = level.Bounds() }, {});
        return { .Zone = std::move(result.Zone), .SurfaceNames = { "", "Surface.Wood" } };
    }

    // Gives the first cell of its kind another value.
    void PointCell(AcousticZoneFile& file, AcousticCellKind kind, std::uint32_t value)
    {
        *std::ranges::find(file.Zone.Cells.Cells, kind, &AcousticCell::Kind) = AcousticCell(kind, value);
    }

    void MoveATriangle(AcousticZoneFile& file, const Vec3d& to)
    {
        const std::span<const Triangle3d> source = file.Zone.Surfaces.Triangles();
        std::vector<Triangle3d> triangles(source.begin(), source.end());
        triangles.back().V1 = to;
        file.Zone.Surfaces.Build(std::move(triangles));
    }

    struct Damage
    {
        const char* Name;
        std::function<void(AcousticZoneFile&)> Do;
        const char* Reason;
    };

    void PrintTo(const Damage& damage, std::ostream* out) { *out << damage.Name; }

    constexpr const char* kLattice = "lattice";
    constexpr const char* kTree = "not one tree";
    constexpr const char* kCells = "a node or an air point it does not hold";
    constexpr const char* kNode = "node with no place";
    constexpr const char* kOpening = "opening";
    constexpr const char* kSurface = "surface";

    const std::vector<Damage>& Damages()
    {
        using File = AcousticZoneFile;
        static const std::vector<Damage> damages = {
            { "AZonePastWhereItsCellsCanBeWalked",
              [](File& file) {
                  file.Zone.Cells.Lattice.Zone = Aabb3d::FromMinMax(Vec3d(-3e38f, 0.0f, 0.0f), Vec3d(3e38f, 1.0f, 1.0f));
                  file.Zone.Cells.Lattice.Step = 3e38f;
              },
              kLattice },
            { "MoreNodesThanAZoneMayHave",
              [](File& file) { file.Zone.Nodes.resize(kMaxAcousticNodes + 1, file.Zone.Nodes.front()); }, "more nodes" },
            { "StepOfZero", [](File& file) { file.Zone.Cells.Lattice.Step = 0.0f; }, kLattice },
            { "StepThatIsNoNumber", [](File& file) { file.Zone.Cells.Lattice.Step = kNotANumber; }, kLattice },
            { "ZoneInsideOut", [](File& file) { file.Zone.Cells.Lattice.Zone.Min.X = 1e6f; }, kLattice },
            { "ZoneWiderThanItsCells", [](File& file) { file.Zone.Cells.Lattice.Zone.Max.X = 1e6f; }, kLattice },
            { "MoreLevelsThanStepsCanCount", [](File& file) { file.Zone.Cells.Lattice.Levels = 31; }, kLattice },
            { "NoCells", [](File& file) { file.Zone.Cells.Cells.clear(); }, kTree },
            { "ChildrenPastTheEnd", [](File& file) { PointCell(file, AcousticCellKind::Divided, AcousticCell::kMaxValue); }, kTree },
            { "ACellItsOwnChild", [](File& file) { PointCell(file, AcousticCellKind::Divided, 0); }, kTree },
            { "TwoCellsShareChildren",
              [](File& file) { file.Zone.Cells.Cells[2] = file.Zone.Cells.Cells[1] = AcousticCell(AcousticCellKind::Divided, 9); }, kTree },
            { "ACellNoneReaches", [](File& file) { file.Zone.Cells.Cells.emplace_back(); }, kTree },
            { "HalvedPastTheSmallest",
              [](File& file) { file.Zone.Cells.Lattice.Levels = 0; file.Zone.Cells.Lattice.Step = 100.0f; }, kTree },
            { "ClearCellOfNoNode", [](File& file) { PointCell(file, AcousticCellKind::Clear, 2); }, kCells },
            { "TouchedCellPastTheLists",
              [](File& file) { PointCell(file, AcousticCellKind::Touched, static_cast<std::uint32_t>(file.Zone.Cells.FirstAirPoint.size() - 1)); },
              kCells },
            { "NoAirPointLists", [](File& file) { file.Zone.Cells.FirstAirPoint.clear(); }, kCells },
            { "AirPointListsOutOfOrder", [](File& file) { file.Zone.Cells.FirstAirPoint[1] = UINT32_MAX; }, kCells },
            { "FewerAirPointsThanListed", [](File& file) { file.Zone.Cells.AirPoints.pop_back(); }, kCells },
            { "AirPointOfNoNode", [](File& file) { file.Zone.Cells.AirPoints[0].Node = kNoAcousticNode; }, kCells },
            { "AirPointNowhere", [](File& file) { file.Zone.Cells.AirPoints[0].Position.Y = kNotANumber; }, kCells },
            { "NodeNowhere", [](File& file) { file.Zone.Nodes[1].Centre.X = kNotANumber; }, kNode },
            { "NodeInsideOut", [](File& file) { file.Zone.Nodes[1].Bounds = { { 1.0f, 1.0f, 1.0f }, {} }; }, kNode },
            { "OpeningOfNoNode", [](File& file) { file.Zone.Openings[0].NodeB = 2; }, kOpening },
            { "OpeningOntoItself", [](File& file) { file.Zone.Openings[0].NodeB = file.Zone.Openings[0].NodeA; }, kOpening },
            { "OpeningNowhere",
              [](File& file) { file.Zone.Openings[0].Frame.Origin.Z = std::numeric_limits<float>::infinity(); }, kOpening },
            { "OpeningOfNoSize", [](File& file) { file.Zone.Openings[0].Area = kNotANumber; }, kOpening },
            { "OpeningOfNegativeDepth", [](File& file) { file.Zone.Openings[0].Depth = -1.0f; }, kOpening },
            { "SurfaceOfNoKind", [](File& file) { file.Zone.SurfaceMaterials[0] = 2; }, kSurface },
            { "MoreKindsThanSurfaces", [](File& file) { file.Zone.SurfaceMaterials.resize(1000); }, kSurface },
            { "NoPlaceForTheUnnamed", [](File& file) { file.SurfaceNames[0] = "Surface.Stone"; }, kSurface },
            { "SurfaceNowhere", [](File& file) { MoveATriangle(file, { 0.0f, kNotANumber, 0.0f }); }, kSurface },
        };
        return damages;
    }

    class DamagedAcousticZoneFile : public testing::TestWithParam<Damage>
    {
    };
}

TEST(AcousticZoneFile, ComesBackAsItWas)
{
    const AcousticZoneFile file = RoomsFile();
    const std::vector<std::byte> bytes = EncodeAcousticZoneFile(file);
    AcousticZoneFile read;
    std::string error;
    ASSERT_TRUE(DecodeAcousticZoneFile(bytes, read, &error)) << error;

    EXPECT_EQ(EncodeAcousticZoneFile(read), bytes);
    EXPECT_EQ(read.SurfaceNames, file.SurfaceNames);
    EXPECT_EQ(read.Zone.OwnSurfaceCount, file.Zone.OwnSurfaceCount);
    for (const Vec3d& place : { Vec3d(1.0f, 1.5f, 1.0f), Vec3d(5.95f, 1.0f, 3.0f), Vec3d(11.0f, 1.5f, 5.0f) })
        EXPECT_EQ(FindAcousticNode(read.Zone, place), FindAcousticNode(file.Zone, place));
}

TEST(AcousticZoneFile, RefusesEveryFileCutShortOrChanged)
{
    std::vector<std::byte> bytes = EncodeAcousticZoneFile(RoomsFile());
    AcousticZoneFile read;
    for (const std::size_t length : { std::size_t{ 0 }, std::size_t{ 7 }, bytes.size() / 2, bytes.size() - 1 })
        EXPECT_FALSE(DecodeAcousticZoneFile(std::span(bytes).first(length), read)) << length;
    bytes[bytes.size() / 2] ^= std::byte{ 1 };
    std::string error;
    EXPECT_FALSE(DecodeAcousticZoneFile(bytes, read, &error));
    EXPECT_FALSE(error.empty());
    EXPECT_TRUE(read.Zone.Nodes.empty());
}

TEST_P(DamagedAcousticZoneFile, IsRefusedWithAReason)
{
    AcousticZoneFile file = RoomsFile();
    GetParam().Do(file);
    AcousticZoneFile read;
    std::string error;
    EXPECT_FALSE(DecodeAcousticZoneFile(EncodeAcousticZoneFile(file), read, &error));
    EXPECT_NE(error.find(GetParam().Reason), std::string::npos) << error;
    EXPECT_TRUE(read.Zone.Cells.Cells.empty());
}

INSTANTIATE_TEST_SUITE_P(Each, DamagedAcousticZoneFile, testing::ValuesIn(Damages()),
                         [](const testing::TestParamInfo<Damage>& each) { return std::string(each.param.Name); });
