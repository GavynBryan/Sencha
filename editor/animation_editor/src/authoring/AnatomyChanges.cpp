#include "authoring/AnatomyChanges.h"

#include "authoring/AnatomyCones.h"
#include "authoring/AnatomyFit.h"
#include "authoring/AnatomyMirror.h"
#include "authoring/AnatomyRoom.h"

#include <anim/Skeleton.h>
#include <anim/SkeletonJointNames.h>
#include <math/Angle.h>

#include <algorithm>
#include <cmath>
#include <iterator>
#include <string>
#include <utility>

namespace
{
// What writing a value rounds away, and a little.
constexpr float kSameLength = 0.002f;
constexpr float kSameAngle = ToRadians(0.5f);
constexpr float kSameTurn = 0.9999f;

std::int16_t AsIndex(std::size_t part)
{
    return static_cast<std::int16_t>(part);
}

std::optional<std::size_t> GuessFor(const AnatomyFit& fit, const SkeletonJointNames& names, const std::string& bone)
{
    const SkeletonJointNames::Match found = names.Find(bone);
    return found.Result == SkeletonJointNames::Status::Found ? fit.PartOn(found.Joint) : std::nullopt;
}

// The nearest part of the body on a bone the guess has above this part's, but for those that hang from this part.
std::optional<std::size_t> KeptAbove(const AnatomyData& body, const AnatomyFit& fit, const SkeletonData& skeleton,
                                     std::size_t part, std::size_t guess)
{
    for (std::int16_t above = fit.Parts[guess].HangsFrom; above != kHangsFromNothing;
         above = fit.Parts[static_cast<std::size_t>(above)].HangsFrom)
        if (const std::optional<std::size_t> kept =
                PartOnBone(body, skeleton.Joints[fit.Parts[static_cast<std::size_t>(above)].Bone].Name);
            kept && !HangsUnder(body, *kept, part))
            return kept;
    return std::nullopt;
}

void HangLoosePartsAsGuessed(AnatomyData& body, const AnatomyFit& fit, const SkeletonData& skeleton)
{
    const SkeletonJointNames names(skeleton);
    for (const std::size_t part : LooseParts(body))
    {
        const std::optional<std::size_t> guess = GuessFor(fit, names, body.Parts[part].Bone);
        const std::optional<std::size_t> onto = guess ? KeptAbove(body, fit, skeleton, part, *guess) : std::nullopt;
        if (onto)
            body = WithPartHung(std::move(body), part, *onto, fit.Parts[*guess].Joint);
    }
}

// A guess and those it comes from, up to the one that hangs from nothing.
std::vector<std::size_t> UpFrom(const AnatomyFit& fit, std::size_t guess)
{
    std::vector<std::size_t> up{ guess };
    while (fit.Parts[up.back()].HangsFrom != kHangsFromNothing)
        up.push_back(static_cast<std::size_t>(fit.Parts[up.back()].HangsFrom));
    return up;
}

// The guesses from each loose part up to the first that all of them come from. None where fewer than two are loose.
std::vector<std::size_t> GuessesJoining(const AnatomyData& body, const AnatomyFit& fit, const SkeletonData& skeleton)
{
    const SkeletonJointNames names(skeleton);
    std::vector<std::vector<std::size_t>> ways;
    for (const std::size_t part : LooseParts(body))
        if (const std::optional<std::size_t> guess = GuessFor(fit, names, body.Parts[part].Bone))
            ways.push_back(UpFrom(fit, *guess));
    std::vector<std::size_t> joining;
    if (ways.size() < 2)
        return joining;
    const auto meeting = std::ranges::find_if(ways.front(), [&](std::size_t guess) {
        return std::ranges::all_of(ways, [&](const std::vector<std::size_t>& way) {
            return std::ranges::find(way, guess) != way.end();
        });
    });
    if (meeting == ways.front().end())
        return joining;
    for (const std::vector<std::size_t>& way : ways)
        joining.insert(joining.end(), way.begin(), std::next(std::ranges::find(way, *meeting)));
    return joining;
}

std::string UnusedName(const AnatomyData& body, const std::string& wanted)
{
    std::string name = wanted;
    for (int number = 2; PartNamed(body, name); ++number)
        name = wanted + "_" + std::to_string(number);
    return name;
}

void AddGuess(AnatomyData& body, const AnatomyGuess& guess, const SkeletonData& skeleton)
{
    const std::string& bone = skeleton.Joints[guess.Bone].Name;
    if (!PartOnBone(body, bone))
        body.Parts.push_back({ .Name = UnusedName(body, guess.Name), .Bone = bone, .Joint = {},
                               .Shapes = { { .Shape = guess.Shape, .Region = {} } } });
}

AnatomyData HungTogether(AnatomyData body, const AnatomyFit& fit, const SkeletonData& skeleton)
{
    HangLoosePartsAsGuessed(body, fit, skeleton);
    const std::vector<std::size_t> joining = GuessesJoining(body, fit, skeleton);
    for (const std::size_t guess : joining)
        AddGuess(body, fit.Parts[guess], skeleton);
    if (!joining.empty())
        HangLoosePartsAsGuessed(body, fit, skeleton);
    return body;
}

bool SameShape(const CollisionShape& a, const CollisionShape& b)
{
    const auto near = [](float x, float y) { return std::abs(x - y) <= kSameLength; };
    if (a.Type != b.Type || (a.Center - b.Center).Magnitude() > kSameLength)
        return false;
    if (a.Type == CollisionShapeType::Sphere)
        return near(a.Radius, b.Radius);
    if (std::abs(a.Orientation.Dot(b.Orientation)) < kSameTurn)
        return false;
    if (a.Type == CollisionShapeType::Box)
        return (a.HalfExtents - b.HalfExtents).Magnitude() <= kSameLength;
    return near(a.Radius, b.Radius) && near(a.HalfHeight, b.HalfHeight);
}

bool SameJoint(const AnatomyJoint& a, const AnatomyJoint& b)
{
    if (!TurnsAlike(a, b))
        return false;
    if (a.Kind == AnatomyJointKind::Stiff)
        return true;
    const auto near = [](float x, float y) { return std::abs(x - y) <= kSameAngle; };
    return near(a.MinTurn, b.MinTurn) && near(a.MaxTurn, b.MaxTurn)
        && (a.Kind == AnatomyJointKind::Hinge || (near(a.Swing, b.Swing) && near(a.SwingAcross, b.SwingAcross)));
}

bool IsGuess(const AnatomyData& body, std::size_t index, const SkeletonData& skeleton, const SkeletonJointNames& names,
             const AnatomyFit& fit)
{
    const AnatomyPart& part = body.Parts[index];
    const std::optional<std::size_t> guess = GuessFor(fit, names, part.Bone);
    if (!guess || part.Shapes.size() != 1 || !SameShape(part.Shapes.front().Shape, fit.Parts[*guess].Shape))
        return false;
    if (part.HangsFrom == kHangsFromNothing)
        return part.Joint.Kind == AnatomyJointKind::Stiff;
    return KeptAbove(body, fit, skeleton, index, *guess) == static_cast<std::size_t>(part.HangsFrom)
        && SameJoint(part.Joint, fit.Parts[*guess].Joint);
}
} // namespace

