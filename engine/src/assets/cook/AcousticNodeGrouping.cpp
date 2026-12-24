#include "AcousticNodeGrouping.h"

#include <jobs/ForEachIndex.h>
#include <math/geometry/3d/OrthonormalBasis.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <numeric>
#include <tuple>

namespace
{
    constexpr std::uint32_t kNoPiece = UINT32_MAX;

    // A piece reaches this many times the clearance at its widest place.
    constexpr float kPieceReach = 2.0f;

    // Pairs of places tried between two regions, and the share of them that must
    // see each other for the two to be one.
    constexpr std::uint32_t kPairs = 48;
    constexpr float kSeenShare = 0.7f;

    // How wide a border is, against the smaller region, for a pillar in it to be a
    // thing in the way and not the wall beside a doorway.
    constexpr float kWideBorder = 0.5f;

    // How far off the straight line, as shares of its length, two places may look
    // past an obstacle in a wide border and still count as seeing each other.
    constexpr std::array<float, 2> kLookAround = { 0.1f, 0.2f };

    // What two regions see of each other is measured again once they have grown this much.
    constexpr double kGrownEnough = 1.1;

    // A region whose border is as wide as itself is part of what lies across it. So is one of
    // fewer cubic metres than somebody could stand in, which is no node when it is sealed.
    constexpr float kOpenBorder = 1.0f;
    constexpr double kSmallestPlace = 1.0;

    struct Region
    {
        std::vector<std::uint32_t> Points;
        std::vector<double> VolumeUpTo;  // the volume of the points so far, one for each

        [[nodiscard]] double Volume() const { return VolumeUpTo.empty() ? 0.0 : VolumeUpTo.back(); }

        void Append(const Region& other)
        {
            const double before = Volume();
            Points.insert(Points.end(), other.Points.begin(), other.Points.end());
            for (const double volume : other.VolumeUpTo)
                VolumeUpTo.push_back(before + volume);
        }
    };

    struct Border
    {
        std::uint32_t A = 0;
        std::uint32_t B = 0;
        float Area = 0.0f;        // that is open
        float PartedArea = 0.0f;  // that a parting stands in
        float Openness = 0.0f;  // its area against the size of the smaller region
        float Seen = 0.0f;      // the share of tried pairs that see each other
        double SeenVolume = 0.0;  // of both regions, when Seen was measured

        // A parting that leaves most of the border open, as a door in the middle of a room does, parts nothing.
        [[nodiscard]] bool IsParted() const { return PartedArea > Area; }
    };

    struct Merge
    {
        std::uint32_t Into = 0;
        std::uint32_t From = 0;
    };

    class RegionMerger
    {
    public:
        RegionMerger(const AirGraph& graph, const DividedCells& cells, const TriangleBvh& geometry, JobSystem* jobs,
                     std::span<const std::uint32_t> pieceOfPoint, std::uint32_t pieceCount)
            : Graph(graph), Cells(cells), Geometry(geometry), Jobs(jobs), Regions(pieceCount)
        {
            for (std::uint32_t point = 0; point < pieceOfPoint.size(); ++point)
            {
                Region& region = Regions[pieceOfPoint[point]];
                const double before = region.Volume();
                region.Points.push_back(point);
                region.VolumeUpTo.push_back(before + graph.Points[point].Volume);
            }
            for (const AirJoin& join : graph.Joins)
            {
                const bool open = join.Parting == kNoParting;
                Borders.push_back({ .A = pieceOfPoint[join.A], .B = pieceOfPoint[join.B],
                                    .Area = open ? join.Area : 0.0f, .PartedArea = open ? 0.0f : join.Area });
            }
            RenewBorders();
        }

        // Joins the pair most open to each other first, until no pair sees enough.
        void MergeWhatIsSeen()
        {
            for (;;)
            {
                ForEachIndex(Jobs, static_cast<std::uint32_t>(Borders.size()), 1, [&](std::uint32_t i)
                {
                    Border& border = Borders[i];
                    const double volume = Regions[border.A].Volume() + Regions[border.B].Volume();
                    if (volume <= border.SeenVolume * kGrownEnough)
                        return;
                    border.Seen = SeenShare(border);
                    border.SeenVolume = volume;
                });
                const auto rank = [](const Border& border) { return border.Seen * std::min(border.Openness, 1.0f); };
                const auto may = [](const Border& border) { return !border.IsParted() && border.Seen >= kSeenShare; };
                if (!MergeAcross(ChooseMerges(rank, may)))
                    return;
            }
        }

