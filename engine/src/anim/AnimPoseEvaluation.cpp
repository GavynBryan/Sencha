#include <anim/AnimPoseEvaluation.h>

#include <anim/AnimBlendspace.h>
#include <anim/AnimBlendspaceData.h>
#include <anim/AnimContentSystem.h>
#include <anim/AnimPoseComposition.h>
#include <anim/AnimationClipCache.h>
#include <anim/AnimationClipSampling.h>
#include <math/Smoothing.h>

#include <algorithm>
#include <cmath>

namespace
{
    constexpr float kRestDistance = 1e-6f;
    constexpr float kRestAngle = 1e-6f;

    // The shortest rotation's axis and angle in [0, pi]. Read from the vector part, so
    // a quaternion slightly off unit length still gives a unit axis.
    void AxisAngle(Quatf q, Vec3d& axis, float& angle)
    {
        if (q.W < 0.0f)
            q = -q;
        const Vec3d vector(q.X, q.Y, q.Z);
        const float sine = vector.Magnitude();
        angle = 2.0f * std::atan2(sine, q.W);
        if (sine < 1e-9f || angle < kRestAngle)
        {
            axis = Vec3d(1.0f, 0.0f, 0.0f);
            angle = 0.0f;
            return;
        }
        axis = vector / sine;
    }

    // The quintic from x0 with speed v0 to rest at T, with no velocity or
    // acceleration there, evaluated at t.
    float Quintic(float x0, float v0, float T, float t)
    {
        if (t >= T || T <= 0.0f)
            return 0.0f;
        const float a0 = std::max(0.0f, (-8.0f * v0 * T - 20.0f * x0) / (T * T));
        const float T2 = T * T;
        const float T3 = T2 * T;
        const float A = -(a0 * T2 + 6.0f * v0 * T + 12.0f * x0) / (2.0f * T3 * T2);
        const float B = (3.0f * a0 * T2 + 16.0f * v0 * T + 30.0f * x0) / (2.0f * T2 * T2);
        const float C = -(3.0f * a0 * T2 + 12.0f * v0 * T + 20.0f * x0) / (2.0f * T3);
        const float t2 = t * t;
        const float t3 = t2 * t;
        return A * t3 * t2 + B * t2 * t2 + C * t3 + 0.5f * a0 * t2 + v0 * t + x0;
    }

    // A decay that heads the wrong way does not start that way, and one that
    // would overshoot within its time finishes sooner.
    void LimitOffsetDecay(float x0, float& v0, float& seconds)
    {
        if (v0 > 0.0f)
            v0 = 0.0f;
        if (v0 < 0.0f)
            seconds = std::min(seconds, -5.0f * x0 / v0);
    }

    // The crossfade's incoming share `elapsed` seconds in.
    float FadeShare(const AnimLayerPose& layer, float elapsed)
    {
        const float in = layer.FadeInSeconds > 0.0f ? SmoothStep(elapsed / layer.FadeInSeconds) : 1.0f;
        const float out = layer.FadeOutSeconds > 0.0f ? 1.0f - SmoothStep(elapsed / layer.FadeOutSeconds) : 0.0f;
        return in + out > 0.0f ? in / (in + out) : 1.0f;
    }

    double Elapsed(AnimTick from, AnimTick to, double tickSeconds)
    {
        return (static_cast<double>(to) - static_cast<double>(from)) * tickSeconds;
    }

    float BlendspaceRate(const AnimBoundRig& rig, const AnimBoundBlendspace& space, const float* coordinates)
    {
        std::array<float, kAnimBlendspaceMaxSamples> weights{};
        AnimBlendspaceWeights(space, { coordinates[0], coordinates[1] }, weights);
        const float duration = AnimBlendspaceDuration(rig, space, weights);
        return duration > 0.0f ? 1.0f / duration : 0.0f;
    }

