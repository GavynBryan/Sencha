#include "CookProfile.h"

#include "json/JsonObjectEdit.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <format>
#include <optional>
#include <unordered_set>

namespace
{
    constexpr const char* DispositionName(CookOutputDisposition disposition)
    {
        switch (disposition)
        {
        case CookOutputDisposition::Publish: return "publish";
        case CookOutputDisposition::Preserve: return "preserve";
        case CookOutputDisposition::Withdraw: return "withdraw";
        }
        return "preserve";
    }

    bool ParseDisposition(std::string_view name, CookOutputDisposition& out)
    {
        if (name == "publish")
            out = CookOutputDisposition::Publish;
        else if (name == "preserve")
            out = CookOutputDisposition::Preserve;
        else if (name == "withdraw")
            out = CookOutputDisposition::Withdraw;
        else
            return false;
        return true;
    }

    CookOutputPolicy Policy(std::string_view family, CookOutputDisposition disposition)
    {
        return CookOutputPolicy{ std::string(family), disposition };
    }

    constexpr std::string_view kBrushCleanup = "brushCleanup";
    constexpr std::string_view kBake = "bake";

    JsonValue BlockRead(const CookProfile& profile, std::string_view key)
    {
        const JsonValue* read = profile.AsRead.Find(key);
        return read != nullptr ? *read : JsonValue(JsonValue::Object{});
    }

    JsonValue WriteBrushCleanup(const CookProfile& profile)
    {
        JsonValue block = BlockRead(profile, kBrushCleanup);
        for (const CookBrushCleanupSwitch& key : kCookBrushCleanupSwitches)
            SetMember(block, key.Key, JsonValue(profile.BrushCleanup.*key.Field));
        return block;
    }

    JsonValue WriteBake(const CookProfile& profile)
    {
        JsonValue block = BlockRead(profile, kBake);
        for (const CookBakeNumber& number : kCookBakeNumbers)
            SetMember(block, number.Key, JsonValue(profile.Bake.*number.Field));
        for (const CookBakeColor& color : kCookBakeColors)
        {
            const CookLightColor& light = profile.Bake.*color.Field;
            SetMember(block, color.Key, JsonValue(JsonValue::Array(light.begin(), light.end())));
        }
        return block;
    }

    // In both, an absent block, or an absent key in it, keeps the default.
    bool ReadBrushCleanup(const JsonValue& block, CookBrushCleanup& cleanup, std::string& error)
    {
        if (!block.IsObject())
        {
            error = "cook profile brushCleanup must be an object";
            return false;
        }
        for (const CookBrushCleanupSwitch& key : kCookBrushCleanupSwitches)
            if (const JsonValue* on = block.Find(key.Key); on != nullptr)
            {
                if (!on->IsBool())
                {
                    error = std::format("cook profile brushCleanup.{} must be a boolean", key.Key);
                    return false;
                }
                cleanup.*key.Field = on->AsBool();
            }
        return true;
    }

    std::optional<CookLightColor> ReadLight(const JsonValue& value)
    {
        CookLightColor light{};
        if (!value.IsArray() || value.Size() != light.size() || !std::ranges::all_of(value.AsArray(), &JsonValue::IsNumber))
            return std::nullopt;
        std::ranges::transform(value.AsArray(), light.begin(), [](const JsonValue& channel) { return channel.AsNumber(); });
        return IsCookLight(light) ? std::optional(light) : std::nullopt;
    }

    bool ReadBake(const JsonValue& block, CookBakeSettings& bake, std::string& error)
    {
        if (!block.IsObject())
        {
            error = "cook profile bake must be an object";
            return false;
        }
        for (const CookBakeNumber& number : kCookBakeNumbers)
            if (const JsonValue* value = block.Find(number.Key); value != nullptr)
            {
                if (!value->IsNumber() || !(value->AsNumber() >= number.Min && value->AsNumber() <= number.Max))
                {
                    error = std::format("cook profile bake.{} must be a number from {} to {}", number.Key, number.Min,
                                        number.Max);
                    return false;
                }
                bake.*number.Field = value->AsNumber();
            }
        for (const CookBakeColor& color : kCookBakeColors)
            if (const JsonValue* value = block.Find(color.Key); value != nullptr)
            {
                const std::optional<CookLightColor> light = ReadLight(*value);
                if (!light)
                {
                    error = std::format("cook profile bake.{} must be three numbers, none below zero", color.Key);
                    return false;
                }
                bake.*color.Field = *light;
            }
        return true;
    }

