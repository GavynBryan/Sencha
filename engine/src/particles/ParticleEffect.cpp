#include <particles/ParticleEffect.h>

#include <core/metadata/DataSchemaFields.h>
#include <math/Angle.h>
#include <render/decal_marks/DecalMarkDefinition.h>

#include <algorithm>
#include <cmath>
#include <format>
#include <limits>
#include <memory>
#include <utility>

namespace
{
using DataField::Field;

constexpr float kMaxSeconds = 3600.0f;
constexpr float kMaxDrag = 100.0f;
constexpr float kMaxEmissive = 1000.0f;
constexpr float kMaxRate = 100000.0f;
constexpr float kMaxPerMetre = 1000.0f;
constexpr float kMaxWindResponse = 10.0f;
constexpr float kMaxTurbulence = 100.0f;
constexpr float kMaxTurbulenceFrequency = 100.0f;
constexpr std::uint32_t kMaxRaysPerEmitter = 65536;
constexpr float kMaxStretchSeconds = 10.0f;
constexpr float kMaxStretchMetres = 100.0f;
constexpr float kMaxFarDistance = 100000.0f;

template <typename T>
struct NamedValue
{
    std::string_view Name;
    T Value;
};

constexpr NamedValue<ParticleContactResponse> kContactResponses[] = {
    { "bounce", ParticleContactResponse::Bounce },
    { "stop", ParticleContactResponse::Stop },
    { "destroy", ParticleContactResponse::Destroy },
};
constexpr NamedValue<ParticleRayShortfall> kRayShortfalls[] = {
    { "skip", ParticleRayShortfall::Skip },
    { "destroy", ParticleRayShortfall::Destroy },
};
constexpr NamedValue<ParticleFacing> kFacings[] = {
    { "camera", ParticleFacing::Camera },
    { "velocity", ParticleFacing::Velocity },
    { "upright", ParticleFacing::Upright },
    { "flat", ParticleFacing::Flat },
};
constexpr NamedValue<ParticleFacingAxis> kFacingAxes[] = {
    { "up", ParticleFacingAxis::Up },
    { "normal", ParticleFacingAxis::Normal },
};
constexpr NamedValue<ParticleRenderMode> kRenderModes[] = {
    { "billboard", ParticleRenderMode::Billboard },
    { "ribbon", ParticleRenderMode::Ribbon },
    { "mesh", ParticleRenderMode::Mesh },
};
constexpr NamedValue<ParticleMeshOrient> kMeshOrients[] = {
    { "tumble", ParticleMeshOrient::Tumble },
    { "velocity", ParticleMeshOrient::Velocity },
};
constexpr NamedValue<ParticleUnseenPolicy> kUnseenPolicies[] = {
    { "simulate", ParticleUnseenPolicy::Simulate },
    { "pause", ParticleUnseenPolicy::Pause },
};

// A failed read names the field it failed at; every reader below returns false
// with `error` set, or true with its value written (or left at its default
// when the member is absent).
class FieldReader
{
public:
    FieldReader(const JsonValue& object, std::string path, std::string& error)
        : Object(object)
        , Path(std::move(path))
        , Error(error)
    {
    }

    [[nodiscard]] std::string PathOf(std::string_view key) const
    {
        return key.empty() ? Path : std::format("{}.{}", Path, key);
    }

    bool Fail(std::string_view key, std::string_view expected) const
    {
        Error = std::format("{}: {}", PathOf(key), expected);
        return false;
    }

    bool Number(std::string_view key, float& out, float minimum, float maximum) const
    {
        const JsonValue* value = Object.Find(key);
        if (value == nullptr)
            return true;
        if (!value->IsNumber() || !std::isfinite(value->AsNumber()) || value->AsNumber() < minimum
            || value->AsNumber() > maximum)
            return Fail(key, std::format("a number from {} to {}", minimum, maximum));
        out = static_cast<float>(value->AsNumber());
        return true;
    }

    bool Count(std::string_view key, std::uint32_t& out, std::uint32_t minimum, std::uint32_t maximum) const
    {
        const JsonValue* value = Object.Find(key);
        if (value == nullptr)
            return true;
        if (!IsWhole(value, minimum, maximum))
            return Fail(key, std::format("a whole number from {} to {}", minimum, maximum));
        out = static_cast<std::uint32_t>(value->AsNumber());
        return true;
    }

    // [min, max], both within [minimum, maximum].
    bool Range(std::string_view key, ParticleRange& out, float minimum, float maximum) const
    {
        const JsonValue* value = Object.Find(key);
        if (value == nullptr)
            return true;
        if (!value->IsArray() || value->AsArray().size() != 2)
            return Fail(key, "two numbers, the least and the most");
        float ends[2]{};
        for (std::size_t end = 0; end < 2; ++end)
        {
            const JsonValue& number = value->AsArray()[end];
            if (!number.IsNumber() || !std::isfinite(number.AsNumber()) || number.AsNumber() < minimum
                || number.AsNumber() > maximum)
                return Fail(key, std::format("numbers from {} to {}", minimum, maximum));
            ends[end] = static_cast<float>(number.AsNumber());
        }
        if (ends[0] > ends[1])
            return Fail(key, "the least first, then the most");
        out = { ends[0], ends[1] };
        return true;
    }

    bool Vector(std::string_view key, Vec3d& out) const
    {
        const JsonValue* value = Object.Find(key);
        if (value == nullptr)
            return true;
        if (!value->IsArray() || value->AsArray().size() != 3)
            return Fail(key, "three numbers");
        for (std::size_t axis = 0; axis < 3; ++axis)
        {
            const JsonValue& number = value->AsArray()[axis];
            if (!number.IsNumber() || !std::isfinite(number.AsNumber()))
                return Fail(key, "three finite numbers");
            out[axis] = static_cast<float>(number.AsNumber());
        }
        return true;
    }

    bool Flag(std::string_view key, bool& out) const
    {
        const JsonValue* value = Object.Find(key);
        if (value == nullptr)
            return true;
        if (!value->IsBool())
            return Fail(key, "true or false");
        out = value->AsBool();
        return true;
    }

    bool Text(std::string_view key, std::string& out) const
    {
        const JsonValue* value = Object.Find(key);
        if (value == nullptr)
            return true;
        if (!value->IsString() || value->AsString().empty())
            return Fail(key, "a path");
        out = value->AsString();
        return true;
    }

    template <typename T, std::size_t N>
    bool Choice(std::string_view key, T& out, const NamedValue<T> (&choices)[N], std::string_view expected) const
    {
        const JsonValue* value = Object.Find(key);
        if (value == nullptr)
            return true;
        for (const NamedValue<T>& choice : choices)
            if (value->IsString() && value->AsString() == choice.Name)
            {
                out = choice.Value;
                return true;
            }
        return Fail(key, expected);
    }