    // What a layer showed at tick `at` before this tick's change: its playback, faded
    // against an outgoing one, with any offset still decaying.
    void SampleShownPose(const AnimPoseSources& sources, const AnimLayerPose& layer,
                         std::span<const AnimJointOffset> offsets, AnimTick at, double tickSeconds,
                         AnimPoseScratch& scratch, std::vector<Transform3f>& out)
    {
        SampleAnimPlayback(sources, layer.Playing, at, tickSeconds, false, scratch, out);
        if (layer.Fading)
        {
            SampleAnimPlayback(sources, layer.FadingOut, at, tickSeconds, false, scratch, scratch.Fading);
            const float share =
                FadeShare(layer, static_cast<float>(Elapsed(layer.FadeStartTick, at, tickSeconds)));
            for (std::size_t j = 0; j < out.size(); ++j)
                out[j] = Transform3f::Interpolate(scratch.Fading[j], out[j], share);
        }
        if (layer.Offsetting)
        {
            const float elapsed = static_cast<float>(Elapsed(layer.OffsetStartTick, at, tickSeconds));
            for (std::size_t j = 0; j < out.size() && j < offsets.size(); ++j)
                AnimApplyJointOffset(offsets[j], elapsed, out[j]);
        }
    }

    bool SamePlayback(const AnimBoundRig& rig, const AnimLayerPlayback& a, const AnimLayerPlayback& b)
    {
        if (a.Behavior != b.Behavior || a.Content != b.Content || a.Time.StartTick != b.Time.StartTick)
            return false;
        // A blendspace's clip is only its heaviest sample; which one that is
        // changes nothing about the pose.
        const bool mix = a.Content < rig.Contents.size() && rig.Contents[a.Content].Blendspace >= 0;
        return mix || a.Clip == b.Clip;
    }

    // Indices from another binding name other content: start the layers over.
    void StartLayersOverWhenRebound(const AnimPoseInput& input)
    {
        if (input.State->BindingGeneration == input.Sources.Rig->Generation)
            return;
        std::ranges::fill(input.Slot->LayerStates, AnimLayerPose{});
        input.State->BindingGeneration = input.Sources.Rig->Generation;
    }

    // Decays from what the layer showed, now and a tick ago, to what now plays. Returns
    // how far the joint that moves farthest has to go, its turning not counted.
    float StartInertialization(const AnimPoseInput& input, const AnimLayerPlayback& incoming, float seconds,
                               AnimLayerPose& layer, std::span<AnimJointOffset> offsets, AnimPoseScratch& scratch)
    {
        SampleShownPose(input.Sources, layer, offsets, input.Now, input.TickSeconds, scratch, scratch.Shown);
        SampleShownPose(input.Sources, layer, offsets, input.Now - 1, input.TickSeconds, scratch, scratch.ShownBefore);
        SampleAnimPlayback(input.Sources, incoming, input.Now, input.TickSeconds, false, scratch, scratch.Incoming);
        float farthest = 0.0f;
        float longest = 0.0f;
        for (std::size_t j = 0; j < offsets.size(); ++j)
        {
            offsets[j] = AnimInertializeJoint(scratch.Shown[j], scratch.ShownBefore[j], scratch.Incoming[j], seconds,
                                              input.TickSeconds);
            farthest = std::max(farthest, offsets[j].Distance);
            longest = std::max({ longest, offsets[j].Seconds, offsets[j].AngleSeconds });
        }
        layer.Offsetting = longest > 0.0f;
        layer.OffsetStartTick = input.Now;
        layer.OffsetSeconds = longest;
        layer.Fading = false;
        return farthest;
    }

    void StartCrossfade(const AnimBlendPolicy& policy, float seconds, AnimTick now, AnimLayerPose& layer)
    {
        layer.FadingOut = layer.Playing;
        layer.FadeStartTick = now;
        layer.FadeInSeconds = seconds;
        layer.FadeOutSeconds = policy.OutMs > 0.0f ? policy.OutMs / 1000.0f : seconds;
        layer.Fading = true;
    }

