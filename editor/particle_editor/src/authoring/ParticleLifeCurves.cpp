#include "authoring/ParticleLifeCurves.h"

#include "authoring/ParticleEffectWorkbench.h"
#include "authoring/ParticleEmitterEdits.h"
#include "authoring/ParticleSubtypeAuthoring.h"
#include "data/DataDocument.h"
#include "data/DataDocumentStore.h"
#include "data/JsonObjectEdit.h"

#include <particles/ParticleEffect.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <format>

namespace
{
constexpr float kLaneGap = 6.0f;
constexpr float kLargestSize = 100.0f;

struct CurveField
{
    ParticleLifeCurve Curve;
    std::string_view Member;
    std::string_view Caption;
};

constexpr std::array<CurveField, 3> kCurves{ {
    { ParticleLifeCurve::Size, "size_over_life", "Size over life" },
    { ParticleLifeCurve::Opacity, "opacity_over_life", "Opacity over life" },
    { ParticleLifeCurve::Color, "color_over_life", "Colour over life" },
} };

const CurveField& FieldOf(ParticleLifeCurve curve)
{
    return kCurves[static_cast<std::size_t>(curve)];
}

// Four places, so a drag writes 0.25 rather than its float's long tail; well
// inside the gap kept between keys.
double Written(float value)
{
    return std::round(static_cast<double>(value) * 10000.0) / 10000.0;
}

float Number(const JsonValue* value, float fallback)
{
    return value != nullptr && value->IsNumber() ? static_cast<float>(value->AsNumber()) : fallback;
}

Vec3d ColorOf(const JsonValue* value)
{
    Vec3d color = Vec3d::One();
    if (value == nullptr || !value->IsArray() || value->AsArray().size() != 3)
        return color;
    for (std::size_t channel = 0; channel < 3; ++channel)
        color[channel] = Number(&value->AsArray()[channel], 1.0f);
    return color;
}

JsonValue ColorJson(const Vec3d& color)
{
    return JsonValue(JsonValue::Array{ JsonValue(Written(color.X)), JsonValue(Written(color.Y)), JsonValue(Written(color.Z)) });
}

JsonValue KeyJson(ParticleLifeCurve curve, float at, float value, const Vec3d& color)
{
    JsonValue key(JsonValue::Object{ { "at", JsonValue(Written(at)) } });
    if (curve == ParticleLifeCurve::Color)
        SetMember(key, "color", ColorJson(color));
    else
        SetMember(key, "value", JsonValue(Written(value)));
    return key;
}

JsonValue* CurveOf(JsonValue& data, std::size_t emitter, ParticleLifeCurve curve)
{
    JsonValue* emitters = FindMember(data, "emitters");
    if (emitters == nullptr || !emitters->IsArray() || emitter >= emitters->AsArray().size())
        return nullptr;
    return FindMember(emitters->AsArray()[emitter], FieldOf(curve).Member);
}

ParticleLifeLane Read(const JsonValue& emitter, ParticleLifeCurve curve)
{
    ParticleLifeLane lane;
    lane.Curve = curve;
    const JsonValue* keys = FindMember(emitter, FieldOf(curve).Member);
    if (keys != nullptr && keys->IsArray())
        for (const JsonValue& key : keys->AsArray())
        {
            const float at = Number(FindMember(key, "at"), 0.0f);
            if (curve == ParticleLifeCurve::Color)
                lane.Stops.push_back({ at, ColorOf(FindMember(key, "color")) });
            else
                lane.Keys.push_back({ at, Number(FindMember(key, "value"), 1.0f) });
        }
    if (curve == ParticleLifeCurve::Color)
    {
        std::vector<ParticleCurveKey<Vec3d>> baked;
        for (const ColorStop& stop : lane.Stops)
            baked.push_back({ stop.At, stop.Color });
        lane.Colors = baked.empty() ? ParticleLifetimeTable<Vec3d>{} : BakeParticleLifetimeTable<Vec3d>(baked);
        if (baked.empty())
            lane.Colors.Samples.fill(Vec3d::One());
        return lane;
    }
    std::vector<ParticleCurveKey<float>> baked;
    for (const CurveKey& key : lane.Keys)
        baked.push_back({ key.At, key.Value });
    lane.Values = BakeParticleLifetimeTable<float>(baked);
    if (baked.empty())
        lane.Values.Samples.fill(1.0f);
    return lane;
}

// A size lane spans from nothing to a little past its largest key, so the
// curve has room to be dragged up; opacity spans 0 to 1.
float HighOf(const ParticleLifeLane& lane)
{
    if (lane.Curve == ParticleLifeCurve::Opacity)
        return 1.0f;
    float largest = 1.0f;
    for (const CurveKey& key : lane.Keys)
        largest = std::max(largest, key.Value);
    return std::min(kLargestSize, std::ceil(largest * 1.25f * 4.0f) / 4.0f);
}

float LifeAtColumn(std::size_t column)
{
    return (static_cast<float>(column) + 0.5f) / static_cast<float>(ParticleLifeCurves::kColumns);
}
} // namespace