    CookProfile FullProfile()
    {
        return CookProfile{
            .Id = std::string(kFullCookProfileId),
            .Name = "Full",
            .TargetSteps = {
                std::string(CookStepIds::RenderMeshes),
                std::string(CookStepIds::Collision),
                std::string(CookStepIds::ReferencedAssets),
                std::string(CookStepIds::DirectLightmap),
                std::string(CookStepIds::AmbientOcclusion),
                std::string(CookStepIds::IrradianceProbes),
                std::string(CookStepIds::Navigation),
                std::string(CookStepIds::Acoustics),
            },
            .OutputPolicies = {
                Policy(CookOutputFamilies::Structure, CookOutputDisposition::Publish),
                Policy(CookOutputFamilies::Collision, CookOutputDisposition::Publish),
                Policy(CookOutputFamilies::ReferencedAssets, CookOutputDisposition::Publish),
                Policy(CookOutputFamilies::DirectLightmap, CookOutputDisposition::Publish),
                Policy(CookOutputFamilies::AmbientOcclusion, CookOutputDisposition::Publish),
                Policy(CookOutputFamilies::IrradianceProbes, CookOutputDisposition::Publish),
                Policy(CookOutputFamilies::Navigation, CookOutputDisposition::Publish),
                Policy(CookOutputFamilies::Acoustics, CookOutputDisposition::Publish),
            },
            .BuiltIn = true,
        };
    }

    CookProfile LightingOnlyProfile()
    {
        return CookProfile{
            .Id = "lighting_only",
            .Name = "Lighting Only",
            .TargetSteps = {
                std::string(CookStepIds::DirectLightmap),
                std::string(CookStepIds::AmbientOcclusion),
                std::string(CookStepIds::IrradianceProbes),
            },
            .OutputPolicies = {
                Policy(CookOutputFamilies::Structure, CookOutputDisposition::Preserve),
                Policy(CookOutputFamilies::Collision, CookOutputDisposition::Preserve),
                Policy(CookOutputFamilies::ReferencedAssets, CookOutputDisposition::Preserve),
                Policy(CookOutputFamilies::DirectLightmap, CookOutputDisposition::Publish),
                Policy(CookOutputFamilies::AmbientOcclusion, CookOutputDisposition::Publish),
                Policy(CookOutputFamilies::IrradianceProbes, CookOutputDisposition::Publish),
                Policy(CookOutputFamilies::Navigation, CookOutputDisposition::Preserve),
                Policy(CookOutputFamilies::Acoustics, CookOutputDisposition::Preserve),
            },
            .BuiltIn = true,
        };
    }

    CookProfile NoLightingProfile()
    {
        return CookProfile{
            .Id = "no_lighting",
            .Name = "No Lighting",
            .TargetSteps = {
                std::string(CookStepIds::RenderMeshes),
                std::string(CookStepIds::Collision),
                std::string(CookStepIds::ReferencedAssets),
                std::string(CookStepIds::Navigation),
                std::string(CookStepIds::Acoustics),
            },
            .OutputPolicies = {
                Policy(CookOutputFamilies::Structure, CookOutputDisposition::Publish),
                Policy(CookOutputFamilies::Collision, CookOutputDisposition::Publish),
                Policy(CookOutputFamilies::ReferencedAssets, CookOutputDisposition::Publish),
                Policy(CookOutputFamilies::DirectLightmap, CookOutputDisposition::Withdraw),
                Policy(CookOutputFamilies::AmbientOcclusion, CookOutputDisposition::Withdraw),
                Policy(CookOutputFamilies::IrradianceProbes, CookOutputDisposition::Withdraw),
                Policy(CookOutputFamilies::Navigation, CookOutputDisposition::Publish),
                Policy(CookOutputFamilies::Acoustics, CookOutputDisposition::Publish),
            },
            .BuiltIn = true,
        };
    }
}

bool IsCookLight(const CookLightColor& light)
{
    return std::ranges::all_of(light, [](double channel) { return std::isfinite(channel) && channel >= 0.0; });
}

std::span<const CookProfile> BuiltInCookProfiles()
{
    static const std::array<CookProfile, 3> profiles{
        FullProfile(), LightingOnlyProfile(), NoLightingProfile()
    };
    return profiles;
}

std::vector<CookProfile> ResolveCookProfiles(std::span<const CookProfile> projectProfiles)
{
    const std::span<const CookProfile> builtIns = BuiltInCookProfiles();
    std::vector<CookProfile> result(builtIns.begin(), builtIns.end());
    result.reserve(result.size() + projectProfiles.size());
    for (const CookProfile& source : projectProfiles)
    {
        CookProfile profile = source;
        profile.BuiltIn = false;
        result.push_back(std::move(profile));
    }
    return result;
}