    bool Shape(ParticleSpawnShape& out) const
    {
        const JsonValue* value = Object.Find("shape");
        if (value == nullptr)
            return true;
        if (value->IsString() && value->AsString() == "point")
            out = ParticleSpawnShape::Point;
        else if (value->IsString() && value->AsString() == "sphere")
            out = ParticleSpawnShape::Sphere;
        else if (value->IsString() && value->AsString() == "cone")
            out = ParticleSpawnShape::Cone;
        else
            return Fail("shape", "point, sphere or cone");
        return true;
    }

    template <typename T, typename ReadKey>
    bool Curve(std::string_view key, ParticleLifetimeTable<T>& out, ReadKey readKey) const
    {
        const JsonValue* value = Object.Find(key);
        if (value == nullptr)
            return true;
        if (!value->IsArray() || value->AsArray().empty() || value->AsArray().size() > kMaxParticleCurveKeys)
            return Fail(key, std::format("from 1 to {} keys", kMaxParticleCurveKeys));
        std::vector<ParticleCurveKey<T>> keys;
        for (std::size_t index = 0; index < value->AsArray().size(); ++index)
        {
            const JsonValue& entry = value->AsArray()[index];
            const FieldReader reader(entry, std::format("{}[{}]", PathOf(key), index), Error);
            float at = -1.0f;
            if (!entry.IsObject() || entry.Find("at") == nullptr)
                return reader.Fail("at", "a point in life from 0 to 1");
            if (!reader.Number("at", at, 0.0f, 1.0f))
                return false;
            if (!keys.empty() && at <= keys.back().At)
                return reader.Fail("at", "after the key before it");
            T sample{};
            if (!readKey(reader, entry, sample))
                return false;
            keys.push_back({ at, sample });
        }
        out = BakeParticleLifetimeTable<T>(keys);
        return true;
    }

private:
    static bool IsWhole(const JsonValue* value, std::uint32_t minimum, std::uint32_t maximum)
    {
        if (!value->IsNumber())
            return false;
        const double number = value->AsNumber();
        return std::isfinite(number) && number == std::floor(number) && number >= minimum && number <= maximum;
    }

    const JsonValue& Object;
    std::string Path;
    std::string& Error;
};

template <typename T>
void Fill(ParticleLifetimeTable<T>& table, const T& value)
{
    table.Samples.fill(value);
}

// The settings of an emitter that decide which of its other members it reads.
struct EmitterChoices
{
    ParticleSpawnShape Shape = ParticleSpawnShape::Point;
    ParticleRenderMode Render = ParticleRenderMode::Billboard;
    ParticleFacing Facing = ParticleFacing::Camera;
    float Additive = 0.0f;
    float Turbulence = 0.0f;
    bool Collides = false;
    ParticleContactResponse Response = ParticleContactResponse::Bounce;
    bool NamesContactEffectOrMark = false;
};

// A setting that cannot be read is left at its default; the emitter's own read refuses it.
EmitterChoices ReadEmitterChoices(const JsonValue& emitter)
{
    std::string unread;
    const FieldReader reader(emitter, {}, unread);
    EmitterChoices choices;
    std::string contactEffect;
    std::string contactMark;
    (void)reader.Shape(choices.Shape);
    (void)reader.Choice("render", choices.Render, kRenderModes, {});
    (void)reader.Choice("facing", choices.Facing, kFacings, {});
    (void)reader.Number("additive", choices.Additive, 0.0f, 1.0f);
    (void)reader.Number("turbulence", choices.Turbulence, 0.0f, kMaxTurbulence);
    (void)reader.Flag("collides", choices.Collides);
    (void)reader.Choice("on_contact", choices.Response, kContactResponses, {});
    (void)reader.Text("contact_effect", contactEffect);
    (void)reader.Text("contact_mark", contactMark);
    choices.NamesContactEffectOrMark = !contactEffect.empty() || !contactMark.empty();
    return choices;
}

constexpr ParticleFieldUse ReadIf(bool read, ParticleFieldUse otherwise)
{
    return read ? ParticleFieldUse::Read : otherwise;
}

bool IsQuad(const EmitterChoices& choices)
{
    return choices.Render == ParticleRenderMode::Billboard;
}

bool IsMesh(const EmitterChoices& choices)
{
    return choices.Render == ParticleRenderMode::Mesh;
}

// A quad facing the camera or lying flat, and a mesh, turn; a ribbon and a quad
// standing upright or along its velocity keep their turn.
bool Turns(const EmitterChoices& choices)
{
    return IsMesh(choices)
        || (IsQuad(choices) && (choices.Facing == ParticleFacing::Camera || choices.Facing == ParticleFacing::Flat));
}

bool GoesByAnAxis(const EmitterChoices& choices)
{
    return IsQuad(choices) && (choices.Facing == ParticleFacing::Upright || choices.Facing == ParticleFacing::Flat);
}

bool StretchesAlongVelocity(const EmitterChoices& choices)
{
    return IsQuad(choices) && choices.Facing == ParticleFacing::Velocity;
}

ParticleFieldUse WhileColliding(const EmitterChoices& choices)
{
    return ReadIf(choices.Collides, ParticleFieldUse::Idle);
}

ParticleFieldUse WhileBouncing(const EmitterChoices& choices)
{
    return choices.Response == ParticleContactResponse::Bounce ? WhileColliding(choices) : ParticleFieldUse::Refused;
}

bool IsStill(const ParticleRange& range)
{
    return range.Min == 0.0f && range.Max == 0.0f;
}

auto ScalarKey(float minimum, float maximum)
{
    return [minimum, maximum](const FieldReader& key, const JsonValue& entry, float& value) {
        if (entry.Find("value") == nullptr)
            return key.Fail("value", std::format("a number from {} to {}", minimum, maximum));
        return key.Number("value", value, minimum, maximum);
    };
}

// Whether a member holds what the compiler reads in its absence, so that where the
// member is refused it changes nothing. A value that cannot be read is not inert;
// the bounds are any number, since every inert value lies within the real ones.
class InertReader
{
public:
    explicit InertReader(const JsonValue& record)
        : Reader(record, {}, Unread)
        , Record(record)
    {
    }
    InertReader(const InertReader&) = delete;
    InertReader& operator=(const InertReader&) = delete;

    [[nodiscard]] bool Number(std::string_view key, float inert) const
    {
        float value = inert;
        return Reader.Number(key, value, -kAny, kAny) && value == inert;
    }

    [[nodiscard]] bool Count(std::string_view key, std::uint32_t inert) const
    {
        std::uint32_t value = inert;
        return Reader.Count(key, value, 0, std::numeric_limits<std::uint32_t>::max()) && value == inert;
    }

    [[nodiscard]] bool Still(std::string_view key) const
    {
        ParticleRange value;
        return Reader.Range(key, value, -kAny, kAny) && IsStill(value);
    }

    [[nodiscard]] bool Unset(std::string_view key) const { return Record.Find(key) == nullptr; }

    [[nodiscard]] bool Off(std::string_view key) const
    {
        bool value = false;
        return Reader.Flag(key, value) && !value;
    }

