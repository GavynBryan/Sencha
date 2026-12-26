#include "authoring/AnatomyNamesByPlace.h"

#include "authoring/AnatomyFit.h"
#include "authoring/AnatomyMirror.h"

#include <anim/Skeleton.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <format>
#include <functional>
#include <limits>
#include <optional>
#include <set>
#include <string_view>
#include <tuple>
#include <utility>

namespace
{
// Shares of the body's size.
constexpr float kMiddle = 0.05f;
constexpr float kGround = 0.1f;

using Names = std::span<const std::string_view>;
constexpr std::array<std::string_view, 4> kLeg{ "thigh", "shin", "foot", "toe" };
constexpr std::array<std::string_view, 4> kArm{ "upper_arm", "forearm", "hand", "finger" };
constexpr std::array<std::string_view, 5> kArmFromTheShoulder{ "shoulder", "upper_arm", "forearm", "hand", "finger" };

struct Limb
{
    std::vector<std::size_t> Parts; // out from the trunk
    std::size_t From = 0;           // of the trunk
    bool IsLeg = false;
};

class NamingByPlace
{
public:
    NamingByPlace(const AnatomyFit& fit, const BoundFlesh& flesh, const SkeletonData& skeleton,
                  std::span<const Transform3f> bound)
        : Parts(fit.Parts)
        , Flesh(flesh)
        , Skeleton(skeleton)
        , Bound(bound)
        , Size(flesh.Size())
        , Under(fit.Parts.size())
        , Named(skeleton.Joints.size())
    {
        for (const Vec3d& position : flesh.Positions)
            Ground = std::min(Ground, position.Y);
        for (std::size_t part = 0; part < Parts.size(); ++part)
            if (Parts[part].HangsFrom != kHangsFromNothing)
                Under[static_cast<std::size_t>(Parts[part].HangsFrom)].push_back(part);
    }

    std::vector<std::string> Take() &&
    {
        const auto root = std::ranges::find(Parts, kHangsFromNothing, &AnatomyGuess::HangsFrom);
        if (root == Parts.end())
            return std::move(Named);
        FindTrunk(static_cast<std::size_t>(root - Parts.begin()));
        FindLimbs();
        const std::size_t chest = Chest();
        NameTrunk(chest);
        NameLegs();
        for (const Limb& limb : Limbs)
            if (!limb.IsLeg)
                NameArm(limb);
        for (const std::size_t part : Trunk)
            NameWhatIsLeft(part, part == Trunk.front() && chest > 0 ? "tail" : "");
        return std::move(Named);
    }

private:
    [[nodiscard]] Vec3d MiddleOf(std::size_t part) const
    {
        return Bound[Parts[part].Bone].TransformPoint(Parts[part].Shape.Center);
    }

    [[nodiscard]] std::optional<std::uint16_t> Opposite(std::size_t part) const
    {
        return OppositeJoint(Skeleton, Bound, Parts[part].Bone);
    }

    [[nodiscard]] bool IsInTheMiddle(std::size_t part) const
    {
        return !Opposite(part) && std::abs(MiddleOf(part).X) < kMiddle * Size;
    }

    [[nodiscard]] std::size_t PairsUnder(std::size_t part) const
    {
        std::size_t pairs = Opposite(part) ? 1 : 0;
        for (const std::size_t under : Under[part])
            pairs += PairsUnder(under);
        return pairs;
    }

    void FindTrunk(std::size_t part)
    {
        Trunk.push_back(part);
        std::optional<std::size_t> next;
        auto most = std::tuple(std::size_t{ 0 }, std::numeric_limits<float>::lowest());
        for (const std::size_t under : Under[part])
            if (const auto standing = std::tuple(PairsUnder(under), MiddleOf(under).Y);
                IsInTheMiddle(under) && standing > most)
            {
                next = under;
                most = standing;
            }
        if (next)
            FindTrunk(*next);
    }

    // The part under this one that carries on from its far end.
    [[nodiscard]] std::optional<std::size_t> Onward(std::size_t part) const
    {
        const Vec3d end = MiddleOf(part) * 2.0f - Bound[Parts[part].Bone].Position;
        const auto away = [&](std::size_t under) { return (Bound[Parts[under].Bone].Position - end).SqrMagnitude(); };
        const auto nearest = std::ranges::min_element(Under[part], {}, away);
        return nearest != Under[part].end() ? std::optional(*nearest) : std::nullopt;
    }

    [[nodiscard]] bool ReachesTheGround(const Limb& limb) const
    {
        return std::ranges::any_of(limb.Parts, [&](std::size_t part) {
            return std::ranges::any_of(Parts[part].Points, [&](std::uint32_t point) {
                return Flesh.Positions[point].Y < Ground + kGround * Size;
            });
        });
    }

