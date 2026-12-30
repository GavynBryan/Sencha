#include "AnimRigBinder.h"

#include <anim/AnimationClipCache.h>
#include <authored/VerbBindingCompiler.h>
#include <authored/VerbBindingData.h>
#include <authored/WorldVocabulary.h>

#include <algorithm>
#include <format>

namespace
{
    // Why an event of `scope` cannot invoke the binding's verb, or empty when it can.
    std::string_view EventVerbProblem(const VerbRegistry* verbs, const CompiledVerbBinding& binding, AuthoredScope scope)
    {
        const VerbDefinition* verb = verbs != nullptr ? verbs->Get(binding.Verb) : nullptr;
        if (verb == nullptr)
            return {};
        if (verb->Kind != VerbKind::Instant)
            return "is a lease, which an event cannot hold";
        if (scope == AuthoredScope::Cosmetic && verb->Scope != AuthoredScope::Cosmetic)
            return "changes gameplay, which a cosmetic event may not";
        return {};
    }

    bool FitsEveryArgument(const AuthoredValue& value, const VerbCompiledInput& input)
    {
        return std::ranges::all_of(input.Destinations, [&value](const VerbInputDestination& destination) {
            return AuthoredValueSatisfiesField(value, destination.Expected);
        });
    }

    bool TakesFromAnEvent(const CompiledVerbBinding& binding, std::string_view input)
    {
        return input != kAnimSelfInput
            && std::ranges::find(binding.Inputs, input, &VerbCompiledInput::Name) != binding.Inputs.end();
    }
}

void AnimRigBinder::BindEvents(const AnimRigData& rig)
{
    VerbBindingEnvironment environment = MakeVerbBindingEnvironment(WorldRef);
    environment.DataAssets = &Data;

    // A record that fails to compile is the binding file's problem: its events stay
    // unresolved and the rig still animates.
    for (std::size_t b = 0; b < rig.BindingSetPaths.size(); ++b)
    {
        const std::string& path = rig.BindingSetPaths[b];
        const std::string field = std::format("$.data.bindings[{}]", b);
        if (Load<VerbBindingLibrary>(path, kVerbBindingsTypeName, Out.RigPath, field) == nullptr)
            continue;
        if (environment.Verbs == nullptr)
        {
            Warning("anim.event.no_catalog", Out.RigPath, field,
                    "This World declares no authored vocabulary, so none of the rig's bindings can resolve.");
            continue;
        }
        std::vector<std::string> errors;
        const DataAssetHandle handle = Data.Find(path);
        if (b == 0)
            Out.Bindings.InstantiateFrom(Data, handle, environment, errors);
        else
            Out.Bindings.AppendFrom(Data, handle, environment, errors);
        for (std::string& error : errors)
            Warning("anim.event.binding_invalid", path, {}, std::move(error));
    }

    // A lifecycle event supplies one input, a tag: the behavior's or the section's.
    const auto bindLifecycle = [&](const AnimLifecycleDecl& decl, std::string_view inputName, GameplayTagId tag,
                                   const std::string& asset, const std::string& field,
                                   const std::string& owner) {
        AnimBoundEvent event;
        event.Scope = decl.Scope;
        event.Binding = MakeVerbBindingKey(decl.Binding);
        event.BindingText = decl.Binding;
        const CompiledVerbBinding* binding = Out.Bindings.Find(event.Binding);
        if (binding == nullptr)
        {
            Warning("anim.event.binding_unknown", asset, field,
                    std::format("{} {} names binding '{}', which none of the rig's bindings declares.", owner, field,
                                decl.Binding));
            return event;
        }
        bool resolved = true;
        if (const std::string_view problem = EventVerbProblem(environment.Verbs, *binding, decl.Scope); !problem.empty())
        {
            Warning("anim.event.scope_mismatch", asset, field,
                    std::format("{} {} names binding '{}', whose verb {}.", owner, field, decl.Binding, problem));
            resolved = false;
        }
        const AuthoredValue value = AuthoredValue::Tag(tag);
        event.Inputs.resize(binding->Inputs.size());
        for (std::size_t i = 0; i < binding->Inputs.size(); ++i)
        {
            const VerbCompiledInput& input = binding->Inputs[i];
            if (input.Name == kAnimSelfInput)
            {
                resolved = BindSelf(input, i, asset, field, event) && resolved;
                continue;
            }
            if (input.Name != inputName || !FitsEveryArgument(value, input))
            {
                Warning("anim.event.input_invalid", asset, field,
                        std::format("Binding '{}' takes '{}', but a lifecycle event supplies only '{}', a tag, to a "
                                    "gameplay tag argument.",
                                    decl.Binding, input.Name, inputName));
                resolved = false;
                continue;
            }
            event.Inputs[i] = value;
        }
        event.Resolved = resolved;
        return event;
    };

    for (AnimBoundBehavior& behavior : Out.Behaviors)
    {
        if (behavior.Policy.OnEntered)
            behavior.Entered = bindLifecycle(*behavior.Policy.OnEntered, kAnimLifecycleBehaviorInput, behavior.Tag,
                                             behavior.DeclaredIn, "on_entered", "'" + behavior.Name + "'");
        if (behavior.Policy.OnExited)
            behavior.Exited = bindLifecycle(*behavior.Policy.OnExited, kAnimLifecycleBehaviorInput, behavior.Tag,
                                            behavior.DeclaredIn, "on_exited", "'" + behavior.Name + "'");
    }
    for (AnimBoundFlow& flow : Out.Flows)
        for (AnimBoundFlowSection& section : flow.Sections)
        {
            if (flow.SectionEnteredDecl)
                section.Entered = bindLifecycle(*flow.SectionEnteredDecl, kAnimSectionLifecycleInput, section.Tag,
                                                flow.Path, "on_section_entered", "Section '" + section.TagName + "'");
            if (flow.SectionExitedDecl)
                section.Exited = bindLifecycle(*flow.SectionExitedDecl, kAnimSectionLifecycleInput, section.Tag,
                                               flow.Path, "on_section_exited", "Section '" + section.TagName + "'");
        }

    for (AnimBoundContent& content : Out.Contents)
    {
        const AnimationClipData* clip = Clips != nullptr ? Clips->Get(content.Clip) : nullptr;
        if (clip == nullptr)
            continue;
        for (std::size_t e = 0; e < clip->Events.size(); ++e)
        {
            content.Events.push_back(
                BindClipEvent(clip->Events[e], environment, content.Path, std::format("$.events[{}]", e)));
        }
    }
}

