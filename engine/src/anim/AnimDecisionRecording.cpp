#include <anim/AnimDecisionRecording.h>

#include <anim/AnimBehaviorSet.h>
#include <anim/AnimDecisionLog.h>
#include <anim/AnimRig.h>
#include <anim/AnimRigBinding.h>
#include <authored/VerbInvocation.h>
#include <ecs/World.h>
#include <gameplay_tags/GameplayTagRegistry.h>
#include <recording/PlayRecordingWriter.h>
#include <world/identity/PersistableRef.h>

#include <algorithm>
#include <format>

namespace
{
JsonValue Text(std::string_view text)
{
    return JsonValue(std::string(text));
}

JsonValue Number(double value)
{
    return JsonValue(value);
}

bool IsAnswered(AnimDecisionCause cause)
{
    return cause == AnimDecisionCause::EventCrossed || cause == AnimDecisionCause::BehaviorEntered
        || cause == AnimDecisionCause::BehaviorExited || cause == AnimDecisionCause::SectionEntered
        || cause == AnimDecisionCause::SectionExited;
}

struct DecisionNames
{
    const GameplayTagRegistry* Tags = nullptr;
    // Without it, layers and contents are told by their place.
    const AnimBoundRig* Rig = nullptr;
};

void AddTag(JsonValue::Object& more, const char* member, GameplayTagId tag, const GameplayTagRegistry* tags)
{
    if (tag.IsValid())
        more.emplace_back(member, tags != nullptr ? Text(tags->GetName(tag)) : JsonValue());
}

void AddLayer(JsonValue::Object& more, const AnimDecisionRecord& record, const AnimBoundRig* rig)
{
    if (record.Layer == kAnimNoLayer)
        return;
    more.emplace_back("layer", Number(record.Layer));
    if (rig != nullptr && record.Layer < rig->Layers.size())
        more.emplace_back("layer_name", Text(rig->Layers[record.Layer].NameText));
}

void AddContent(JsonValue::Object& more, const AnimDecisionRecord& record, const AnimBoundRig* rig)
{
    if (record.Content != kAnimNoContent)
        more.emplace_back("content", rig != nullptr && record.Content < rig->Contents.size()
                                         ? Text(rig->Contents[record.Content].Path)
                                         : Number(record.Content));
    if (record.Section != 0xFF)
        more.emplace_back("section", Number(record.Section));
}

void AddAnswer(JsonValue::Object& more, const AnimDecisionRecord& record)
{
    if (record.CancelReason != AnimCancelReason::None)
        more.emplace_back("cancel", Text(AnimCancelReasonName(record.CancelReason)));
    if (record.RejectReason != AnimRejectReason::None)
        more.emplace_back("reject", Text(AnimRejectReasonName(record.RejectReason)));
    if (!IsAnswered(record.Cause))
        return;
    more.emplace_back("event", Number(record.EventKey));
    more.emplace_back("outcome", Text(AnimEventOutcomeName(record.EventOutcome)));
    more.emplace_back("admission", Text(VerbAdmissionName(record.Answer.Status)));
}

JsonValue::Object MoreOf(const AnimDecisionRecord& record, const DecisionNames& names)
{
    JsonValue::Object more;
    if (record.Reason != AnimChangeReason::None)
        more.emplace_back("reason", Text(AnimChangeReasonName(record.Reason)));
    AddLayer(more, record, names.Rig);
    AddTag(more, "behavior", record.Behavior, names.Tags);
    AddTag(more, "previous_behavior", record.PreviousBehavior, names.Tags);
    AddTag(more, "intent", record.Intent, names.Tags);
    if (record.Request.IsValid())
        more.emplace_back("request", Number(record.Request.Sequence));
    if (record.Rule != kAnimNoRule)
        more.emplace_back("rule", Number(record.Rule));
    if (record.PreviousRule != kAnimNoRule)
        more.emplace_back("previous_rule", Number(record.PreviousRule));
    AddContent(more, record, names.Rig);
    AddAnswer(more, record);
    if (record.Cause == AnimDecisionCause::BlendApplied)
        more.emplace_back("blend", JsonValue(JsonValue::Object{ { "mode", Text(AnimBlendModeName(record.Blend)) },
                                                                { "seconds", Number(record.BlendSeconds) },
                                                                { "magnitude", Number(record.BlendMagnitude) },
                                                                { "overridden", JsonValue(record.BlendOverridden) } }));
    return more;
}

const AnimBoundRig* RigOf(World& world, EntityId entity)
{
    AnimRigBindings* bindings = world.TryGetResource<AnimRigBindings>();
    const AnimRig* rig = std::as_const(world).TryGet<AnimRig>(entity);
    return bindings != nullptr && rig != nullptr ? bindings->Resolve(rig->Rig, world) : nullptr;
}
} // namespace

void WriteAnimDecisions(World& world, PlayRecordingWriter& out)
{
    if (!world.IsRegistered<AnimDecisionLog>() || !world.IsRegistered<AnimRig>())
        return;
    const GameplayTagRegistry* tags = world.TryGetResource<GameplayTagRegistry>();
    std::as_const(world).ForEachComponent<AnimDecisionLog>([&](EntityId entity, const AnimDecisionLog& log) {
        const std::string key = std::format("{} {}:{}", kAnimRigLane, entity.Index, entity.Generation);
        // Fewer than were seen: it was told to follow this one anew.
        const std::uint64_t seen = std::exchange(out.SeenOf(key), log.Written);
        const std::uint64_t fresh = log.Written - (seen <= log.Written ? seen : 0);
        if (fresh == 0)
            return;
        const DecisionNames names{ .Tags = tags, .Rig = RigOf(world, entity) };
        const std::uint32_t lane = out.Lane(key, [&] {
            return PlayLane{ .Kind = std::string(kAnimRigLane), .Entity = EntityNameForLog(world, entity),
                             .Asset = names.Rig != nullptr ? names.Rig->RigPath : std::string() };
        });
        const std::size_t kept = static_cast<std::size_t>(std::min<std::uint64_t>(fresh, log.Size()));
        out.AddLost(kAnimRigLane, fresh - kept);
        for (std::size_t i = log.Size() - kept; i < log.Size(); ++i)
            out.Add({ .Tick = log.At(i).Tick, .Lane = lane, .Did = std::string(AnimDecisionCauseName(log.At(i).Cause)),
                      .More = MoreOf(log.At(i), names) });
    });
}