        // Gives what is left over behind furniture and inside thick doorways to what it opens onto.
        void MergeWhatIsOpen()
        {
            const auto rank = [](const Border& border) { return std::pair(border.Openness, border.Area); };
            const auto may = [this](const Border& border)
            {
                return !border.IsParted()
                    && (border.Openness >= kOpenBorder
                        || std::min(Regions[border.A].Volume(), Regions[border.B].Volume()) < kSmallestPlace);
            };
            while (MergeAcross(ChooseMerges(rank, may)))
                continue;
        }

        [[nodiscard]] std::vector<std::uint32_t> RegionOfPoint() const
        {
            std::vector<std::uint32_t> regionOf(Graph.Points.size());
            for (std::uint32_t i = 0; i < Regions.size(); ++i)
                for (const std::uint32_t point : Regions[i].Points)
                    regionOf[point] = i;
            return regionOf;
        }

    private:
        [[nodiscard]] bool SmallerIsA(const Border& border) const
        {
            return Regions[border.A].Volume() < Regions[border.B].Volume();
        }

        // Each region chooses its highest ranked border, and two that choose the same one merge. A
        // region too small to change what a larger one sees need not be its choice.
        template <typename Rank, typename May>
        std::vector<Merge> ChooseMerges(const Rank& rank, const May& may) const
        {
            std::vector<std::uint32_t> choice(Regions.size(), kNoPiece);
            const auto offer = [&](std::uint32_t region, std::uint32_t border)
            {
                // Borders are in order, so the first of equals stands.
                if (choice[region] == kNoPiece || rank(Borders[border]) > rank(Borders[choice[region]]))
                    choice[region] = border;
            };
            for (std::uint32_t i = 0; i < Borders.size(); ++i)
                if (may(Borders[i]))
                {
                    offer(Borders[i].A, i);
                    offer(Borders[i].B, i);
                }
            std::vector<bool> joinsAnother(Regions.size(), false);
            std::vector<Merge> merges;
            for (std::uint32_t i = 0; i < Borders.size(); ++i)
            {
                const auto [into, from] = SmallerIsA(Borders[i]) ? Merge{ Borders[i].B, Borders[i].A }
                                                                 : Merge{ Borders[i].A, Borders[i].B };
                const bool slight = Regions[from].Volume() < Regions[into].Volume() * (kGrownEnough - 1.0);
                if (choice[from] != i || (choice[into] != i && !slight))
                    continue;
                merges.push_back({ into, from });
                joinsAnother[from] = true;
            }
            // One that joins another this round takes nothing in until the next.
            std::erase_if(merges, [&](const Merge& merge) { return joinsAnother[merge.Into]; });
            return merges;
        }

        bool MergeAcross(const std::vector<Merge>& merges)
        {
            std::vector<std::uint32_t> now(Regions.size());
            std::iota(now.begin(), now.end(), 0u);
            for (const Merge& merge : merges)
            {
                Regions[merge.Into].Append(Regions[merge.From]);
                Regions[merge.From] = {};
                now[merge.From] = merge.Into;
            }
            for (Border& border : Borders)
            {
                border.A = now[border.A];
                border.B = now[border.B];
            }
            RenewBorders();
            return !merges.empty();
        }

        // One border for each pair of regions that meet, in order.
        void RenewBorders()
        {
            std::erase_if(Borders, [](const Border& border) { return border.A == border.B; });
            for (Border& border : Borders)
                if (border.A > border.B)
                    std::swap(border.A, border.B);
            std::ranges::stable_sort(Borders, {}, [](const Border& border) { return std::pair(border.A, border.B); });
            std::size_t kept = 0;
            for (const Border& border : Borders)
            {
                if (kept == 0 || Borders[kept - 1].A != border.A || Borders[kept - 1].B != border.B)
                {
                    Borders[kept++] = border;
                    continue;
                }
                // What was measured over more of the two regions stands for both.
                const float area = Borders[kept - 1].Area + border.Area;
                const float partedArea = Borders[kept - 1].PartedArea + border.PartedArea;
                if (border.SeenVolume > Borders[kept - 1].SeenVolume)
                    Borders[kept - 1] = border;
                Borders[kept - 1].Area = area;
                Borders[kept - 1].PartedArea = partedArea;
            }
            Borders.resize(kept);
            for (Border& border : Borders)
            {
                const double smaller = std::min(Regions[border.A].Volume(), Regions[border.B].Volume());
                const double width = std::cbrt(smaller);
                border.Openness = static_cast<float>(border.Area / std::max(width * width, 1e-6));
            }
        }

        // Each place tried takes four spreads: one for which air point, three for where in its cell.
        static constexpr std::uint32_t kSpreadsOfPlace = 4;
        static constexpr std::uint32_t kPlaceInA = 0;
        static constexpr std::uint32_t kPlaceInB = kPlaceInA + kSpreadsOfPlace;