std::optional<std::size_t> PartNamed(const AnatomyData& body, std::string_view name)
{
    const auto found = std::ranges::find(body.Parts, name, &AnatomyPart::Name);
    return found != body.Parts.end() ? std::optional(static_cast<std::size_t>(found - body.Parts.begin())) : std::nullopt;
}

std::optional<std::size_t> PartOnBone(const AnatomyData& body, std::string_view bone)
{
    const auto found = std::ranges::find(body.Parts, bone, &AnatomyPart::Bone);
    return found != body.Parts.end() ? std::optional(static_cast<std::size_t>(found - body.Parts.begin())) : std::nullopt;
}

std::optional<std::size_t> RootPart(const AnatomyData& body)
{
    // Where several hang from nothing, the body is whichever holds the most.
    std::vector<std::size_t> held(body.Parts.size(), 0);
    std::optional<std::size_t> root;
    for (std::size_t part = 0; part < body.Parts.size(); ++part)
        for (std::size_t above = 0; above < body.Parts.size(); ++above)
            if (body.Parts[above].HangsFrom == kHangsFromNothing && HangsUnder(body, part, above))
                ++held[above];
    for (std::size_t part = 0; part < body.Parts.size(); ++part)
        if (body.Parts[part].HangsFrom == kHangsFromNothing && (!root || held[part] > held[*root]))
            root = part;
    return root;
}

bool HangsUnder(const AnatomyData& body, std::size_t part, std::size_t above)
{
    for (std::size_t steps = 0; steps <= body.Parts.size(); ++steps)
    {
        if (part == above)
            return true;
        if (body.Parts[part].HangsFrom == kHangsFromNothing)
            return false;
        part = static_cast<std::size_t>(body.Parts[part].HangsFrom);
    }
    return false;
}

std::vector<std::size_t> LooseParts(const AnatomyData& body)
{
    std::vector<std::size_t> loose;
    for (std::size_t part = 0; part < body.Parts.size(); ++part)
        if (body.Parts[part].HangsFrom == kHangsFromNothing)
            loose.push_back(part);
    return loose;
}

std::vector<std::size_t> PartsToJoin(const AnatomyData& body)
{
    std::vector<std::size_t> loose = LooseParts(body);
    if (const std::optional<std::size_t> root = RootPart(body))
        std::erase(loose, *root);
    return loose;
}

AnatomyData WithGuessesKept(AnatomyData body, const AnatomyFit& fit, const SkeletonData& skeleton,
                            std::span<const std::size_t> guesses)
{
    for (const std::size_t guess : guesses)
        AddGuess(body, fit.Parts[guess], skeleton);
    return HungTogether(std::move(body), fit, skeleton);
}

