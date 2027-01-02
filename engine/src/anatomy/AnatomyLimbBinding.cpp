#include <anatomy/AnatomyLimbBinding.h>

#include <anatomy/AnatomyBinding.h>
#include <anim/SkinningPalette.h>
#include <core/hash/Fnv1a.h>
#include <math/geometry/3d/Transform3d.h>
#include <math/geometry/3d/UnitOr.h>

#include <algorithm>
#include <cmath>
#include <format>

namespace
{
std::size_t DepthOf(const AnatomyData& anatomy, std::size_t part)
{
    std::size_t depth = 0;
    for (std::int16_t at = anatomy.Parts[part].HangsFrom; at != kHangsFromNothing;
         at = anatomy.Parts[static_cast<std::size_t>(at)].HangsFrom)
        ++depth;
    return depth;
}

struct LimbBinder
{
    const AnatomyData& Anatomy;
    const SkeletonData& Skeleton;
    std::span<const std::uint16_t> Joints;
    std::span<const AnatomyBoundShape> Shapes;
    std::vector<Transform3f> Bound;

    // A part carries what hangs from it, whatever the skeleton parents that to, and every joint under those.
    void MoveWith(std::size_t part, std::uint8_t move, std::vector<std::uint8_t>& moves) const
    {
        std::vector<bool> moved(moves.size());
        for (std::size_t p = 0; p < Anatomy.Parts.size(); ++p)
            if (Joints[p] != AnatomyBinding::kNoJoint && HangsUnder(Anatomy, p, part))
                moved[Joints[p]] = true;
        for (std::size_t joint = 0; joint < moves.size(); ++joint)
        {
            const std::int32_t parent = Skeleton.Joints[joint].ParentIndex;
            moved[joint] = moved[joint] || (parent >= 0 && moved[static_cast<std::size_t>(parent)]);
            if (moved[joint])
                moves[joint] = move;
        }
    }

    [[nodiscard]] std::vector<AnatomyLimbSeam> SeamsOf(std::span<const std::uint8_t> moves,
                                                       std::span<const AnatomyBoundBend> bends) const
    {
        std::vector<AnatomyLimbSeam> seams;
        for (std::size_t joint = 0; joint < moves.size(); ++joint)
        {
            const std::int32_t parent = Skeleton.Joints[joint].ParentIndex;
            const std::uint8_t parentMove = parent >= 0 ? moves[static_cast<std::size_t>(parent)] : std::uint8_t{ 0 };
            if (moves[joint] != parentMove)
                seams.push_back({ .Joint = static_cast<std::uint16_t>(joint), .Parent = static_cast<std::int16_t>(parent),
                                  .Move = moves[joint], .ParentMove = parentMove,
                                  .TurnsInPlace = moves[joint] == parentMove + 1
                                               && bends[moves[joint] - 1u].Joint == joint });
        }
        return seams;
    }

    [[nodiscard]] AnatomyBoundBend BendOf(std::uint16_t part) const
    {
        const std::uint16_t joint = Joints[part];
        const std::uint16_t holder = Joints[static_cast<std::size_t>(Anatomy.Parts[part].HangsFrom)];
        return { .Joint = joint, .Holder = holder,
                 .Rest = (Bound[holder].Rotation.Conjugate() * Bound[joint].Rotation).Normalized(),
                 .Range = Anatomy.Parts[part].Joint };
    }

    void BindTip(AnatomyBoundLimb& limb, std::uint16_t part) const
    {
        limb.Tip = Joints[part];
        limb.Facing = Bound[limb.Tip].Rotation.Conjugate().RotateVector(Vec3d::Forward());
        const auto first = std::ranges::find(Shapes, part, &AnatomyBoundShape::Part);
        limb.FirstTipShape = static_cast<std::uint16_t>(first - Shapes.begin());
        for (auto shape = first; shape != Shapes.end() && shape->Part == part; ++shape, ++limb.TipShapes)
            limb.TipMiddle += shape->UnitsPerMetre.ScaledBy(shape->Shape.Center);
        if (limb.TipShapes > 0)
            limb.TipMiddle = limb.TipMiddle / static_cast<float>(limb.TipShapes);
    }

    [[nodiscard]] float LengthOf(const AnatomyBoundLimb& limb) const
    {
        float length = 0.0f;
        Vec3d from = Bound[limb.Bends.front().Joint].Position;
        const auto to = [&](const Vec3d& next) {
            length += (next - from).Magnitude();
            from = next;
        };
        for (const AnatomyBoundBend& bend : limb.Bends)
            to(Bound[bend.Joint].Position);
        to(limb.Does == AnatomyLimbUse::Plants ? Bound[limb.Tip].Position
                                               : Bound[limb.Tip].TransformPoint(limb.TipMiddle));
        return length;
    }