bool AnimRigBinder::BindSelf(const VerbCompiledInput& input, std::size_t slot, const std::string& asset,
                             const std::string& field, AnimBoundEvent& event)
{
    event.SelfInput = slot;
    if (FitsEveryArgument(AuthoredValue::Entity(EntityId{}), input))
        return true;
    Warning("anim.event.input_invalid", asset, field,
            std::format("Binding '{}' takes '{}', the entity that plays the animation, for an argument that is not an "
                        "entity.",
                        event.BindingText, kAnimSelfInput));
    return false;
}

AnimBoundEvent AnimRigBinder::BindClipEvent(const AnimationClipEvent& event, const VerbBindingEnvironment& environment,
                                            const std::string& asset, const std::string& field)
{
    AnimBoundEvent bound;
    bound.Key = event.Key;
    bound.Time = event.Time;
    bound.Scope = event.Scope;
    bound.MinWeight = event.MinWeight;
    bound.Binding = MakeVerbBindingKey(event.Binding);
    bound.BindingText = event.Binding;

    const CompiledVerbBinding* binding = Out.Bindings.Find(bound.Binding);
    if (binding == nullptr)
    {
        Warning("anim.event.binding_unknown", asset, field,
                std::format("Event {} names binding '{}', which none of the rig's bindings declares.", event.Key,
                            event.Binding));
        return bound;
    }
    bool resolved = true;
    if (const std::string_view problem = EventVerbProblem(environment.Verbs, *binding, event.Scope); !problem.empty())
    {
        Warning("anim.event.scope_mismatch", asset, field,
                std::format("Event {} names binding '{}', whose verb {}.", event.Key, event.Binding, problem));
        resolved = false;
    }
    bound.Inputs.resize(binding->Inputs.size());
    for (std::size_t i = 0; i < binding->Inputs.size(); ++i)
        resolved = BindClipInput(event, binding->Inputs[i], i, environment, asset, field, bound) && resolved;
    for (const VerbBindingArgument& supplied : event.Inputs)
        if (!TakesFromAnEvent(*binding, supplied.Key))
        {
            Warning("anim.event.input_unused", asset, field,
                    std::format("Event {} supplies '{}', which binding '{}' does not take from an event.", event.Key,
                                supplied.Key, event.Binding));
            resolved = false;
        }
    bound.Resolved = resolved;
    return bound;
}

// Converted now, so a crossing only copies it.
bool AnimRigBinder::BindClipInput(const AnimationClipEvent& event, const VerbCompiledInput& input, std::size_t slot,
                                  const VerbBindingEnvironment& environment, const std::string& asset,
                                  const std::string& field, AnimBoundEvent& bound)
{
    if (input.Name == kAnimSelfInput)
        return BindSelf(input, slot, asset, field, bound);
    const auto supplied = std::ranges::find(event.Inputs, input.Name, &VerbBindingArgument::Key);
    if (supplied == event.Inputs.end())
    {
        Warning("anim.event.input_missing", asset, field,
                std::format("Event {} supplies no '{}', which binding '{}' takes.", event.Key, input.Name,
                            event.Binding));
        return false;
    }
    std::vector<std::string> errors;
    if (CompileVerbInputValue(*supplied, input, environment, event.Binding, bound.Inputs[slot], errors))
        return true;
    for (const std::string& error : errors)
        Warning("anim.event.input_invalid", asset, field, std::format("Event {}: {}", event.Key, error));
    return false;
}

void AnimRigBinder::ValidateBlendspaceGameplayEvents()
{
    const auto gameplayTrack = [&](int content) {
        std::vector<std::pair<float, VerbBindingKey>> track;
        if (content < 0 || static_cast<std::size_t>(content) >= Out.Contents.size())
            return track;
        for (const AnimBoundEvent& event : Out.Contents[static_cast<std::size_t>(content)].Events)
            if (event.Scope == AuthoredScope::Gameplay)
                track.emplace_back(event.Time, event.Binding);
        std::ranges::sort(track);
        return track;
    };
    for (const AnimBoundBlendspace& space : Out.Blendspaces)
    {
        if (space.Samples.empty())
            continue;
        const auto first = gameplayTrack(space.Samples.front().Content);
        for (std::size_t s = 1; s < space.Samples.size(); ++s)
        {
            if (gameplayTrack(space.Samples[s].Content) == first)
                continue;
            Error("anim.blendspace.gameplay_events", space.Path, std::format("$.data.samples[{}]", s),
                  "Every sample of a blendspace carries the same gameplay events at the same times: the mix "
                  "plays its heaviest sample's marks, and the weights must not decide what gameplay hears.");
            break;
        }
    }
}