    // One of each pair, the left where both are parts.
    void FindLimbs()
    {
        for (std::size_t at = 0; at < Trunk.size(); ++at)
            for (const std::size_t part : Under[Trunk[at]])
            {
                const std::optional<std::uint16_t> across = Opposite(part);
                const bool other = across && std::ranges::find(Parts, *across, &AnatomyGuess::Bone) != Parts.end();
                if (!across || (other && !IsOnTheLeft(Bound[Parts[part].Bone].Position)))
                    continue;
                Limb limb{ .Parts = { part }, .From = at };
                while (const std::optional<std::size_t> next = Onward(limb.Parts.back()))
                    limb.Parts.push_back(*next);
                limb.IsLeg = ReachesTheGround(limb);
                Limbs.push_back(std::move(limb));
            }
    }

    // Of the trunk, what the longest arms or the foremost legs hang from; else what is below its last.
    [[nodiscard]] std::size_t Chest() const
    {
        std::optional<std::size_t> chest;
        std::size_t longest = 0;
        for (const Limb& limb : Limbs)
            if (limb.From > 0 && limb.Parts.size() >= longest)
            {
                chest = limb.From;
                longest = limb.Parts.size();
            }
        return chest.value_or(Trunk.size() < 2 ? 0 : Trunk.size() - 2);
    }

    void NameTrunk(std::size_t chest)
    {
        for (std::size_t at = 0; at < Trunk.size(); ++at)
        {
            std::string_view name = "belly";
            if (Trunk.size() == 1)
                name = "body";
            else if (at == chest)
                name = "chest";
            else if (at == 0)
                name = "pelvis";
            else if (at + 1 == Trunk.size())
                name = "head";
            else if (at > chest)
                name = "neck";
            Name(Trunk[at], name);
        }
    }

    void NameLegs()
    {
        std::vector<const Limb*> legs;
        for (const Limb& limb : Limbs)
            if (limb.IsLeg)
                legs.push_back(&limb);
        std::ranges::stable_sort(legs, {}, [&](const Limb* leg) { return Bound[Parts[leg->Parts.front()].Bone].Position.Z; });
        for (std::size_t leg = 0; leg < legs.size(); ++leg)
        {
            const std::string_view which = legs.size() != 2 ? "" : leg == 0 ? "front_" : "back_";
            if (legs[leg]->Parts.size() == 1)
                Name(legs[leg]->Parts.front(), std::format("{}leg", which));
            else
                NameAlong(*legs[leg], kLeg, which);
        }
    }

    void NameArm(const Limb& limb)
    {
        const auto length = [&](std::size_t at) {
            return (Bound[Parts[limb.Parts[at + 1]].Bone].Position - Bound[Parts[limb.Parts[at]].Bone].Position).Magnitude();
        };
        if (limb.Parts.size() == 1)
            Name(limb.Parts.front(), "arm");
        else if (limb.Parts.size() > 3 && length(0) < 0.5f * length(1))
            NameAlong(limb, kArmFromTheShoulder);
        else
            NameAlong(limb, kArm);
    }

    void NameAlong(const Limb& limb, Names names, std::string_view which = {})
    {
        for (std::size_t at = 0; at < limb.Parts.size(); ++at)
            Name(limb.Parts[at], std::format("{}{}", which, names[std::min(at, names.size() - 1)]));
        for (std::size_t at = 0; at < limb.Parts.size(); ++at)
            NameWhatIsLeft(limb.Parts[at], at >= names.size() - 2 ? names.back() : std::string_view{});
    }

    // Everything under a part that has no name yet: `name`, or a piece of what it hangs from.
    void NameWhatIsLeft(std::size_t part, std::string_view name)
    {
        for (const std::size_t under : Under[part])
        {
            const std::string piece = std::format("{}_piece", Called[part]);
            const std::string_view called = name.empty() ? std::string_view(piece) : name;
            if (!Named[Parts[under].Bone].empty())
                continue;
            Name(under, called);
            NameWhatIsLeft(under, called);
        }
    }

    // It and the one across from it, with a number after the first of that name.
    void Name(std::size_t part, std::string_view name)
    {
        std::string called(name);
        for (int number = 2; !Taken.insert(called).second; ++number)
            called = std::format("{}_{}", name, number);
        Called.resize(Parts.size());
        Called[part] = name;
        const std::uint16_t bone = Parts[part].Bone;
        const std::optional<std::uint16_t> across = Opposite(part);
        const bool left = IsOnTheLeft(Bound[bone].Position);
        Named[bone] = across ? std::format("{}{}", called, left ? "_l" : "_r") : called;
        if (across)
            Named[*across] = std::format("{}{}", called, left ? "_r" : "_l");
    }

    const std::vector<AnatomyGuess>& Parts;
    const BoundFlesh& Flesh;
    const SkeletonData& Skeleton;
    std::span<const Transform3f> Bound;
    float Size;
    float Ground = std::numeric_limits<float>::max();
    std::vector<std::vector<std::size_t>> Under; // of each part
    std::vector<std::size_t> Trunk;              // from what holds the rest, up
    std::vector<Limb> Limbs;
    std::set<std::string> Taken;
    std::vector<std::string> Called; // each part, without its side or number
    std::vector<std::string> Named;  // each bone
};
} // namespace

std::vector<std::string> NamesByPlace(const AnatomyFit& fit, const BoundFlesh& flesh, const SkeletonData& skeleton,
                                      std::span<const Transform3f> bound)
{
    return NamingByPlace(fit, flesh, skeleton, bound).Take();
}