    [[nodiscard]] bool TurnsCleanly(std::uint16_t joint) const
    {
        const Vec3d& scale = Bound[joint].Scale;
        constexpr float kEven = 1.0e-3f; // of the scale
        return scale.X > 0.0f && std::abs(scale.Y - scale.X) <= kEven * scale.X
            && std::abs(scale.Z - scale.X) <= kEven * scale.X;
    }

    [[nodiscard]] bool CanPose(const AnatomyBoundLimb& limb) const
    {
        return TurnsCleanly(limb.Tip)
            && std::ranges::all_of(limb.Bends, [&](const AnatomyBoundBend& bend) {
                   return TurnsCleanly(bend.Joint) && TurnsCleanly(bend.Holder);
               })
            && std::ranges::all_of(limb.Seams,
                                   [&](const AnatomyLimbSeam& seam) { return TurnsCleanly(seam.Joint); });
    }

    // Fills `moves` with how each joint moves with it.
    [[nodiscard]] AnatomyBoundLimb Bind(std::size_t at, std::span<const std::uint16_t> parts,
                                        std::vector<std::uint8_t>& moves) const
    {
        const AnatomyLimb& data = Anatomy.Limbs[at];
        AnatomyBoundLimb limb{ .Name = data.Name, .Key = NameWireKey(data.Name), .Does = data.Does, .When = data.When,
                               .WhenField = std::format("$.data.limbs{{{}}}.when", data.Name) };
        std::vector<std::uint16_t> bends = BendsOfLimb(Anatomy, data, parts);
        if (data.Does == AnatomyLimbUse::Plants && Anatomy.Parts[parts.back()].Joint.Kind != JointRangeKind::Stiff)
            bends.push_back(parts.back());
        moves.assign(Skeleton.Joints.size(), 0);
        for (const std::uint16_t part : bends)
        {
            limb.Bends.push_back(BendOf(part));
            MoveWith(part, static_cast<std::uint8_t>(limb.Bends.size()), moves);
        }
        BindTip(limb, parts.back());
        limb.Length = LengthOf(limb);
        limb.Seams = SeamsOf(moves, limb.Bends);
        return limb;
    }
};
} // namespace

std::vector<AnatomyBoundLimb> BindAnatomyLimbs(const AnatomyData& anatomy, const SkeletonData& skeleton,
                                               std::span<const std::uint16_t> joints,
                                               std::span<const AnatomyBoundShape> shapes,
                                               std::vector<std::string>& unturnable)
{
    struct Found
    {
        std::size_t Limb = 0;
        std::vector<std::uint16_t> Parts;
    };
    std::vector<Found> found;
    for (std::size_t limb = 0; limb < anatomy.Limbs.size(); ++limb)
    {
        std::vector<std::uint16_t> parts = PartsOfLimb(anatomy, anatomy.Limbs[limb]);
        const auto lost = [&](std::uint16_t part) {
            const std::int16_t holder = anatomy.Parts[part].HangsFrom;
            return joints[part] == AnatomyBinding::kNoJoint || holder == kHangsFromNothing
                || joints[static_cast<std::size_t>(holder)] == AnatomyBinding::kNoJoint;
        };
        if (std::ranges::none_of(parts, lost))
            found.push_back({ limb, std::move(parts) });
    }
    std::ranges::stable_sort(found, {}, [&](const Found& limb) { return DepthOf(anatomy, limb.Parts.front()); });

    LimbBinder binder{ anatomy, skeleton, joints, shapes, {} };
    std::vector<Mat4> bound;
    BuildBindModelTransforms(skeleton, bound);
    std::ranges::transform(bound, std::back_inserter(binder.Bound), &Transform3f::FromMat4);

    std::vector<AnatomyBoundLimb> limbs;
    std::vector<bool> moved(skeleton.Joints.size());
    std::vector<std::uint8_t> moves;
    for (const Found& at : found)
    {
        AnatomyBoundLimb limb = binder.Bind(at.Limb, at.Parts, moves);
        if (!binder.CanPose(limb))
        {
            unturnable.push_back(limb.Name);
            continue;
        }
        limb.HangsFromAnother = moved[limb.Bends.front().Holder] || moved[limb.Tip];
        for (std::size_t joint = 0; joint < moves.size(); ++joint)
            moved[joint] = moved[joint] || moves[joint] != 0;
        limbs.push_back(std::move(limb));
    }
    return limbs;
}