bool HasCookProfile(std::span<const CookProfile> projectProfiles, std::string_view id)
{
    const auto named = [id](const CookProfile& profile) { return profile.Id == id; };
    return std::ranges::any_of(BuiltInCookProfiles(), named) || std::ranges::any_of(projectProfiles, named);
}

JsonValue WriteCookProfiles(std::span<const CookProfile> profiles)
{
    JsonValue::Array array;
    for (const CookProfile& profile : profiles)
    {
        if (profile.BuiltIn)
            continue;

        JsonValue::Array steps;
        for (const std::string& step : profile.TargetSteps)
            steps.push_back(JsonValue(step));

        JsonValue::Object outputs;
        for (const CookOutputPolicy& policy : profile.OutputPolicies)
            outputs.emplace_back(policy.Family, JsonValue(DispositionName(policy.Disposition)));

        JsonValue written = profile.AsRead;
        SetMember(written, "id", JsonValue(profile.Id));
        SetMember(written, "name", JsonValue(profile.Name));
        SetMember(written, "steps", JsonValue(std::move(steps)));
        SetMember(written, "outputs", JsonValue(std::move(outputs)));
        SetMember(written, kBrushCleanup, WriteBrushCleanup(profile));
        SetMember(written, kBake, WriteBake(profile));
        array.push_back(std::move(written));
    }
    return JsonValue(std::move(array));
}

bool ReadCookProfiles(const JsonValue& value,
                      std::vector<CookProfile>& out,
                      std::string* error)
{
    const auto fail = [error](std::string message)
    {
        if (error != nullptr)
            *error = std::move(message);
        return false;
    };

    if (!value.IsArray())
        return fail("cookProfiles must be an array");

    std::unordered_set<std::string> profileIds;
    for (const CookProfile& builtIn : BuiltInCookProfiles())
        profileIds.insert(builtIn.Id);

    std::vector<CookProfile> profiles;
    for (const JsonValue& entry : value.AsArray())
    {
        if (!entry.IsObject())
            return fail("cook profile must be an object");
        const JsonValue* id = entry.Find("id");
        const JsonValue* name = entry.Find("name");
        const JsonValue* steps = entry.Find("steps");
        const JsonValue* outputs = entry.Find("outputs");
        if (id == nullptr || !id->IsString() || id->AsString().empty())
            return fail("cook profile requires a non-empty string id");
        if (name == nullptr || !name->IsString() || name->AsString().empty())
            return fail("cook profile requires a non-empty string name");
        if (steps == nullptr || !steps->IsArray())
            return fail("cook profile requires a steps array");
        if (outputs == nullptr || !outputs->IsObject())
            return fail("cook profile requires an outputs object");
        if (!profileIds.insert(id->AsString()).second)
            return fail("duplicate cook profile id '" + id->AsString() + "'");

        CookProfile profile;
        profile.Id = id->AsString();
        profile.Name = name->AsString();
        std::unordered_set<std::string> stepIds;
        for (const JsonValue& step : steps->AsArray())
        {
            if (!step.IsString())
                return fail("cook profile step ids must be strings");
            if (!stepIds.insert(step.AsString()).second)
                return fail("duplicate cook profile step '" + step.AsString() + "'");
            profile.TargetSteps.push_back(step.AsString());
        }
        std::unordered_set<std::string> outputFamilies;
        for (const auto& [family, dispositionValue] : outputs->AsObject())
        {
            if (!dispositionValue.IsString())
                return fail("cook output dispositions must be strings");
            if (!outputFamilies.insert(family).second)
                return fail("duplicate cook output family '" + family + "'");
            CookOutputDisposition disposition;
            if (!ParseDisposition(dispositionValue.AsString(), disposition))
                return fail("unknown cook output disposition '" + dispositionValue.AsString() + "'");
            profile.OutputPolicies.push_back(CookOutputPolicy{ family, disposition });
        }
        std::string wrong;
        if (const JsonValue* cleanup = entry.Find(kBrushCleanup);
            cleanup != nullptr && !ReadBrushCleanup(*cleanup, profile.BrushCleanup, wrong))
            return fail(std::move(wrong));
        if (const JsonValue* bake = entry.Find(kBake); bake != nullptr && !ReadBake(*bake, profile.Bake, wrong))
            return fail(std::move(wrong));
        profile.AsRead = entry;
        profiles.push_back(std::move(profile));
    }

    out = std::move(profiles);
    return true;
}
