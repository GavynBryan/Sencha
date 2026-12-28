#include "authoring/AnatomyNames.h"

#include "authoring/AnatomyFit.h"
#include "authoring/AnatomyMirror.h"
#include "authoring/AnatomyNamesByPlace.h"

#include <anatomy/AnatomyData.h>
#include <anim/Skeleton.h>

#include <algorithm>
#include <array>
#include <cctype>
#include <cstdint>
#include <format>
#include <functional>
#include <optional>
#include <utility>
#include <vector>

namespace
{
constexpr std::string_view kLeft = "_l";
constexpr std::string_view kRight = "_r";

// "mixamorig:LeftUpLeg" is "left_up_leg".
std::string Plain(std::string_view name)
{
    if (const std::size_t prefix = name.rfind(':'); prefix != std::string_view::npos)
        name.remove_prefix(prefix + 1);
    std::string plain;
    char before = '\0';
    for (const char c : name)
    {
        const auto letter = static_cast<unsigned char>(c);
        const bool starts = std::isupper(letter) && std::islower(static_cast<unsigned char>(before));
        if ((starts || !std::isalnum(letter)) && !plain.empty() && plain.back() != '_')
            plain += '_';
        if (std::isalnum(letter))
            plain += static_cast<char>(std::tolower(letter));
        before = c;
    }
    while (!plain.empty() && plain.back() == '_')
        plain.pop_back();
    return plain;
}

// Its side as the suffix parts are named with, taken off the front or the end of it.
std::string WithSideLast(std::string plain)
{
    constexpr std::array<std::pair<std::string_view, std::string_view>, 4> kWords{
        { { "left", kLeft }, { "right", kRight }, { "l", kLeft }, { "r", kRight } } };
    for (const auto& [word, suffix] : kWords)
    {
        if (plain.starts_with(std::format("{}_", word)))
            return plain.substr(word.size() + 1) + std::string(suffix);
        if (plain.ends_with(std::format("_{}", word)))
            return plain.substr(0, plain.size() - word.size() - 1) + std::string(suffix);
    }
    return plain;
}

bool SaysNothing(std::string_view plain)
{
    std::string letters;
    std::ranges::copy_if(plain, std::back_inserter(letters),
                         [](char c) { return std::isalpha(static_cast<unsigned char>(c)) != 0; });
    return letters.empty() || letters == "bone" || letters == "joint" || letters == "node";
}

// The bones with flesh that have no name yet, from the top down.
void NumberTheRest(std::vector<std::string>& names, const BoundFlesh& flesh, const SkeletonData& skeleton,
                   std::span<const Transform3f> bound)
{
    std::vector<std::uint16_t> down;
    for (std::uint16_t bone = 0; bone < skeleton.Joints.size(); ++bone)
        if (std::ranges::find(flesh.Joints, bone) != flesh.Joints.end())
            down.push_back(bone);
    std::ranges::stable_sort(down, std::greater{}, [&](std::uint16_t bone) { return bound[bone].Position.Y; });

    int number = 0;
    for (const std::uint16_t bone : down)
    {
        if (!names[bone].empty())
            continue;
        names[bone] = std::format("part_{}", ++number);
        const std::optional<std::uint16_t> across = OppositeJoint(skeleton, bound, bone);
        if (!across || !names[*across].empty())
            continue;
        const bool left = IsOnTheLeft(bound[bone].Position);
        names[*across] = names[bone] + std::string(left ? kRight : kLeft);
        names[bone] += left ? kLeft : kRight;
    }
}

// "finger_2_l" for the second "finger_l".
std::string Numbered(std::string_view name, int number)
{
    const std::string_view side = name.ends_with(kLeft) ? kLeft : name.ends_with(kRight) ? kRight : std::string_view{};
    return std::format("{}_{}{}", name.substr(0, name.size() - side.size()), number, side);
}

template <typename Taken>
std::string UnlessTaken(const std::string& wanted, Taken taken)
{
    std::string name = wanted;
    for (int number = 2; taken(name); ++number)
        name = Numbered(wanted, number);
    return name;
}

// The bones that have no name yet, as this fit names them.
void NameTheRest(std::vector<std::string>& names, const std::vector<std::string>& byPlace)
{
    const std::vector<std::string> before = names;
    for (std::size_t bone = 0; bone < names.size(); ++bone)
        if (names[bone].empty() && !byPlace[bone].empty())
            names[bone] = UnlessTaken(byPlace[bone], [&](const std::string& name) {
                return std::ranges::find(before, name) != before.end();
            });
}
} // namespace