    // Absorbs a change in what a layer plays the way the incoming behavior's blend policy says.
    void StartLayerBlend(const AnimPoseInput& input, std::size_t l, const AnimLayerPlayback& incoming,
                         AnimPoseScratch& scratch)
    {
        AnimLayerPose& layer = input.Slot->LayerStates[l];
        const AnimBoundBlendOverride* overridden = nullptr;
        const AnimBlendPolicy policy =
            input.Sources.Rig->ResolveBlend(layer.Playing.Behavior, incoming.Behavior, &overridden);
        const float seconds = std::max(policy.InMs / 1000.0f, 0.0f);
        const AnimBlendMode mode = seconds > 0.0f ? policy.In : AnimBlendMode::Snap;
        float magnitude = 0.0f;
        if (mode == AnimBlendMode::Inertialize)
            magnitude = StartInertialization(input, incoming, seconds, layer, input.Slot->LayerOffsets(l), scratch);
        else if (mode == AnimBlendMode::Crossfade)
            StartCrossfade(policy, seconds, input.Now, layer);
        else
            layer.Fading = layer.Offsetting = false;

        if (input.Log == nullptr)
            return;
        AnimDecisionRecord record;
        record.Tick = input.Now;
        record.Cause = AnimDecisionCause::BlendApplied;
        record.Layer = static_cast<std::uint8_t>(l);
        record.Behavior = incoming.Behavior;
        record.PreviousBehavior = layer.Playing.Behavior;
        record.Content = incoming.Content;
        record.Blend = mode;
        record.BlendSeconds = mode == AnimBlendMode::Snap ? 0.0f : seconds;
        record.BlendMagnitude = magnitude;
        record.BlendOverridden = overridden != nullptr;
        input.Log->Append(record);
    }

    // Spent blends stop costing a second sample and the offset pass.
    void EndSpentBlends(AnimLayerPose& layer, AnimTick now, double tickSeconds)
    {
        if (layer.Fading
            && Elapsed(layer.FadeStartTick, now, tickSeconds) >= std::max(layer.FadeInSeconds, layer.FadeOutSeconds))
            layer.Fading = false;
        if (layer.Offsetting && Elapsed(layer.OffsetStartTick, now, tickSeconds) >= layer.OffsetSeconds)
            layer.Offsetting = false;
    }

    // What an additive layer adds from.
    std::span<const Transform3f> SampleLayerReference(const AnimPoseInput& input, std::size_t l,
                                                      AnimPoseScratch& scratch)
    {
        std::vector<Transform3f>& reference = scratch.References[l];
        if (input.Sources.Rig->Layers[l].Reference == AnimAdditiveReference::Bind)
            AnimBindPose(*input.Sources.Skeleton, reference);
        else
            SampleAnimPlayback(input.Sources, input.Slot->LayerStates[l].Playing, input.Now, input.TickSeconds, true,
                               scratch, reference);
        return reference;
    }

    // Poses layer `l` this tick and says how it goes over the layers beneath it.
    AnimPoseLayer PoseLayer(const AnimPoseInput& input, std::size_t l, AnimPoseScratch& scratch)
    {
        const AnimBoundRig& rig = *input.Sources.Rig;
        AnimPosePool::Slot& slot = *input.Slot;
        AnimLayerPose& layer = slot.LayerStates[l];
        const AnimLayerContent& content = input.Content->Layers[l];
        const AnimLayerPlayback incoming = AnimPlaybackOf(rig, content, input.Now);
        if (layer.Posed && !SamePlayback(rig, layer.Playing, incoming))
            StartLayerBlend(input, l, incoming, scratch);
        layer.Playing = incoming;
        layer.Posed = true;
        EndSpentBlends(layer, input.Now, input.TickSeconds);

        SampleShownPose(input.Sources, layer, slot.LayerOffsets(l), input.Now, input.TickSeconds, scratch,
                        scratch.Shown);
        const std::span<Transform3f> pose = slot.LayerPoses.empty()
            ? std::span(scratch.LayerPoses).subspan(l * slot.Joints, slot.Joints)
            : slot.LayerPose(l);
        std::copy_n(scratch.Shown.begin(), std::min(scratch.Shown.size(), pose.size()), pose.begin());

        const AnimBoundLayer& bound = rig.Layers[l];
        AnimPoseLayer posed;
        posed.Weight = AnimLayerWeight(rig, l, input.Selection);
        posed.Mode = bound.Mode;
        posed.Mask = bound.Mask;
        // A layer with nothing to play and nothing fading adds nothing.
        if (content.Content == kAnimNoContent && !layer.Fading)
            return posed;
        posed.Pose = pose;
        if (bound.Mode == AnimLayerMode::Additive)
            posed.Reference = SampleLayerReference(input, l, scratch);
        return posed;
    }

    enum class PosedLayers
    {
        Simulated,
        Presentation,
    };

