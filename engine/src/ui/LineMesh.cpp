#include "LineMesh.h"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <vector>

namespace
{
// How wide a head is beside how long.
constexpr float kHeadBreadth = 0.8f;
// How long the mean of a corner's two normals is, squared: just under a right angle's. Sharper ones are cut
// off, not brought to a point.
constexpr float kSharpestPoint = 0.499f;
constexpr float kSamePlace = 1e-3f;

void AddPlace(std::vector<Vec2d>& places, Vec2d point)
{
    if (places.empty() || (point - places.back()).Magnitude() > kSamePlace)
        places.push_back(point);
}

std::vector<Vec2d> PlacesOf(std::span<const Vec2d> points)
{
    std::vector<Vec2d> places;
    for (const Vec2d& point : points)
        AddPlace(places, point);
    return places;
}

Vec2d Beside(Vec2d from, Vec2d to)
{
    const Vec2d along = (to - from).Normalized();
    return { -along.Y, along.X };
}

// Takes `length` off the end, and answers the point it then ends at. A shorter line keeps its first point.
Vec2d TakeOffEnd(std::vector<Vec2d>& places, float length)
{
    while (places.size() > 1)
    {
        const Vec2d back = places[places.size() - 2] - places.back();
        const float reach = back.Magnitude();
        if (reach > length)
        {
            places.back() = places.back() + back * (length / reach);
            break;
        }
        length -= reach;
        places.pop_back();
    }
    return places.back();
}

// A cut across a line: where it is, which way across, and how much of the line's paint is there.
struct Cut
{
    Vec2d At;
    Vec2d Across;
    float Coverage = 1.0f;
};

std::vector<Cut> CutsOf(std::span<const Vec2d> places, float feather)
{
    std::vector<Cut> cuts;
    const auto end = [&](Vec2d at, Vec2d inward, Vec2d across, bool first) {
        const Vec2d half = inward.Normalized() * (feather * 0.5f);
        const Cut outside{ at - half, across, 0.0f };
        const Cut inside{ at + half, across, 1.0f };
        cuts.push_back(first ? outside : inside);
        cuts.push_back(first ? inside : outside);
    };
    const std::size_t last = places.size() - 1;
    end(places[0], places[1] - places[0], Beside(places[0], places[1]), true);
    for (std::size_t i = 1; i < last; ++i)
    {
        const Vec2d before = Beside(places[i - 1], places[i]);
        const Vec2d after = Beside(places[i], places[i + 1]);
        const Vec2d middle = (before + after) * 0.5f;
        if (middle.SqrMagnitude() > kSharpestPoint)
            cuts.push_back({ places[i], middle * (1.0f / middle.SqrMagnitude()) });
        else
            cuts.insert(cuts.end(), { Cut{ places[i], before }, Cut{ places[i], after } });
    }
    end(places[last], places[last - 1] - places[last], Beside(places[last - 1], places[last]), false);
    return cuts;
}

void AppendStrip(std::span<const Cut> cuts, float width, float feather, CoverageMesh& mesh)
{
    // One thinner than its fringe is as wide as that, and fainter.
    const float inner = std::max(0.0f, (width - feather) * 0.5f);
    const float paint = std::min(1.0f, width / feather);
    const std::array<float, 4> offsets = { -inner - feather, -inner, inner, inner + feather };
    const auto rails = static_cast<std::uint32_t>(offsets.size());
    const auto first = static_cast<std::uint32_t>(mesh.Positions.size());
    for (const Cut& cut : cuts)
        for (std::uint32_t rail = 0; rail < rails; ++rail)
        {
            const bool fringe = rail == 0 || rail == rails - 1;
            mesh.Positions.push_back(cut.At + cut.Across * offsets[rail]);
            mesh.Coverage.push_back(fringe ? 0.0f : cut.Coverage * paint);
        }
    for (std::uint32_t cut = 0; cut + 1 < cuts.size(); ++cut)
        for (std::uint32_t rail = 0; rail + 1 < rails; ++rail)
        {
            const std::uint32_t here = first + cut * rails + rail;
            const std::uint32_t next = here + rails;
            mesh.Indices.insert(mesh.Indices.end(), { here, here + 1, next + 1, here, next + 1, next });
        }
}
} // namespace

void AppendLineMesh(const LineShape& shape, float feather, CoverageMesh& mesh)
{
    std::vector<Vec2d> places = PlacesOf(shape.Points);
    if (places.size() < 2 || shape.Width <= 0.0f)
        return;
    if (shape.Head > 0.0f)
    {
        const Vec2d tip = places.back();
        const Vec2d base = TakeOffEnd(places, shape.Head);
        // One no longer than its head can end where it began, and then points nowhere.
        if ((tip - base).Magnitude() <= kSamePlace)
            return;
        const Vec2d across = Beside(base, tip) * (shape.Head * kHeadBreadth * 0.5f);
        // The line runs on under the head, so no seam shows where they meet.
        places.pop_back();
        AddPlace(places, base + (tip - base).Normalized() * feather);
        const std::array<Vec2d, 3> head = { tip, base + across, base - across };
        const std::uint32_t corner = AppendOutline(head, feather, OutlineSide::Edge, mesh);
        mesh.Indices.insert(mesh.Indices.end(), { corner, corner + 1, corner + 2 });
    }
    if (places.size() > 1)
        AppendStrip(CutsOf(places, feather), shape.Width, feather, mesh);
}