    template <typename T, std::size_t N>
    [[nodiscard]] bool Choice(std::string_view key, const NamedValue<T> (&choices)[N], T inert) const
    {
        T value = inert;
        return Reader.Choice(key, value, choices, {}) && value == inert;
    }

    [[nodiscard]] bool Empty(std::string_view key) const
    {
        const JsonValue* value = Record.Find(key);
        return value == nullptr || (value->IsArray() && value->AsArray().empty());
    }

    [[nodiscard]] bool Solid(std::string_view key) const
    {
        ParticleLifetimeTable<float> table;
        Fill(table, 1.0f);
        return Reader.Curve(key, table, ScalarKey(-kAny, kAny))
            && std::ranges::all_of(table.Samples, [](float opacity) { return opacity == 1.0f; });
    }

    [[nodiscard]] bool OneCell(std::string_view key) const
    {
        const JsonValue* value = Record.Find(key);
        if (value == nullptr)
            return true;
        if (!value->IsObject())
            return false;
        const InertReader cells(*value);
        return cells.Count("columns", 1) && cells.Count("rows", 1);
    }

private:
    static constexpr float kAny = std::numeric_limits<float>::max();

    std::string Unread;
    FieldReader Reader;
    const JsonValue& Record;
};

struct EmitterFieldRule
{
    std::string_view Member;
    ParticleFieldUse (*Use)(const EmitterChoices&);
    bool (*Inert)(const InertReader&);
    // Why the compiler refuses the member where it is Refused and not inert.
    std::string_view Refusal;
};

constexpr ParticleFieldUse kRefused = ParticleFieldUse::Refused;
constexpr ParticleFieldUse kIdle = ParticleFieldUse::Idle;

// A member that is only ever idle is kept, unread, whatever it holds.
bool NeverRefused(const InertReader&)
{
    return true;
}

constexpr std::string_view kTurns = "only a quad facing the camera or lying flat, or a mesh, turns";
constexpr std::string_view kStretches = "only a quad facing its velocity stretches";

// Every member not listed is always read.
const EmitterFieldRule kEmitterFieldRules[] = {
    { "radius", [](const EmitterChoices& c) { return ReadIf(c.Shape == ParticleSpawnShape::Sphere, kRefused); },
      [](const InertReader& r) { return r.Number("radius", 0.0f); }, "only a sphere has a radius" },
    { "angle", [](const EmitterChoices& c) { return ReadIf(c.Shape == ParticleSpawnShape::Cone, kRefused); },
      [](const InertReader& r) { return r.Number("angle", 180.0f); }, "only a cone has an angle" },
    { "rotation", [](const EmitterChoices& c) { return ReadIf(Turns(c), kRefused); },
      [](const InertReader& r) { return r.Still("rotation"); }, kTurns },
    { "spin", [](const EmitterChoices& c) { return ReadIf(Turns(c), kRefused); },
      [](const InertReader& r) { return r.Still("spin"); }, kTurns },
    { "turbulence_frequency", [](const EmitterChoices& c) { return ReadIf(c.Turbulence > 0.0f, kIdle); },
      NeverRefused, {} },
    { "on_contact", WhileColliding, NeverRefused, {} },
    { "restitution", WhileBouncing,
      [](const InertReader& r) { return r.Number("restitution", ParticleCollisionDefinition{}.Restitution); },
      "only a bouncing emitter keeps speed off a surface" },
    { "friction", WhileBouncing,
      [](const InertReader& r) { return r.Number("friction", ParticleCollisionDefinition{}.Friction); },
      "only a bouncing emitter loses speed along a surface" },
    { "bounces_per_step", WhileBouncing,
      [](const InertReader& r) { return r.Count("bounces_per_step", ParticleCollisionDefinition{}.BouncesPerStep); },
      "only a bouncing emitter bounces" },
    { "hits_characters", WhileColliding, NeverRefused, {} },
    { "max_rays", WhileColliding, NeverRefused, {} },
    { "out_of_rays", WhileColliding, NeverRefused, {} },
    { "contact_effect", WhileColliding, NeverRefused, {} },
    { "contact_mark", WhileColliding, NeverRefused, {} },
    { "contact_chance",
      [](const EmitterChoices& c) { return ReadIf(c.Collides && c.NamesContactEffectOrMark, kIdle); }, NeverRefused, {} },
    { "bursts", [](const EmitterChoices& c) { return ReadIf(c.Render != ParticleRenderMode::Ribbon, kRefused); },
      [](const InertReader& r) { return r.Empty("bursts"); },
      "a ribbon joins its particles one at a time in the order they spawn: no bursts" },
    { "opacity_over_life", [](const EmitterChoices& c) { return ReadIf(!IsMesh(c), kRefused); },
      [](const InertReader& r) { return r.Solid("opacity_over_life"); },
      "a mesh particle is opaque; shrink it away with size_over_life" },
    { "flipbook", [](const EmitterChoices& c) { return ReadIf(IsQuad(c), kRefused); },
      [](const InertReader& r) { return r.OneCell("flipbook"); }, "only a billboard shows a flipbook's frames" },
    { "additive", [](const EmitterChoices& c) { return ReadIf(!IsMesh(c), kRefused); },
      [](const InertReader& r) { return r.Number("additive", 0.0f); }, "a mesh particle is opaque" },
    { "lit", [](const EmitterChoices& c) { return ReadIf(!IsMesh(c), kRefused); },
      [](const InertReader& r) { return r.Off("lit"); }, "a mesh particle is always lit" },
    { "soft", [](const EmitterChoices& c) { return ReadIf(!IsMesh(c), kRefused); },
      [](const InertReader& r) { return r.Number("soft", 0.0f); }, "a mesh particle is opaque" },
    { "sort", [](const EmitterChoices& c) { return ReadIf(IsQuad(c) && c.Additive < 1.0f, kRefused); },
      [](const InertReader& r) { return r.Off("sort"); },
      "only a blended quad is sorted: a wholly additive one looks the same in any order, a ribbon keeps the order "
      "its particles spawned and a mesh is opaque" },
    { "mesh", [](const EmitterChoices& c) { return ReadIf(IsMesh(c), kRefused); },
      [](const InertReader& r) { return r.Unset("mesh"); }, "only an emitter drawn as meshes draws one" },
    { "orient", [](const EmitterChoices& c) { return ReadIf(IsMesh(c), kRefused); },
      [](const InertReader& r) { return r.Choice("orient", kMeshOrients, ParticleMeshOrient::Tumble); },
      "only a mesh particle turns this way" },
    { "facing", [](const EmitterChoices& c) { return ReadIf(IsQuad(c), kRefused); },
      [](const InertReader& r) { return r.Choice("facing", kFacings, ParticleFacing::Camera); },
      "only a billboard's quad has a facing" },
    { "facing_axis", [](const EmitterChoices& c) { return ReadIf(GoesByAnAxis(c), kRefused); },
      [](const InertReader& r) { return r.Choice("facing_axis", kFacingAxes, ParticleFacingAxis::Up); },
      "only an upright or a flat quad goes by an axis" },
    { "stretch", [](const EmitterChoices& c) { return ReadIf(StretchesAlongVelocity(c), kRefused); },
      [](const InertReader& r) { return r.Number("stretch", ParticleEmitterDefinition{}.Stretch); }, kStretches },
    { "max_stretch", [](const EmitterChoices& c) { return ReadIf(StretchesAlongVelocity(c), kRefused); },
      [](const InertReader& r) { return r.Number("max_stretch", ParticleEmitterDefinition{}.MaxStretch); },
      kStretches },
};

const EmitterFieldRule* EmitterFieldRuleOf(std::string_view member)
{
    const auto rule = std::ranges::find(kEmitterFieldRules, member, &EmitterFieldRule::Member);
    return rule == std::end(kEmitterFieldRules) ? nullptr : &*rule;
}

ParticleFieldUse EmitterFieldUseOf(const EmitterChoices& choices, std::string_view member)
{
    const EmitterFieldRule* rule = EmitterFieldRuleOf(member);
    return rule == nullptr ? ParticleFieldUse::Read : rule->Use(choices);
}

bool RefusesValue(const EmitterFieldRule& rule, const JsonValue& emitter, const EmitterChoices& choices)
{
    return rule.Use(choices) == ParticleFieldUse::Refused && !rule.Inert(InertReader(emitter));
}

// Read after every member is, so each refusal names a value that reads.
bool Refusals(const FieldReader& reader, const JsonValue& emitter, const EmitterChoices& choices)
{
    for (const EmitterFieldRule& rule : kEmitterFieldRules)
        if (RefusesValue(rule, emitter, choices))
            return reader.Fail(rule.Member, rule.Refusal);
    return true;
}

ParticleFieldUse FarRateUse(float farDistance)
{
    return ReadIf(farDistance > 0.0f, kRefused);
}

bool RefusesFarRate(const JsonValue& effect, float farDistance)
{
    return FarRateUse(farDistance) == ParticleFieldUse::Refused
        && !InertReader(effect).Number("far_rate", ParticleDetail{}.FarRate);
}

// A far distance that cannot be read is left at none; the effect's own read refuses it.
float FarDistanceOf(const JsonValue& effect)
{
    std::string unread;
    float farDistance = 0.0f;
    (void)FieldReader(effect, {}, unread).Number("far_distance", farDistance, 0.0f, kMaxFarDistance);
    return farDistance;
}

bool Bursts(const FieldReader& emitter, const JsonValue& object, ParticleEmitterDefinition& out, std::string& error)
{
    const JsonValue* bursts = object.Find("bursts");
    if (bursts == nullptr)
        return true;
    if (!bursts->IsArray() || bursts->AsArray().size() > kMaxParticleBursts)
        return emitter.Fail("bursts", std::format("at most {} bursts", kMaxParticleBursts));
    for (std::size_t index = 0; index < bursts->AsArray().size(); ++index)
    {
        const JsonValue& entry = bursts->AsArray()[index];
        const FieldReader reader(entry, std::format("{}[{}]", emitter.PathOf("bursts"), index), error);
        if (!entry.IsObject() || entry.Find("count") == nullptr)
            return reader.Fail("count", "how many it spawns");
        ParticleBurst burst;
        if (!reader.Number("time", burst.Time, 0.0f, kMaxSeconds)
            || !reader.Count("count", burst.Count, 1, kMaxParticlesPerEmitter))
            return false;
        out.Bursts.push_back(burst);
    }
    std::stable_sort(out.Bursts.begin(), out.Bursts.end(),
                     [](const ParticleBurst& a, const ParticleBurst& b) { return a.Time < b.Time; });
    return true;
}

bool Flipbook(const FieldReader& emitter, const JsonValue& object, ParticleEmitterDefinition& out, std::string& error)
{
    const JsonValue* flipbook = object.Find("flipbook");
    if (flipbook == nullptr)
        return true;
    if (!flipbook->IsObject())
        return emitter.Fail("flipbook", "an object");
    const FieldReader reader(*flipbook, emitter.PathOf("flipbook"), error);
    if (!reader.Count("columns", out.FlipbookColumns, 1, kMaxParticleFlipbookCells)
        || !reader.Count("rows", out.FlipbookRows, 1, kMaxParticleFlipbookCells))
        return false;
    const std::uint32_t lastFrame = out.FlipbookColumns * out.FlipbookRows - 1;
    ParticleRange frames;
    if (!reader.Range("start_frame", frames, 0.0f, static_cast<float>(lastFrame)))
        return false;
    if (frames.Min != std::floor(frames.Min) || frames.Max != std::floor(frames.Max))
        return reader.Fail("start_frame", "whole frame numbers");
    out.StartFrameMin = static_cast<std::uint32_t>(frames.Min);
    out.StartFrameMax = static_cast<std::uint32_t>(frames.Max);
    return true;
}

bool Emission(const FieldReader& reader, ParticleEmitterDefinition& out)
{
    if (!reader.Count("max_particles", out.MaxParticles, 1, kMaxParticlesPerEmitter)
        || !reader.Number("rate", out.Rate, 0.0f, kMaxRate) || !reader.Number("per_metre", out.PerMetre, 0.0f, kMaxPerMetre)
        || !reader.Number("delay", out.Delay, 0.0f, kMaxSeconds)
        || !reader.Number("duration", out.Duration, 0.0f, kMaxSeconds) || !reader.Flag("loop", out.Loop)
        || !reader.Number("inherit_velocity", out.InheritVelocity, 0.0f, 1.0f))
        return false;
    const bool continuous = out.Rate > 0.0f || out.PerMetre > 0.0f;
    if (!continuous && out.Bursts.empty())
        return reader.Fail("rate", "a rate, a per_metre or at least one burst; this emitter would spawn nothing");
    if (out.Loop && out.Duration < kMinParticleLoopSeconds)
        return reader.Fail("duration", std::format("a loop repeats every duration, at least {} s", kMinParticleLoopSeconds));
    if (out.Loop && !out.Bursts.empty() && out.Bursts.back().Time >= out.Duration)
        return reader.Fail("bursts", "a looping emitter's bursts fall before its duration ends");
    out.Endless = out.Loop || (continuous && out.Duration <= 0.0f);
    const float lastBurst = out.Bursts.empty() ? 0.0f : out.Bursts.back().Time;
    out.EmissionEnd = out.Endless ? std::numeric_limits<double>::infinity()
                                  : static_cast<double>(out.Delay) + std::max(lastBurst, continuous ? out.Duration : 0.0f);
    return true;
}

bool Spawn(const FieldReader& reader, ParticleEmitterDefinition& out)
{
    float angle = 180.0f;
    if (!reader.Shape(out.Shape) || !reader.Number("radius", out.Radius, 0.0f, 1000.0f)
        || !reader.Number("angle", angle, 0.0f, 180.0f))
        return false;
    out.ConeCosine = out.Shape == ParticleSpawnShape::Cone ? std::cos(ToRadians(angle)) : -1.0f;
    return true;
}

bool Motion(const FieldReader& reader, ParticleEmitterDefinition& out)
{
    ParticleRange rotation;
    ParticleRange spin;
    if (!reader.Range("lifetime", out.Lifetime, 0.001f, kMaxSeconds) || !reader.Range("speed", out.Speed, 0.0f, 10000.0f)
        || !reader.Range("size", out.Size, 0.0f, 1000.0f) || !reader.Range("rotation", rotation, -3600.0f, 3600.0f)
        || !reader.Range("spin", spin, -36000.0f, 36000.0f) || !reader.Number("gravity", out.GravityScale, -100.0f, 100.0f)
        || !reader.Vector("acceleration", out.Acceleration) || !reader.Number("drag", out.Drag, 0.0f, kMaxDrag)
        || !reader.Number("wind", out.WindResponse, 0.0f, kMaxWindResponse)
        || !reader.Number("turbulence", out.Turbulence, 0.0f, kMaxTurbulence)
        || !reader.Number("turbulence_frequency", out.TurbulenceFrequency, 0.01f, kMaxTurbulenceFrequency))
        return false;
    if (out.WindResponse > 0.0f && out.Drag <= 0.0f)
        return reader.Fail("wind", "the wind carries a particle through its drag; give it a drag above zero");
    if (out.Size.Max <= 0.0f)
        return reader.Fail("size", "a largest size above zero; this emitter would draw nothing");
    out.Rotation = { ToRadians(rotation.Min), ToRadians(rotation.Max) };
    out.Spin = { ToRadians(spin.Min), ToRadians(spin.Max) };
    return true;
}

// Metres from a particle's middle to the furthest it is ever drawn, whichever way it faces.
float ReachOf(const ParticleEmitterDefinition& emitter)
{
    const float largestScale = *std::ranges::max_element(emitter.SizeOverLife.Samples);
    const float halfWidth = emitter.Size.Max * largestScale * 0.5f;
    if (emitter.Render != ParticleRenderMode::Billboard)
        return halfWidth;
    const float halfStretch = emitter.Facing == ParticleFacing::Velocity ? emitter.MaxStretch * 0.5f : 0.0f;
    return std::hypot(halfWidth, halfWidth + halfStretch);
}

bool Appearance(const FieldReader& reader, ParticleEmitterDefinition& out)
{
    Fill(out.SizeOverLife, 1.0f);
    Fill(out.OpacityOverLife, 1.0f);
    Fill(out.ColorOverLife, Vec3d(1.0f, 1.0f, 1.0f));
    const auto color = [](const FieldReader& key, const JsonValue& entry, Vec3d& value) {
        if (entry.Find("color") == nullptr || !key.Vector("color", value))
            return key.Fail("color", "three numbers, linear red, green and blue");
        if (value.X < 0.0f || value.Y < 0.0f || value.Z < 0.0f || value.X > 1.0f || value.Y > 1.0f || value.Z > 1.0f)
            return key.Fail("color", "each channel from 0 to 1; emissive brightens it");
        return true;
    };
    if (!reader.Curve("size_over_life", out.SizeOverLife, ScalarKey(0.0f, 100.0f))
        || !reader.Curve("opacity_over_life", out.OpacityOverLife, ScalarKey(0.0f, 1.0f))
        || !reader.Curve("color_over_life", out.ColorOverLife, color) || !reader.Text("texture", out.Texture)
        || !reader.Number("additive", out.Additive, 0.0f, 1.0f)
        || !reader.Number("emissive", out.Emissive, 0.0f, kMaxEmissive) || !reader.Flag("lit", out.Lit)
        || !reader.Number("soft", out.Soft, 0.0f, kMaxParticleSoftMetres) || !reader.Flag("sort", out.SortParticles))
        return false;
    out.MaxReach = ReachOf(out);
    return true;
}

// Read after Emission, whose bursts and rates a ribbon cannot show: it joins its
// particles in the order they spawn (docs/particles/runtime.md, "Ribbons").
bool Rendering(const FieldReader& reader, ParticleEmitterDefinition& out)
{
    if (!reader.Choice("render", out.Render, kRenderModes, "billboard, ribbon or mesh") || !reader.Text("mesh", out.Mesh)
        || !reader.Choice("orient", out.Orient, kMeshOrients, "tumble or velocity"))
        return false;
    if (out.Render == ParticleRenderMode::Mesh && out.Mesh.empty())
        return reader.Fail("mesh", "the mesh asset each particle draws");
    if (out.Render != ParticleRenderMode::Ribbon)
        return true;
    if (out.Rate > 0.0f && out.PerMetre > 0.0f)
        return reader.Fail("per_metre", "a ribbon joins its particles in the order they spawn: a rate or a per_metre, not both");
    return true;
}

bool Facing(const FieldReader& reader, ParticleEmitterDefinition& out)
{
    return reader.Choice("facing", out.Facing, kFacings, "camera, velocity, upright or flat")
        && reader.Choice("facing_axis", out.FacingAxis, kFacingAxes, "up or normal")
        && reader.Number("stretch", out.Stretch, 0.0f, kMaxStretchSeconds)
        && reader.Number("max_stretch", out.MaxStretch, 0.0f, kMaxStretchMetres);
}

bool Detail(const FieldReader& reader, const JsonValue& effect, ParticleDetail& out)
{
    if (!reader.Choice("when_unseen", out.WhenUnseen, kUnseenPolicies, "simulate or pause")
        || !reader.Number("far_distance", out.FarDistance, 0.0f, kMaxFarDistance)
        || !reader.Number("far_rate", out.FarRate, 0.0f, 1.0f))
        return false;
    if (RefusesFarRate(effect, out.FarDistance))
        return reader.Fail("far_rate", "only an effect with a far distance emits less beyond it");
    return true;
}

bool Collision(const FieldReader& reader, ParticleCollisionDefinition& out)
{
    return reader.Flag("collides", out.Enabled)
        && reader.Choice("on_contact", out.Response, kContactResponses, "bounce, stop or destroy")
        && reader.Number("restitution", out.Restitution, 0.0f, 1.0f)
        && reader.Number("friction", out.Friction, 0.0f, 1.0f)
        && reader.Count("bounces_per_step", out.BouncesPerStep, 1, kMaxParticleBouncesPerStep)
        && reader.Flag("hits_characters", out.HitsCharacters)
        && reader.Count("max_rays", out.MaxRays, 0, kMaxRaysPerEmitter)
        && reader.Choice("out_of_rays", out.OutOfRays, kRayShortfalls, "skip or destroy")
        && reader.Text("contact_effect", out.ContactEffect)
        && reader.Text("contact_mark", out.ContactMark)
        && reader.Number("contact_chance", out.ContactChance, 0.0f, 1.0f);
}

// Checked like any other, then kept in its place so the emitters after it keep
// their index, and so their particles' seeds.
void Disable(ParticleEmitterDefinition& out)
{
    out.Bursts.clear();
    out.Rate = 0.0f;
    out.PerMetre = 0.0f;
    out.Loop = false;
    out.Endless = false;
    out.EmissionEnd = 0.0;
    out.Collision.Enabled = false;
}

bool Emitter(const JsonValue& object, std::size_t index, ParticleEmitterDefinition& out, std::string& error)
{
    const FieldReader reader(object, std::format("$.data.emitters[{}]", index), error);
    if (!object.IsObject())
        return reader.Fail("", "an object");
    const EmitterChoices choices = ReadEmitterChoices(object);
    bool enabled = true;
    if (!Bursts(reader, object, out, error) || !Emission(reader, out) || !Spawn(reader, out) || !Motion(reader, out)
        || !Collision(reader, out.Collision) || !Rendering(reader, out) || !Facing(reader, out)
        || !Appearance(reader, out) || !Flipbook(reader, object, out, error) || !reader.Flag("enabled", enabled)
        || !Refusals(reader, object, choices))
        return false;
    if (!enabled)
        Disable(out);
    return true;
}

DataFieldSchema Optional(DataFieldSchema field)
{
    field.Required = false;
    return field;
}

DataFieldSchema Number(std::string key, std::string display, std::string summary, double fallback, double minimum,
                       double maximum, std::string units = {})
{
    DataFieldSchema field = Optional(Field(std::move(key), DataFieldKind::Float, std::move(display), std::move(summary)));
    field.Default = fallback;
    field.Numeric.Minimum = minimum;
    field.Numeric.Maximum = maximum;
    field.Units = std::move(units);
    return field;
}

DataFieldSchema Range(std::string key, std::string display, std::string summary, std::string units, bool required)
{
    DataFieldSchema field = DataField::Vector(std::move(key), std::move(display), std::move(summary), 2, required);
    field.Units = std::move(units);
    return field;
}

DataFieldSchema CurveField(std::string key, std::string display, std::string summary, DataFieldSchema value)
{
    DataFieldSchema at = Field("at", DataFieldKind::Float, "At", "How far through its life, from 0 to 1.");
    at.Numeric.Minimum = 0.0;
    at.Numeric.Maximum = 1.0;
    DataFieldSchema keyRecord = Field({}, DataFieldKind::Record, "Key", {});
    keyRecord.Children = { std::move(at), std::move(value) };
    DataFieldSchema keys =
        DataField::ArrayOf(std::move(key), std::move(display), std::move(summary), std::move(keyRecord));
    keys.MaxElements = static_cast<std::uint32_t>(kMaxParticleCurveKeys);
    return keys;
}

DataFieldSchema EmitterSchema()
{
    DataFieldSchema key = Optional(Field("key", DataFieldKind::StableKey, "Key",
                                         "Names the emitter for selection and undo, so reordering never repoints it."));
    key.ReadOnly = true;
    key.Advanced = true;
    DataFieldSchema name = Optional(Field("name", DataFieldKind::String, "Name", "What the emitter is called."));
    DataFieldSchema enabled = Optional(Field("enabled", DataFieldKind::Bool, "Enabled",
                                             "Clear it to keep the emitter without it spawning anything."));
    enabled.Default = true;
    DataFieldSchema maxParticles = Optional(Field("max_particles", DataFieldKind::Int, "Most particles",
                                                  "The most this emitter keeps alive at once."));
    maxParticles.Default = std::int64_t{ 256 };
    maxParticles.Numeric.Minimum = 1.0;
    maxParticles.Numeric.Maximum = static_cast<double>(kMaxParticlesPerEmitter);

    DataFieldSchema burstCount = Field("count", DataFieldKind::Int, "Count", "How many it spawns.");
    burstCount.Numeric.Minimum = 1.0;
    burstCount.Numeric.Maximum = static_cast<double>(kMaxParticlesPerEmitter);
    DataFieldSchema burst = Field({}, DataFieldKind::Record, "Burst", {});
    burst.Children = { Number("time", "Time", "Seconds after the effect starts.", 0.0, 0.0, kMaxSeconds, "s"),
                       std::move(burstCount) };

    DataFieldSchema bursts = DataField::ArrayOf("bursts", "Bursts", "Particles spawned all at once.", std::move(burst));
    bursts.MaxElements = static_cast<std::uint32_t>(kMaxParticleBursts);

    DataFieldSchema shape = DataField::Enum("shape", "Shape", "Where particles start and which way they go.",
                                            { { "point", "Point", "From the point, in every direction" },
                                              { "sphere", "Sphere", "From inside a ball, outward" },
                                              { "cone", "Cone", "From the point, within an angle of the normal" } },
                                            false);
    shape.Default = std::string("point");

    DataFieldSchema columns = Optional(Field("columns", DataFieldKind::Int, "Columns", "Frames across the texture."));
    columns.Default = std::int64_t{ 1 };
    columns.Numeric.Minimum = 1.0;
    columns.Numeric.Maximum = kMaxParticleFlipbookCells;
    DataFieldSchema rows = Optional(Field("rows", DataFieldKind::Int, "Rows", "Frames down the texture."));
    rows.Default = std::int64_t{ 1 };
    rows.Numeric.Minimum = 1.0;
    rows.Numeric.Maximum = kMaxParticleFlipbookCells;
    DataFieldSchema flipbook = Optional(Field("flipbook", DataFieldKind::Record, "Flipbook",
                                              "A texture holding a grid of frames, read left to right, top to bottom."));
    flipbook.Children = { std::move(columns), std::move(rows),
                          Range("start_frame", "Start frame", "The first and last frame a particle may show.", {},
                                false) };

    DataFieldSchema texture = Optional(Field("texture", DataFieldKind::AssetRef, "Texture",
                                             "Drawn on each particle; a plain square when none."));
    texture.Reference.AssetTypeFilter = AssetType::Texture;
    DataFieldSchema loop = Optional(Field("loop", DataFieldKind::Bool, "Loop",
                                          "Repeats the bursts and the emission every duration, until stopped."));
    loop.Default = false;
    DataFieldSchema lit = Optional(Field("lit", DataFieldKind::Bool, "Lit",
                                         "Takes the scene's light, so it darkens in a dark room. Off for what glows."));
    lit.Default = false;
    DataFieldSchema sort = Optional(Field("sort", DataFieldKind::Bool, "Sort particles",
                                          "Draws this emitter's particles farthest first. Costs a sort per frame."));
    sort.Default = false;
    DataFieldSchema render = DataField::Enum(
        "render", "Drawn as", "What each particle draws.",
        { { "billboard", "Quads", "A quad each, turned as its facing says" },
          { "ribbon", "Ribbon", "One strip through the particles in the order they spawned, reaching the emitter" },
          { "mesh", "Meshes", "A mesh each, solid, lit by the scene's ambient light" } },
        false);
    render.Default = std::string("billboard");
    DataFieldSchema mesh = Optional(Field("mesh", DataFieldKind::AssetRef, "Mesh",
                                          "Drawn for each particle, scaled so it fits in a ball its size across."));
    mesh.Reference.AssetTypeFilter = AssetType::StaticMesh;
    DataFieldSchema orient = DataField::Enum(
        "orient", "Orient", "Which way each mesh turns.",
        { { "tumble", "Tumble", "About an axis of its own, by its rotation and spin, until it comes to rest" },
          { "velocity", "Velocity", "Its forward along the way it moves, turned about it by its rotation and spin" } },
        false);
    orient.Default = std::string("tumble");
    DataFieldSchema facing = DataField::Enum(
        "facing", "Facing", "Which way each particle's quad turns.",
        { { "camera", "Camera", "Faces the camera, turned by its rotation" },
          { "velocity", "Velocity", "Long along the way it moves, stretched by its speed" },
          { "upright", "Upright", "Stands along its facing axis, turning only to face the camera" },
          { "flat", "Flat",
            "Lies across its facing axis, like a puddle on its floor, turned by its rotation" } },
        false);
    facing.Default = std::string("camera");
    DataFieldSchema facingAxis = DataField::Enum(
        "facing_axis", "Facing axis", "What an upright quad stands along and a flat one lies across.",
        { { "up", "Up", "The up of whatever emits it" },
          { "normal", "Normal", "The way the effect faces: out of the surface it is played on" } },
        false);
    facingAxis.Default = std::string("up");

    DataFieldSchema scalarValue = Field("value", DataFieldKind::Float, "Value", "Multiplies the particle's own.");
    scalarValue.Numeric.Minimum = 0.0;
    DataFieldSchema opacityValue = Field("value", DataFieldKind::Float, "Opacity", "0 is unseen, 1 is solid.");
    opacityValue.Numeric.Minimum = 0.0;
    opacityValue.Numeric.Maximum = 1.0;
    DataFieldSchema colorValue = DataField::Vector("color", "Colour", "Linear red, green and blue, each 0 to 1.");
    colorValue.Editor.Widget = "color";

    DataFieldSchema collides = Optional(Field("collides", DataFieldKind::Bool, "Collides",
                                              "Strikes the level's surfaces: bounces, stops or dies there. Costs a ray "
                                              "for each moving particle each frame, and only changes how it looks."));
    collides.Default = false;
    DataFieldSchema onContact = DataField::Enum(
        "on_contact", "On contact", "What a particle does when it strikes a surface.",
        { { "bounce", "Bounce", "Rebounds, keeping some of its speed, and comes to rest once its bounces die away" },
          { "stop", "Stop", "Stays where it struck until its life ends" },
          { "destroy", "Disappear", "Is gone the moment it strikes" } },
        false);
    onContact.Default = std::string("bounce");
    DataFieldSchema bounces = Optional(Field("bounces_per_step", DataFieldKind::Int, "Bounces per frame",
                                             "The most surfaces a particle bounces off in one frame; past them it "
                                             "waits at its last contact."));
    bounces.Default = std::int64_t{ 2 };
    bounces.Numeric.Minimum = 1.0;
    bounces.Numeric.Maximum = kMaxParticleBouncesPerStep;
    bounces.Advanced = true;
    DataFieldSchema hitsCharacters = Optional(Field("hits_characters", DataFieldKind::Bool, "Hits characters",
                                                    "Strikes characters' bodies as well as the level."));
    hitsCharacters.Default = false;
    DataFieldSchema maxRays = Optional(Field("max_rays", DataFieldKind::Int, "Rays per frame",
                                             "The most collision rays this emitter casts each frame; 0 leaves it to "
                                             "its share of particles.max_collision_rays."));
    maxRays.Default = std::int64_t{ 0 };
    maxRays.Numeric.Minimum = 0.0;
    maxRays.Numeric.Maximum = static_cast<double>(kMaxRaysPerEmitter);
    maxRays.Advanced = true;
    DataFieldSchema outOfRays = DataField::Enum(
        "out_of_rays", "Out of rays", "What a moving particle does in a frame with no collision ray left for it.",
        { { "skip", "Pass through", "Moves without a ray that frame, so it may go through a surface" },
          { "destroy", "Disappear", "Is gone, so it never passes through a surface" } },
        false);
    outOfRays.Default = std::string("skip");
    DataFieldSchema contactEffect =
        DataField::DataRef("contact_effect", "Contact effect",
                           "Played where a particle strikes, facing away from the surface.", kParticleEffectType);
    contactEffect.Reference.AssetTypeFilter = AssetType::Data;
    DataFieldSchema contactMark =
        DataField::DataRef("contact_mark", "Contact mark",
                           "Left on the surface where a particle strikes, such as a scorch or a drop of blood.",
                           kDecalMarkType);
    contactMark.Reference.AssetTypeFilter = AssetType::Data;

    DataFieldSchema emitter = Field({}, DataFieldKind::Record, "Emitter", {});
    emitter.Children = {
        std::move(key),
        std::move(name),
        std::move(enabled),
        std::move(maxParticles),
        Number("rate", "Rate", "Particles a second while it emits.", 0.0, 0.0, kMaxRate, "1/s"),
        Number("per_metre", "Per metre", "Particles for each metre the emitter travels, spread along its path.", 0.0,
               0.0, kMaxPerMetre, "1/m"),
        Number("delay", "Delay", "Seconds before anything spawns; burst times count from its end.", 0.0, 0.0,
               kMaxSeconds, "s"),
        Number("duration", "Duration", "Seconds the rate and distance emission last; 0 until stopped.", 0.0, 0.0,
               kMaxSeconds, "s"),
        std::move(loop),
        Number("inherit_velocity", "Inherit velocity", "The fraction of the emitter's velocity a particle starts with.",
               0.0, 0.0, 1.0),
        std::move(bursts),
        std::move(shape),
        Number("radius", "Radius", "A sphere's size.", 0.0, 0.0, 1000.0, "m"),
        Number("angle", "Angle", "A cone's half angle around the normal.", 180.0, 0.0, 180.0, "deg"),
        Range("lifetime", "Lifetime", "How long a particle lives, least and most.", "s", true),
        Range("speed", "Speed", "How fast it starts, least and most.", "m/s", false),
        Range("size", "Size", "How wide it is drawn, least and most.", "m", false),
        Range("rotation", "Rotation", "Its starting turn, least and most.", "deg", false),
        Range("spin", "Spin", "How fast it turns, least and most.", "deg/s", false),
        Number("gravity", "Gravity",
               "How much of the world's gravity pulls it, against the up of whatever emits it. Negative rises.", 0.0,
               -100.0, 100.0),
        DataField::Vector("acceleration", "Acceleration", "Added to gravity, in world space.", 3, false),
        Number("drag", "Drag", "How quickly it slows, per second.", 0.0, 0.0, kMaxDrag, "1/s"),
        Number("wind", "Wind", "How strongly the wind carries it, through its drag: 1 drifts with the wind.", 0.0, 0.0,
               kMaxWindResponse),
        Number("turbulence", "Turbulence", "How far it wanders from its path.", 0.0, 0.0, kMaxTurbulence, "m"),
        Number("turbulence_frequency", "Turbulence frequency", "How many times a second its wandering turns.", 1.0,
               0.01, kMaxTurbulenceFrequency, "1/s"),
        std::move(collides),
        std::move(onContact),
        Number("restitution", "Bounciness", "Of its speed into a surface, what a bounce keeps: 0 none, 1 all.", 0.5, 0.0,
               1.0),
        Number("friction", "Friction", "Of its speed along a surface, what a bounce takes away.", 0.2, 0.0, 1.0),
        std::move(bounces),
        std::move(hitsCharacters),
        std::move(maxRays),
        std::move(outOfRays),
        std::move(contactEffect),
        std::move(contactMark),
        Number("contact_chance", "Contact chance",
               "The share of particles whose contacts play the contact effect and leave the contact mark.",
               1.0, 0.0, 1.0),
        CurveField("size_over_life", "Size over life", "Multiplies its size through its life.", std::move(scalarValue)),
        CurveField("color_over_life", "Colour over life", "Its colour through its life.", std::move(colorValue)),
        CurveField("opacity_over_life", "Opacity over life", "Its opacity through its life.", std::move(opacityValue)),
        std::move(texture),
        std::move(flipbook),
        Number("additive", "Additive", "0 covers what is behind it, 1 only adds light to it.", 0.0, 0.0, 1.0),
        Number("emissive", "Emissive", "Multiplies its colour, above 1 for a glow.", 1.0, 0.0, kMaxEmissive),
        std::move(lit),
        Number("soft", "Soft edge", "Fades it where it comes this close to what is behind it.", 0.0, 0.0,
               kMaxParticleSoftMetres, "m"),
        std::move(sort),
        std::move(render),
        std::move(mesh),
        std::move(orient),
        std::move(facing),
        std::move(facingAxis),
        Number("stretch", "Stretch", "Draws it longer by the distance it moves in this many seconds.", 0.05, 0.0,
               kMaxStretchSeconds, "s"),
        Number("max_stretch", "Longest stretch", "The most its stretch adds to its length.", 1.0, 0.0,
               kMaxStretchMetres, "m"),
    };
    return emitter;
}

DataSchema MakeSchema()
{
    DataFieldSchema emitters = DataField::ArrayOf("emitters", "Emitters",
                                                  std::format("At most {}, drawn together.", kMaxParticleEmitters),
                                                  EmitterSchema(), true);
    emitters.Editor.Widget = "cards";
    emitters.Editor.TitleKey = "name";
    emitters.MaxElements = static_cast<std::uint32_t>(kMaxParticleEmitters);

    DataFieldSchema whenUnseen = DataField::Enum(
        "when_unseen", "When unseen",
        "What an effect following an entity does while none of its particles could be on screen. Left out, a "
        "placed emitter pauses and an attached one simulates; one started at a point always simulates.",
        { { "simulate", "Simulate", "Keeps moving and emitting, so it is as it would be when seen again" },
          { "pause", "Pause", "Holds still and costs nothing, carrying on where it stopped when seen again" } },
        false);

    DataSchema schema;
    schema.TypeName = std::string(kParticleEffectType);
    schema.DisplayName = "Particle effect";
    schema.Description = "Particles spawned at a point, moving, fading and gone.";
    schema.Root.Kind = DataFieldKind::Record;
    schema.Root.Children = {
        std::move(emitters),
        std::move(whenUnseen),
        Number("far_distance", "Far distance",
               "Past this distance from the camera an effect following an entity emits only its far rate; 0 never.",
               0.0, 0.0, kMaxFarDistance, "m"),
        Number("far_rate", "Far rate", "The share of its rate and per-metre emission it keeps past its far distance.",
               0.0, 0.0, 1.0),
    };
    return schema;
}

DataAssetCompileResult Compile(const JsonValue& data)
{
    auto effect = std::make_shared<ParticleEffect>();
    DataAssetCompileResult result;
    if (!CompileParticleEffect(data, *effect, result.Dependencies, result.Error))
        return result;
    result.Value = std::move(effect);
    return result;
}

void Depend(std::vector<AssetRef>& dependencies, AssetType type, const std::string& path)
{
    if (path.empty())
        return;
    const auto same = [&](const AssetRef& listed) { return listed.Type == type && listed.Path == path; };
    if (std::ranges::find_if(dependencies, same) == dependencies.end())
        dependencies.push_back(AssetRef{ type, path });
}
} // namespace

