#pragma once

// A man made of tubes, standing with his arms out and facing -Z, in metres. Every bone's own Y runs along it, and as
// in many rigs his feet hang from control bones on the ground and not from his shins.

#include <anim/AnimationClip.h>
#include <anim/Skeleton.h>
#include <anim/SkinningPalette.h>
#include <assets/skinned_mesh/SkinnedMeshData.h>
#include <math/geometry/3d/ShortestTurnFromUp.h>
#include <math/geometry/3d/Transform3d.h>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace PlainBody
{
struct Bone
{
    std::string Name;
    std::string Parent;
    Vec3d From;
    Vec3d To;
    float Radius = 0.0f; // none for a bone with no flesh
};

inline std::vector<Bone> Bones()
{
    std::vector<Bone> bones{
        { "root", "", { 0.0f, 0.0f, 0.0f }, { 0.0f, 0.2f, 0.0f } },
        { "pelvis", "root", { 0.0f, 0.95f, 0.0f }, { 0.0f, 1.12f, 0.0f }, 0.15f },
        { "chest", "pelvis", { 0.0f, 1.15f, 0.0f }, { 0.0f, 1.45f, 0.0f }, 0.16f },
        { "head", "chest", { 0.0f, 1.55f, 0.0f }, { 0.0f, 1.8f, 0.0f }, 0.1f },
    };
    for (const auto& [side, x] : { std::pair{ "_l", -1.0f }, std::pair{ "_r", 1.0f } })
    {
        const auto named = [side = side](const char* name) { return std::string(name) + side; };
        bones.push_back({ named("upper_arm"), "chest", { x * 0.2f, 1.45f, 0.0f }, { x * 0.5f, 1.45f, 0.0f }, 0.06f });
        bones.push_back({ named("forearm"), named("upper_arm"), { x * 0.5f, 1.45f, 0.0f }, { x * 0.8f, 1.45f, 0.0f }, 0.05f });
        bones.push_back({ named("finger"), named("forearm"), { x * 0.8f, 1.45f, 0.0f }, { x * 0.88f, 1.45f, 0.0f }, 0.02f });
        bones.push_back({ named("thigh"), "pelvis", { x * 0.1f, 0.93f, 0.0f }, { x * 0.1f, 0.52f, 0.0f }, 0.08f });
        bones.push_back({ named("shin"), named("thigh"), { x * 0.1f, 0.5f, 0.0f }, { x * 0.1f, 0.12f, 0.0f }, 0.06f });
        bones.push_back({ named("control"), "root", { x * 0.1f, 0.0f, 0.2f }, { x * 0.1f, 0.1f, 0.2f } });
        bones.push_back({ named("foot"), named("control"), { x * 0.1f, 0.07f, 0.05f }, { x * 0.1f, 0.05f, -0.28f }, 0.05f });
    }
    return bones;
}

inline std::uint16_t IndexOf(std::string_view name)
{
    const std::vector<Bone> bones = Bones();
    return static_cast<std::uint16_t>(std::ranges::find(bones, name, &Bone::Name) - bones.begin());
}

inline Transform3f PlaceOf(const Bone& bone)
{
    return { bone.From, ShortestTurnFromUp((bone.To - bone.From).Normalized()), Vec3d::One() };
}

// `exported` is the scale an exporter left on the root, everything under it that much larger to make up for it.
inline SkeletonData SkeletonOf(const std::vector<Bone>& bones, float exported = 1.0f)
{
    SkeletonData skeleton;
    for (const Bone& bone : bones)
    {
        const auto parent = std::ranges::find(bones, bone.Parent, &Bone::Name);
        SkeletonJoint joint;
        joint.Name = bone.Name;
        const Transform3f place = PlaceOf(bone);
        const Transform3f held = parent == bones.end() ? Transform3f::Identity() : PlaceOf(*parent);
        joint.ParentIndex = parent == bones.end() ? -1 : static_cast<std::int32_t>(parent - bones.begin());
        joint.BindTranslation = held.InverseTransformPoint(place.Position) * (joint.ParentIndex < 0 ? 1.0f : 1.0f / exported);
        joint.BindRotation = held.Rotation.Conjugate() * place.Rotation;
        joint.BindScale = joint.ParentIndex < 0 ? Vec3d::One() * exported : Vec3d::One();
        joint.InverseBind = Transform3f(place.Position, place.Rotation, Vec3d::One() * exported).ToMat4().AffineInverse();
        skeleton.Joints.push_back(std::move(joint));
    }
    return skeleton;
}

inline SkeletonData Skeleton(float exported = 1.0f)
{
    return SkeletonOf(Bones(), exported);
}

inline void AppendTube(SkinnedMeshData& mesh, const Bone& bone, std::uint16_t joint)
{
    constexpr int kAround = 12;
    constexpr float kApart = 0.015f;
    const Transform3f place = PlaceOf(bone);
    const float length = (bone.To - bone.From).Magnitude();
    const int rings = static_cast<int>(length / kApart) + 1;
    for (int ring = 0; ring <= rings; ++ring)
    {
        const float along = length * static_cast<float>(ring) / static_cast<float>(rings);
        // Narrower at the ends, as flesh is.
        const float fromEnd = std::min({ along, length - along, bone.Radius }) / bone.Radius;
        const float radius = bone.Radius * std::sqrt(1.0f - 0.64f * (1.0f - fromEnd) * (1.0f - fromEnd));
        const auto first = static_cast<std::uint32_t>(mesh.Geometry.Vertices.size());
        for (int step = 0; step < kAround; ++step)
        {
            const float angle = 6.2831853f * static_cast<float>(step) / kAround;
            StaticMeshVertex vertex{};
            vertex.Position = place.TransformPoint({ std::cos(angle) * radius, along, std::sin(angle) * radius });
            mesh.Geometry.Vertices.push_back(vertex);
            MeshSkinInfluence influence;
            influence.Joints[0] = joint;
            influence.Weights[0] = 255;
            mesh.Skinning.Influences.push_back(influence);
            if (ring == 0)
                continue;
            const std::uint32_t next = static_cast<std::uint32_t>((step + 1) % kAround);
            const std::uint32_t here = static_cast<std::uint32_t>(step);
            for (const std::uint32_t index : { first + here, first + next, first + here - kAround, first + next,
                                               first + next - kAround, first + here - kAround })
                mesh.Geometry.Indices.push_back(index);
        }
    }
}

inline SkinnedMeshData MeshOf(const std::vector<Bone>& bones, std::string skeletonPath = {})
{
    SkinnedMeshData mesh;
    for (std::size_t bone = 0; bone < bones.size(); ++bone)
        if (bones[bone].Radius > 0.0f)
            AppendTube(mesh, bones[bone], static_cast<std::uint16_t>(bone));
    mesh.Skinning.SkeletonPath = std::move(skeletonPath);
    mesh.Skinning.JointCount = static_cast<std::uint32_t>(bones.size());
    return mesh;
}

inline SkinnedMeshData Mesh(std::string skeletonPath = {})
{
    return MeshOf(Bones(), std::move(skeletonPath));
}

// A second in which one bone turns from the bind pose to `radians` about its own `axis`.
inline AnimationClipData Bending(std::string_view bone, const Vec3d& axis, float radians)
{
    const std::uint16_t joint = IndexOf(bone);
    const Quatf bound = Skeleton().Joints[joint].BindRotation;
    AnimationClipData clip;
    clip.DurationSeconds = 1.0f;
    AnimationJointTrack track;
    track.JointIndex = joint;
    track.Path = AnimationChannelPath::Rotation;
    for (int key = 0; key <= 10; ++key)
    {
        const float share = static_cast<float>(key) / 10.0f;
        const Quatf turn = bound * Quatf::FromAxisAngle(axis, radians * share);
        track.TimesSeconds.push_back(share);
        track.Values.insert(track.Values.end(), { turn.X, turn.Y, turn.Z, turn.W });
    }
    clip.Tracks.push_back(std::move(track));
    return clip;
}
} // namespace PlainBody