void ParticleLifeCurves::Refresh()
{
    const DataDocument* effect = Bench.Effect();
    const std::string emitterPath = Bench.SelectedEmitterPath();
    const std::uint64_t revision = effect != nullptr ? effect->Revision() : 0;
    // A drag whose edit something else ended (Escape, a lost focus) holds nothing more.
    if (Dragged.has_value()
        && (effect == nullptr || emitterPath != PickedEmitter || (Dragged->Moved && !effect->IsEditing())))
        Dragged.reset();
    if (effect == LaidFor && revision == LaidRevision && emitterPath == LaidEmitter && Area.Position == LaidArea.Position
        && Area.Width() == LaidArea.Width() && Area.Height() == LaidArea.Height())
        return;
    LaidFor = effect;
    LaidRevision = revision;
    LaidEmitter = emitterPath;
    LaidArea = Area;
    Laid.clear();
    const std::optional<std::size_t> selected = Bench.SelectedEmitter();
    const JsonValue* data = Bench.EffectData();
    const JsonValue* emitter = data != nullptr && selected ? ParticleEmitterAt(*data, *selected) : nullptr;
    if (emitter == nullptr)
        return;
    const DataSchema* schema = Bench.Documents.Store().SchemaOf(*effect);
    const DataFieldSchema* emitterSchema = schema != nullptr ? ParticleEmitterSchema(*schema) : nullptr;
    std::vector<const CurveField*> offered;
    for (const CurveField& field : kCurves)
        if (emitterSchema == nullptr || IsParticleEmitterFieldOffered(*emitter, *emitterSchema, field.Member))
            offered.push_back(&field);
    const std::vector<Rect2d> regions = StackCurveRegions(Area, offered.size(), kLaneGap);
    for (const CurveField* field : offered)
    {
        ParticleLifeLane lane = Read(*emitter, field->Curve);
        lane.Frame = { regions[Laid.size()], 0.0f, HighOf(lane) };
        if (Dragged.has_value() && Dragged->Key.Curve == field->Curve)
            lane.Frame = Dragged->Frame;
        Laid.push_back(std::move(lane));
    }
}

const std::vector<ParticleLifeLane>& ParticleLifeCurves::Lanes()
{
    Refresh();
    return Laid;
}

std::vector<CurveLaneView> ParticleLifeCurves::Views()
{
    const std::optional<ParticleLifeKey> selected = Selected();
    std::vector<CurveLaneView> views;
    for (const ParticleLifeLane& lane : Lanes())
    {
        CurveLaneView view{ .Caption = std::string(FieldOf(lane.Curve).Caption), .Frame = lane.Frame };
        for (std::size_t column = 0; column < kColumns; ++column)
            if (lane.Curve == ParticleLifeCurve::Color)
                view.Colors.push_back(lane.Colors.Evaluate(LifeAtColumn(column)));
            else
                view.Values.push_back(lane.Values.Evaluate(LifeAtColumn(column)));
        for (const CurveKey& key : lane.Keys)
            view.Keys.push_back(CurvePointOf(lane.Frame, key.At, key.Value));
        for (const ColorStop& stop : lane.Stops)
            view.Keys.push_back(Vec2d(lane.Frame.Region.Min().X + stop.At * lane.Frame.Region.Width(),
                                      lane.Frame.Region.Max().Y));
        if (selected && selected->Curve == lane.Curve)
            view.Selected = selected->Index;
        views.push_back(std::move(view));
    }
    return views;
}