    // Poses the rig's layers of one kind and adds them to `pose` in declared order.
    void AddPosedLayers(const AnimPoseInput& input, PosedLayers kind, AnimPoseScratch& scratch,
                        std::vector<Transform3f>& pose)
    {
        const bool presentation = kind == PosedLayers::Presentation;
        const std::vector<AnimBoundLayer>& bound = input.Sources.Rig->Layers;
        const std::size_t layerCount = std::min<std::size_t>(bound.size(), input.Slot->Layers);
        scratch.LayerPoses.resize(layerCount * input.Slot->Joints);
        std::array<AnimPoseLayer, kAnimMaxLayers> layers{};
        for (std::size_t l = 0; l < layerCount; ++l)
            if (bound[l].Presentation == presentation)
                layers[l] = PoseLayer(input, l, scratch);
        AddAnimPoseLayers(std::span(layers.data(), layerCount), pose);
    }
}

AnimLayerPlayback AnimPlaybackOf(const AnimBoundRig& rig, const AnimLayerContent& layer, AnimTick now)
{
    AnimLayerPlayback playback;
    playback.Behavior = layer.Behavior;
    playback.Content = layer.Content;
    playback.Clip = layer.Clip;
    playback.Time = layer.Playback;
    playback.Phase = layer.Phase;
    playback.PhaseTick = now;
    playback.Coordinates[0] = layer.Coordinates[0];
    playback.Coordinates[1] = layer.Coordinates[1];
    if (layer.Content < rig.Contents.size() && rig.Contents[layer.Content].Blendspace >= 0)
        playback.PhaseRate = BlendspaceRate(
            rig, rig.Blendspaces[static_cast<std::size_t>(rig.Contents[layer.Content].Blendspace)],
            layer.Coordinates) * layer.Playback.Rate * layer.Playback.TimeScale;
    return playback;
}

void SampleAnimPlayback(const AnimPoseSources& sources, const AnimLayerPlayback& playback, AnimTick at,
                        double tickSeconds, bool reference, AnimPoseScratch& scratch, std::vector<Transform3f>& out)
{
    const AnimBoundRig& rig = *sources.Rig;
    const SkeletonData& skeleton = *sources.Skeleton;
    const auto clipOf = [&](int content) -> const AnimationClipData* {
        if (content < 0 || static_cast<std::size_t>(content) >= rig.Contents.size() || sources.Clips == nullptr)
            return nullptr;
        return sources.Clips->Get(rig.Contents[static_cast<std::size_t>(content)].Clip);
    };

    const int space = playback.Content < rig.Contents.size() ? rig.Contents[playback.Content].Blendspace : -1;
    if (space >= 0)
    {
        const AnimBoundBlendspace& mix = rig.Blendspaces[static_cast<std::size_t>(space)];
        double phase = reference ? 0.0
                                 : static_cast<double>(playback.Phase)
                + Elapsed(playback.PhaseTick, at, tickSeconds) * static_cast<double>(playback.PhaseRate);
        phase = playback.Time.Cyclic ? phase - std::floor(phase) : std::clamp(phase, 0.0, 1.0);
        std::array<float, kAnimBlendspaceMaxSamples> weights{};
        AnimBlendspaceWeights(mix, { playback.Coordinates[0], playback.Coordinates[1] }, weights);

        out.assign(skeleton.Joints.size(), Transform3f{ Vec3d{}, Quatf{ 0.0f, 0.0f, 0.0f, 0.0f }, Vec3d{} });
        float total = 0.0f;
        for (std::size_t s = 0; s < mix.Samples.size(); ++s)
        {
            const AnimationClipData* clip = clipOf(mix.Samples[s].Content);
            if (weights[s] <= 0.0f || clip == nullptr)
                continue;
            SampleAnimationClip(*clip, skeleton, static_cast<float>(phase * clip->DurationSeconds), scratch.Mix);
            for (std::size_t j = 0; j < out.size(); ++j)
            {
                Quatf rotation = scratch.Mix[j].Rotation;
                // Summed rotations must share a hemisphere, or opposite signs
                // of one rotation cancel.
                if (total > 0.0f && out[j].Rotation.Dot(rotation) < 0.0f)
                    rotation = -rotation;
                out[j].Position += scratch.Mix[j].Position * weights[s];
                out[j].Scale += scratch.Mix[j].Scale * weights[s];
                const float w = weights[s];
                out[j].Rotation = Quatf{ out[j].Rotation.X + rotation.X * w, out[j].Rotation.Y + rotation.Y * w,
                                         out[j].Rotation.Z + rotation.Z * w, out[j].Rotation.W + rotation.W * w };
            }
            total += weights[s];
        }
        if (total <= 0.0f)
        {
            AnimBindPose(skeleton, out);
            return;
        }
        for (Transform3f& joint : out)
        {
            joint.Position = joint.Position / total;
            joint.Scale = joint.Scale / total;
            joint.Rotation = joint.Rotation.Normalized();
        }
        return;
    }

    const AnimationClipData* clip = clipOf(playback.Clip == kAnimNoContent ? -1 : static_cast<int>(playback.Clip));
    if (clip == nullptr)
    {
        AnimBindPose(skeleton, out);
        return;
    }
    const double time = reference ? 0.0
                                  : AnimPlaceSeconds(AnimElapsedSeconds(playback.Time, at, tickSeconds),
                                                     static_cast<double>(clip->DurationSeconds), playback.Time.Cyclic);
    SampleAnimationClip(*clip, skeleton, static_cast<float>(time), out);
}