        // The `draw`th of a spread of numbers in [0, 1), a different spread for each `stream`.
        static double Spread(std::uint32_t draw, std::uint32_t stream)
        {
            // Fractional parts of square roots of primes.
            constexpr std::array<double, 2 * kSpreadsOfPlace> kStrides = { 0.41421356237309515, 0.7320508075688772, 0.2360679774997898,
                                                         0.6457513110645907,  0.3166247903553998, 0.6055512754639891,
                                                         0.12310562561766059, 0.358898943540674 };
            const double value = 0.5 + static_cast<double>(draw + 1) * kStrides[stream];
            return value - std::floor(value);
        }

        // A place in the region's air, as likely in any part of it as its volume.
        [[nodiscard]] Vec3d PlaceIn(const Region& region, std::uint32_t draw, std::uint32_t firstStream) const
        {
            const double at = Spread(draw, firstStream) * region.Volume();
            const auto found = std::ranges::upper_bound(region.VolumeUpTo, at);
            const auto index = std::min(found - region.VolumeUpTo.begin(), std::ssize(region.Points) - 1);
            const AirPoint& point = Graph.Points[region.Points[static_cast<std::size_t>(index)]];
            if (Cells.Cells.Cells[point.Cell].Kind() != AcousticCellKind::Clear)
                return point.Position;
            const Aabb3d bounds = Cells.Cells.Lattice.BoundsOf(Cells.Cubes[point.Cell]);
            Vec3d place = bounds.Min;
            for (int axis = 0; axis < 3; ++axis)
                place[axis] += bounds.Size()[axis]
                             * static_cast<float>(Spread(draw, firstStream + 1 + static_cast<std::uint32_t>(axis)));
            return place;
        }

        [[nodiscard]] bool SeesPastObstacle(const Vec3d& from, const Vec3d& to) const
        {
            const Vec3d middle = (from + to) * 0.5f;
            const float length = Vec3d::Distance(from, to);
            const auto [across, along] = OrthonormalBasisOf((to - from) / length);
            for (const float share : kLookAround)
                for (const Vec3d& aside : { across, -across, along, -along })
                {
                    const Vec3d corner = middle + aside * (length * share);
                    if (!Geometry.AirSegmentOccluded(from, corner) && !Geometry.AirSegmentOccluded(corner, to))
                        return true;
                }
            return false;
        }

        // Zero as soon as too few pairs are left to reach kSeenShare.
        [[nodiscard]] float SeenShare(const Border& border) const
        {
            const Region& a = Regions[border.A];
            const Region& b = Regions[border.B];
            const bool wide = border.Openness >= kWideBorder;
            constexpr auto kMayMiss = static_cast<std::uint32_t>(static_cast<float>(kPairs) * (1.0f - kSeenShare));
            std::uint32_t missed = 0;
            for (std::uint32_t draw = 0; draw < kPairs; ++draw)
            {
                const Vec3d from = PlaceIn(a, draw, kPlaceInA);
                const Vec3d to = PlaceIn(b, draw, kPlaceInB);
                const bool seen = !Geometry.AirSegmentOccluded(from, to) || (wide && SeesPastObstacle(from, to));
                if (!seen && ++missed > kMayMiss)
                    return 0.0f;
            }
            return static_cast<float>(kPairs - missed) / static_cast<float>(kPairs);
        }

        const AirGraph& Graph;
        const DividedCells& Cells;
        const TriangleBvh& Geometry;
        JobSystem* Jobs;
        std::vector<Region> Regions;
        std::vector<Border> Borders;
    };