AnatomyData WithPartHung(AnatomyData body, std::size_t part, std::size_t onto, const AnatomyJoint& joint)
{
    if (HangsUnder(body, onto, part))
        return body;
    body.Parts[part].HangsFrom = AsIndex(onto);
    body.Parts[part].Joint = joint;
    return body;
}

AnatomyData WithoutPart(AnatomyData body, std::size_t part)
{
    const std::int16_t above = body.Parts[part].HangsFrom;
    const auto canTake = [&](std::size_t other) {
        return above != kHangsFromNothing && above != AsIndex(part)
            && !HangsUnder(body, static_cast<std::size_t>(above), other);
    };
    for (std::size_t other = 0; other < body.Parts.size(); ++other)
    {
        if (body.Parts[other].HangsFrom != AsIndex(part))
            continue;
        const bool taken = canTake(other);
        body.Parts[other].HangsFrom = taken ? above : kHangsFromNothing;
        if (!taken)
            body.Parts[other].Joint = {};
    }
    body.Parts.erase(body.Parts.begin() + static_cast<std::ptrdiff_t>(part));
    for (AnatomyPart& other : body.Parts)
        if (other.HangsFrom > AsIndex(part))
            --other.HangsFrom;
    return body;
}

AnatomyData Refitted(AnatomyData body, const AnatomyFit& fit, const SkeletonData& skeleton,
                     const std::vector<bool>& follows)
{
    const SkeletonJointNames names(skeleton);
    for (std::size_t part = body.Parts.size(); part-- > 0;)
    {
        if (!follows[part])
            continue;
        const std::optional<std::size_t> guess = GuessFor(fit, names, body.Parts[part].Bone);
        if (!guess)
        {
            body = WithoutPart(std::move(body), part);
            continue;
        }
        const std::string region = body.Parts[part].Shapes.empty() ? "" : body.Parts[part].Shapes.front().Region;
        body.Parts[part].Shapes = { { .Shape = fit.Parts[*guess].Shape, .Region = region } };
        body.Parts[part].HangsFrom = kHangsFromNothing;
        body.Parts[part].Joint = {};
    }
    if (AnatomyData joined = HungTogether(body, fit, skeleton); FitsInABody(joined))
        return joined;
    HangLoosePartsAsGuessed(body, fit, skeleton);
    return body;
}

std::optional<std::size_t> OppositePart(const AnatomyData& body, const SkeletonData& skeleton,
                                        std::span<const Transform3f> bound, std::size_t part)
{
    const SkeletonJointNames names(skeleton);
    const SkeletonJointNames::Match bone = names.Find(body.Parts[part].Bone);
    if (bone.Result != SkeletonJointNames::Status::Found)
        return std::nullopt;
    const std::optional<std::uint16_t> across = OppositeJoint(skeleton, bound, bone.Joint);
    return across ? PartOnBone(body, skeleton.Joints[*across].Name) : std::nullopt;
}

AnatomyData WithOppositeAlike(AnatomyData body, const SkeletonData& skeleton, std::span<const Transform3f> bound,
                              std::size_t part)
{
    const std::optional<std::size_t> other = OppositePart(body, skeleton, bound, part);
    if (!other)
        return body;
    const SkeletonJointNames names(skeleton);
    const Transform3f& from = bound[names.Find(body.Parts[part].Bone).Joint];
    const Transform3f& to = bound[names.Find(body.Parts[*other].Bone).Joint];
    AnatomyPart& alike = body.Parts[*other];
    alike.Shapes = body.Parts[part].Shapes;
    for (AnatomyShape& shape : alike.Shapes)
        shape.Shape = MirroredShape(shape.Shape, from, to);
    if (alike.HangsFrom != kHangsFromNothing)
        alike.Joint = MirroredJoint(body.Parts[part].Joint, from, to);
    return body;
}

bool TurnsAboutOneAxis(const AnatomyJoint& a, const AnatomyJoint& b)
{
    return a.Kind == b.Kind && (a.Kind == AnatomyJointKind::Stiff || a.Axis.Dot(b.Axis) >= kSameTurn);
}

bool TurnsAlike(const AnatomyJoint& a, const AnatomyJoint& b)
{
    if (!TurnsAboutOneAxis(a, b) || a.Kind == AnatomyJointKind::Stiff)
        return TurnsAboutOneAxis(a, b);
    // An oval is the same turned half way round, and a round cone however it is turned.
    const bool turned = a.Kind == AnatomyJointKind::Cone && !(IsRound(a) && IsRound(b));
    return !turned || std::abs(a.Toward.Dot(b.Toward)) >= kSameTurn;
}

bool IsAsGuessed(const AnatomyData& body, std::size_t part, const SkeletonData& skeleton,
                 std::span<const AnatomyFit> fits)
{
    const SkeletonJointNames names(skeleton);
    return std::ranges::any_of(fits, [&](const AnatomyFit& fit) {
        return IsGuess(body, part, skeleton, names, fit);
    });
}