std::vector<std::string> PartNamesOf(const AnatomyFit& usual, const AnatomyFit& finest, const BoundFlesh& flesh,
                                     const SkeletonData& skeleton, std::span<const Transform3f> bound)
{
    std::vector<std::string> names = NamesByPlace(usual, flesh, skeleton, bound);
    NameTheRest(names, NamesByPlace(finest, flesh, skeleton, bound));
    NumberTheRest(names, flesh, skeleton, bound);
    for (std::size_t bone = 0; bone < names.size(); ++bone)
        if (const std::string own = WithSideLast(Plain(skeleton.Joints[bone].Name)); !SaysNothing(own))
            names[bone] = own;
    return names;
}

void NameGuesses(AnatomyFit& fit, std::span<const std::string> ofBones)
{
    for (std::size_t part = 0; part < fit.Parts.size(); ++part)
        fit.Parts[part].Name = UnlessTaken(ofBones[fit.Parts[part].Bone], [&](const std::string& name) {
            const auto before = std::span(fit.Parts).first(part);
            return std::ranges::find(before, name, &AnatomyGuess::Name) != before.end();
        });
}

std::string SpokenPartName(std::string_view name)
{
    std::string side;
    if (name.ends_with(kLeft))
        side = "left ";
    else if (name.ends_with(kRight))
        side = "right ";
    std::string spoken = side + std::string(side.empty() ? name : name.substr(0, name.size() - kLeft.size()));
    std::ranges::replace(spoken, '_', ' ');
    return spoken;
}

std::string SpokenPartNames(std::span<const std::string> names)
{
    if (names.size() == 2 && names[0] != names[1] && OtherSideName(names[0]) == names[1])
        return "left and right " + SpokenPartName(names[0].substr(0, names[0].size() - kLeft.size()));
    std::string spoken;
    for (std::size_t name = 0; name < names.size(); ++name)
        spoken += (name == 0 ? "" : name + 1 == names.size() ? " and " : ", ") + SpokenPartName(names[name]);
    return spoken;
}

std::string PartNameFrom(std::string_view spoken)
{
    return WithSideLast(Plain(spoken));
}

std::string OtherSideName(std::string_view name)
{
    const std::string plain(name.substr(0, name.size() - (name.ends_with(kLeft) || name.ends_with(kRight) ? 2 : 0)));
    if (name.ends_with(kLeft))
        return plain + std::string(kRight);
    return name.ends_with(kRight) ? plain + std::string(kLeft) : plain;
}

LeanNames LeanNamesOf(const Quatf& boundBone, const AnatomyJoint& joint)
{
    struct Way
    {
        std::string_view Words;
        Vec3d Along;
    };
    // Where two fit as well, the first is taken.
    const std::array<Way, 3> ways{ { { "forward and back", Vec3d::Forward() },
                                     { "side to side", Vec3d::Right() },
                                     { "up and down", Vec3d::Up() } } };
    constexpr float kAsWell = 1.0e-4f;
    const Vec3d toward = boundBone.RotateVector(joint.Toward);
    const Vec3d across = boundBone.RotateVector(joint.Axis.Cross(joint.Toward));
    LeanNames names;
    float best = 0.0f;
    for (const Way& one : ways)
        for (const Way& other : ways)
        {
            const float fit = std::abs(toward.Dot(one.Along)) + std::abs(across.Dot(other.Along));
            if (&one != &other && fit > best + kAsWell)
            {
                best = fit;
                names = { .Toward = one.Words, .Across = other.Words };
            }
        }
    return names;
}