const ParticleLifeLane* ParticleLifeCurves::LaneOf(ParticleLifeCurve curve)
{
    for (const ParticleLifeLane& lane : Lanes())
        if (lane.Curve == curve)
            return &lane;
    return nullptr;
}

bool ParticleLifeCurves::Contains(Vec2d point)
{
    return LaneAt(point) != nullptr;
}

const ParticleLifeLane* ParticleLifeCurves::LaneAt(Vec2d point)
{
    // The nearest lane within the pick radius: lanes sit closer than twice it,
    // so a key on one lane's edge is not taken by its neighbour.
    const ParticleLifeLane* nearest = nullptr;
    float best = kPickRadius;
    for (const ParticleLifeLane& lane : Lanes())
    {
        const Vec2d low = lane.Frame.Region.Min();
        const Vec2d high = lane.Frame.Region.Max();
        const Vec2d outside(std::max({ low.X - point.X, 0.0f, point.X - high.X }),
                            std::max({ low.Y - point.Y, 0.0f, point.Y - high.Y }));
        const float distance = outside.Magnitude();
        if (distance <= best)
        {
            best = distance;
            nearest = &lane;
        }
    }
    return nearest;
}

std::optional<std::size_t> ParticleLifeCurves::KeyAt(const ParticleLifeLane& lane, Vec2d point) const
{
    return lane.Curve == ParticleLifeCurve::Color ? ColorStopNear(lane.Stops, lane.Frame, point, kPickRadius)
                                                  : CurveKeyNear(lane.Keys, lane.Frame, point, kPickRadius);
}

std::optional<ParticleLifeKey> ParticleLifeCurves::Selected()
{
    Refresh();
    if (!Picked || PickedEmitter != LaidEmitter)
        return std::nullopt;
    const ParticleLifeLane* found = LaneOf(Picked->Curve);
    if (found == nullptr)
        return std::nullopt;
    const ParticleLifeLane& lane = *found;
    const std::size_t count = lane.Curve == ParticleLifeCurve::Color ? lane.Stops.size() : lane.Keys.size();
    return Picked->Index < count ? Picked : std::nullopt;
}

std::string ParticleLifeCurves::SelectedKeyPath()
{
    const std::optional<ParticleLifeKey> selected = Selected();
    return selected ? std::format("{}.{}[{}]", LaidEmitter, FieldOf(selected->Curve).Member, selected->Index)
                    : std::string{};
}

bool ParticleLifeCurves::Press(Vec2d point)
{
    Cancel();
    const ParticleLifeLane* lane = LaneAt(point);
    if (lane == nullptr)
        return false;
    const std::optional<std::size_t> index = KeyAt(*lane, point);
    if (!index)
    {
        Picked.reset();
        return true;
    }
    Picked = ParticleLifeKey{ lane->Curve, *index };
    PickedEmitter = LaidEmitter;
    Dragged = KeyDrag{ .Key = *Picked, .Frame = lane->Frame, .Keys = lane->Keys, .Stops = lane->Stops };
    return true;
}