AnimJointOffset AnimInertializeJoint(const Transform3f& shown, const Transform3f& shownBefore,
                                     const Transform3f& target, float seconds, double tickSeconds)
{
    AnimJointOffset offset;
    const float dt = static_cast<float>(tickSeconds);

    const Vec3d difference = shown.Position - target.Position;
    offset.Distance = difference.Magnitude();
    if (offset.Distance > kRestDistance)
    {
        offset.Direction = difference / offset.Distance;
        offset.Speed = dt > 0.0f ? (shown.Position - shownBefore.Position).Dot(offset.Direction) / dt : 0.0f;
        offset.Seconds = seconds;
        LimitOffsetDecay(offset.Distance, offset.Speed, offset.Seconds);
    }
    else
    {
        offset.Distance = 0.0f;
    }

    AxisAngle(shown.Rotation * target.Rotation.Inverse(), offset.Axis, offset.Angle);
    if (offset.Angle > kRestAngle)
    {
        Vec3d spinAxis;
        float spin = 0.0f;
        AxisAngle(shown.Rotation * shownBefore.Rotation.Inverse(), spinAxis, spin);
        offset.AngularSpeed = dt > 0.0f ? spin / dt * spinAxis.Dot(offset.Axis) : 0.0f;
        offset.AngleSeconds = seconds;
        LimitOffsetDecay(offset.Angle, offset.AngularSpeed, offset.AngleSeconds);
    }
    else
    {
        offset.Angle = 0.0f;
    }
    return offset;
}

void AnimApplyJointOffset(const AnimJointOffset& offset, float elapsed, Transform3f& pose)
{
    if (offset.Distance > 0.0f)
        pose.Position += offset.Direction * Quintic(offset.Distance, offset.Speed, offset.Seconds, elapsed);
    if (offset.Angle > 0.0f)
    {
        const float angle = Quintic(offset.Angle, offset.AngularSpeed, offset.AngleSeconds, elapsed);
        if (angle != 0.0f)
            pose.Rotation = (Quatf::FromAxisAngle(offset.Axis, angle) * pose.Rotation).Normalized();
    }
}

float AnimOffsetRemaining(std::span<const AnimJointOffset> offsets, float elapsed)
{
    float remaining = 0.0f;
    for (const AnimJointOffset& offset : offsets)
        remaining = std::max(remaining, std::abs(Quintic(offset.Distance, offset.Speed, offset.Seconds, elapsed)));
    return remaining;
}

void EvaluateSimulatedPose(const AnimPoseInput& input, AnimPoseScratch& scratch)
{
    StartLayersOverWhenRebound(input);
    AnimBindPose(*input.Sources.Skeleton, scratch.Composed);
    AddPosedLayers(input, PosedLayers::Simulated, scratch, scratch.Composed);
    input.Slot->Simulated.Advance(scratch.Composed, input.Now);
    ++input.Slot->Revision;
}

void EvaluatePresentationPose(const AnimPoseInput& input, AnimPoseScratch& scratch)
{
    scratch.Composed = input.Slot->Simulated.Current;
    AddPosedLayers(input, PosedLayers::Presentation, scratch, scratch.Composed);
    input.Slot->WithPresentation.Advance(scratch.Composed, input.Now);
    ++input.Slot->Revision;
}