    // Pieces that grow from the widest places down, each place following its widest neighbour, so
    // two meet where the air is narrowest. Each sees all of itself from its widest place.
    std::vector<std::uint32_t> GrowPieces(const AirGraph& graph, const TriangleBvh& geometry, std::uint32_t& pieceCount)
    {
        std::vector<std::uint32_t> widestFirst(graph.Points.size());
        std::iota(widestFirst.begin(), widestFirst.end(), 0u);
        std::ranges::stable_sort(widestFirst, std::ranges::greater{}, [&](std::uint32_t point)
                                 { return graph.Points[point].Clearance; });

        std::vector<std::uint32_t> pieceOf(graph.Points.size(), kNoPiece);
        std::vector<std::uint32_t> seeds;
        std::vector<std::uint32_t> refused;
        const auto reaches = [&](const AirPoint& seed, const Vec3d& position)
        {
            return Vec3d::Distance(seed.Position, position) <= seed.Clearance * kPieceReach
                && !geometry.AirSegmentOccluded(seed.Position, position);
        };
        for (const std::uint32_t point : widestFirst)
        {
            const Vec3d& position = graph.Points[point].Position;
            std::uint32_t best = kNoPiece;
            float widest = 0.0f;
            refused.clear();
            for (const AirNeighbour& neighbour : graph.NeighboursOf(point))
            {
                const std::uint32_t piece = pieceOf[neighbour.Point];
                const float clearance = graph.Points[neighbour.Point].Clearance;
                if (piece == kNoPiece || clearance <= widest || std::ranges::find(refused, piece) != refused.end())
                    continue;
                if (piece != best && !reaches(graph.Points[seeds[piece]], position))
                {
                    refused.push_back(piece);
                    continue;
                }
                best = piece;
                widest = clearance;
            }
            if (best == kNoPiece)
            {
                best = static_cast<std::uint32_t>(seeds.size());
                seeds.push_back(point);
            }
            pieceOf[point] = best;
        }
        pieceCount = static_cast<std::uint32_t>(seeds.size());
        return pieceOf;
    }

    struct RegionFace
    {
        std::uint32_t Region = 0;
        float Area = 0.0f;  // square metres across which a point is open to it
    };

    // The region that takes up most of the point's surroundings, by the area it is open to them.
    std::uint32_t RegionAround(const AirGraph& graph, std::uint32_t point, const std::vector<std::uint32_t>& regionOf)
    {
        // More than rounding, so that every move shortens a border and moves come to an end.
        constexpr float kWider = 1e-3f;
        std::vector<RegionFace> openTo = { { regionOf[point], 0.0f } };
        for (const AirNeighbour& neighbour : graph.NeighboursOf(point))
        {
            const std::uint32_t region = regionOf[neighbour.Point];
            const auto known = std::ranges::find(openTo, region, &RegionFace::Region);
            if (known == openTo.end())
                openTo.push_back({ region, neighbour.Area });
            else
                known->Area += neighbour.Area;
        }
        const auto widest = std::ranges::max_element(openTo, {}, &RegionFace::Area);
        return widest->Area > openTo.front().Area * (1.0f + kWider) ? widest->Region : regionOf[point];
    }

    // Moves points across borders wherever that makes the border smaller, until none does. What a
    // region holds beyond a doorway goes back, and the border ends up in the doorway.
    void ShrinkBorders(const AirGraph& graph, std::vector<std::uint32_t>& regionOf)
    {
        for (bool moved = true; moved;)
        {
            moved = false;
            for (std::uint32_t point = 0; point < regionOf.size(); ++point)
            {
                const std::uint32_t around = RegionAround(graph, point, regionOf);
                moved = moved || around != regionOf[point];
                regionOf[point] = around;
            }
        }
    }

    // Numbers the regions in order, without sealed ones that are too small.
    AirGrouping NumberNodes(const AirGraph& graph, const std::vector<std::uint32_t>& regionOf)
    {
        std::vector<double> volume(graph.Points.size(), 0.0);
        for (std::uint32_t point = 0; point < regionOf.size(); ++point)
            volume[regionOf[point]] += static_cast<double>(graph.Points[point].Volume);
        std::vector<bool> meetsAnother(graph.Points.size(), false);
        for (const AirJoin& join : graph.Joins)
            if (regionOf[join.A] != regionOf[join.B])
                meetsAnother[regionOf[join.A]] = meetsAnother[regionOf[join.B]] = true;

        AirGrouping grouping;
        std::vector<std::uint32_t> nodeOf(graph.Points.size(), kNoAcousticNode);
        for (std::uint32_t region = 0; region < nodeOf.size(); ++region)
            if (volume[region] >= kSmallestPlace || meetsAnother[region])
                nodeOf[region] = grouping.NodeCount++;
        for (const std::uint32_t region : regionOf)
            grouping.NodeOfPoint.push_back(nodeOf[region]);
        return grouping;
    }
}

AirGrouping GroupAirPoints(const AirGraph& graph, const DividedCells& cells, const TriangleBvh& geometry,
                           JobSystem* jobs)
{
    std::uint32_t pieceCount = 0;
    const std::vector<std::uint32_t> pieceOfPoint = GrowPieces(graph, geometry, pieceCount);
    RegionMerger merger(graph, cells, geometry, jobs, pieceOfPoint, pieceCount);
    merger.MergeWhatIsSeen();
    merger.MergeWhatIsOpen();
    std::vector<std::uint32_t> regionOf = merger.RegionOfPoint();
    ShrinkBorders(graph, regionOf);
    return NumberNodes(graph, regionOf);
}