void ParticleLifeCurves::Drag(Vec2d point)
{
    Refresh();
    const std::optional<std::size_t> emitter = Bench.SelectedEmitter();
    if (!Dragged || !emitter)
        return;
    KeyDrag& drag = *Dragged;
    const CurveKey target = CurveKeyAt(drag.Frame, point);
    float at = target.At;
    float value = target.Value;
    if (drag.Key.Curve == ParticleLifeCurve::Color)
    {
        MoveKey(drag.Stops, drag.Key.Index, target.At);
        at = drag.Stops[drag.Key.Index].At;
    }
    else
    {
        MoveCurveKey(drag.Keys, drag.Key.Index, target, drag.Frame.Low, drag.Frame.High);
        at = drag.Keys[drag.Key.Index].At;
        value = drag.Keys[drag.Key.Index].Value;
    }
    const ParticleLifeKey key = drag.Key;
    drag.Moved = true;
    (void)Bench.PreviewEdit([&](JsonValue& data) {
        JsonValue* curve = CurveOf(data, *emitter, key.Curve);
        if (curve == nullptr || !curve->IsArray() || key.Index >= curve->AsArray().size())
            return false;
        JsonValue& held = curve->AsArray()[key.Index];
        SetMember(held, "at", JsonValue(Written(at)));
        if (key.Curve != ParticleLifeCurve::Color)
            SetMember(held, "value", JsonValue(Written(value)));
        return true;
    });
}

void ParticleLifeCurves::Release()
{
    if (!Dragged)
        return;
    Dragged.reset();
    Bench.CommitEdit();
}

void ParticleLifeCurves::Cancel()
{
    if (!Dragged)
        return;
    Dragged.reset();
    Bench.CancelEdit();
}

bool ParticleLifeCurves::Insert(Vec2d point)
{
    Cancel();
    const ParticleLifeLane* found = LaneAt(point);
    const std::optional<std::size_t> emitter = Bench.SelectedEmitter();
    if (found == nullptr || !emitter)
        return false;
    const ParticleLifeLane lane = *found;
    const CurveKey place = CurveKeyAt(lane.Frame, point);
    const Vec3d color = lane.Colors.Evaluate(place.At);
    std::optional<std::size_t> inserted;
    const bool applied = Bench.Edit([&](JsonValue& data) {
        JsonValue* emitters = FindMember(data, "emitters");
        if (emitters == nullptr || !emitters->IsArray() || *emitter >= emitters->AsArray().size())
            return false;
        JsonValue& owner = emitters->AsArray()[*emitter];
        const std::string_view member = FieldOf(lane.Curve).Member;
        const bool stated = FindMember(owner, member) != nullptr && FindMember(owner, member)->IsArray();
        std::vector<CurveKey> keys = lane.Keys;
        std::vector<ColorStop> stops = lane.Stops;
        if (!stated)
        {
            SetMember(owner, member,
                      JsonValue(JsonValue::Array{ KeyJson(lane.Curve, 0.0f, 1.0f, Vec3d::One()),
                                                  KeyJson(lane.Curve, 1.0f, 1.0f, Vec3d::One()) }));
            keys = { { 0.0f, 1.0f }, { 1.0f, 1.0f } };
            stops = { { 0.0f, Vec3d::One() }, { 1.0f, Vec3d::One() } };
        }
        inserted = lane.Curve == ParticleLifeCurve::Color ? InsertKey(stops, ColorStop{ place.At, color },
                                                                      kMaxParticleCurveKeys)
                                                          : InsertKey(keys, place, kMaxParticleCurveKeys);
        if (!inserted)
            return !stated;
        JsonValue::Array& held = FindMember(owner, member)->AsArray();
        held.insert(held.begin() + static_cast<std::ptrdiff_t>(*inserted),
                    KeyJson(lane.Curve, place.At, place.Value, color));
        return true;
    });
    if (applied && inserted)
    {
        Picked = ParticleLifeKey{ lane.Curve, *inserted };
        PickedEmitter = Bench.SelectedEmitterPath();
    }
    return applied;
}

bool ParticleLifeCurves::Remove(Vec2d point)
{
    Cancel();
    const ParticleLifeLane* lane = LaneAt(point);
    const std::optional<std::size_t> emitter = Bench.SelectedEmitter();
    const std::optional<std::size_t> index = lane != nullptr ? KeyAt(*lane, point) : std::nullopt;
    if (!index || !emitter)
        return false;
    const ParticleLifeCurve curve = lane->Curve;
    const bool removed = Bench.Edit([&](JsonValue& data) {
        JsonValue* held = CurveOf(data, *emitter, curve);
        if (held == nullptr || !held->IsArray())
            return false;
        return RemoveKey(held->AsArray(), *index);
    });
    if (removed)
        Picked.reset();
    return removed;
}