bool CompileParticleEffect(const JsonValue& data, ParticleEffect& out, std::vector<AssetRef>& dependencies,
                           std::string& error)
{
    out = {};
    dependencies.clear();
    const JsonValue* emitters = data.IsObject() ? data.Find("emitters") : nullptr;
    if (emitters == nullptr || !emitters->IsArray() || emitters->AsArray().empty()
        || emitters->AsArray().size() > kMaxParticleEmitters)
    {
        error = std::format("$.data.emitters: from 1 to {} emitters", kMaxParticleEmitters);
        return false;
    }
    out.Emitters.resize(emitters->AsArray().size());
    for (std::size_t index = 0; index < out.Emitters.size(); ++index)
    {
        const ParticleEmitterDefinition& emitter = out.Emitters[index];
        if (!Emitter(emitters->AsArray()[index], index, out.Emitters[index], error))
            return false;
        out.Endless = out.Endless || emitter.Endless;
        out.Collides = out.Collides || emitter.Collision.Enabled;
        Depend(dependencies, AssetType::Texture, emitter.Texture);
        Depend(dependencies, AssetType::StaticMesh, emitter.Mesh);
        Depend(dependencies, AssetType::Data, emitter.Collision.ContactEffect);
        Depend(dependencies, AssetType::Data, emitter.Collision.ContactMark);
    }
    return Detail(FieldReader(data, "$.data", error), data, out.Detail);
}

ParticleFieldUse ParticleEmitterFieldUse(const JsonValue& emitter, std::string_view member)
{
    return EmitterFieldUseOf(ReadEmitterChoices(emitter), member);
}

ParticleFieldUse ParticleEffectFieldUse(const JsonValue& effect, std::string_view member)
{
    return member == "far_rate" ? FarRateUse(FarDistanceOf(effect)) : ParticleFieldUse::Read;
}

bool IsParticleEmitterValueRefused(const JsonValue& emitter, std::string_view member)
{
    const EmitterFieldRule* rule = EmitterFieldRuleOf(member);
    return rule != nullptr && RefusesValue(*rule, emitter, ReadEmitterChoices(emitter));
}

bool IsParticleEffectValueRefused(const JsonValue& effect, std::string_view member)
{
    return member == "far_rate" && RefusesFarRate(effect, FarDistanceOf(effect));
}

void RegisterParticleEffectData(DataAssetTypeRegistry& types, DataSchemaRegistry& schemas)
{
    if (!types.Register({ std::string(kParticleEffectType), 1, Compile }))
        return;
    if (!schemas.Register(MakeSchema()))
        (void)types.Unregister(kParticleEffectType);
}
