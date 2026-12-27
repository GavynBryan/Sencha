#include <render/extract/ParticleExtraction.h>

#include <assets/texture/TextureCache.h>
#include <jobs/JobSystem.h>
#include <math/HalfFloat.h>
#include <math/OctahedralVector.h>
#include <math/geometry/3d/ConeScatter.h>
#include <particles/ParticleBounds.h>
#include <particles/ParticleRuntime.h>
#include <particles/ParticleSampling.h>
#include <render/BackToFrontOrder.h>
#include <render/PackedColor.h>
#include <render/extract/Camera.h>
#include <render/static_mesh/GpuStaticMesh.h>
#include <render/static_mesh/StaticMeshCache.h>

#include <algorithm>
#include <cmath>
#include <numbers>

namespace
{
constexpr std::uint32_t kUnresolvedTexture = 0xFFFFFFFFu;

inline std::uint32_t UnitShort(float value)
{
    return static_cast<std::uint32_t>(std::clamp(value, 0.0f, 1.0f) * 65535.0f + 0.5f);
}

inline std::uint32_t SnormShort(float value)
{
    const float scaled = std::clamp(value, -1.0f, 1.0f) * 32767.0f;
    return static_cast<std::uint16_t>(static_cast<std::int16_t>(scaled + std::copysign(0.5f, scaled)));
}

inline std::uint32_t PackTurn(float radians)
{
    constexpr float kTurnsPerRadian = 1.0f / (2.0f * std::numbers::pi_v<float>);
    const float turns = radians * kTurnsPerRadian;
    return static_cast<std::uint32_t>((turns - std::floor(turns)) * 65536.0f) & 0xFFFFu;
}

inline std::uint32_t ShapeBits(ParticleQuadShape shape)
{
    return static_cast<std::uint32_t>(shape) << 28;
}

inline std::uint32_t LitBit(const ParticleEmitterDefinition& emitter)
{
    return emitter.Lit ? kParticleLit : 0u;
}

inline std::uint32_t SoftBits(const ParticleEmitterDefinition& emitter)
{
    return static_cast<std::uint32_t>(emitter.Soft * kParticleSoftSteps + 0.5f) << 24;
}

// Multiplied by its opacity last: one brightened past 1 is held to it first, or a faded particle would add light.
inline std::uint32_t PackedColorOf(const ParticleEmitterDefinition& emitter, float life, const Vec3d& given, float opacity,
                                   float alpha)
{
    const Vec3d color = emitter.ColorOverLife.Evaluate(life).ScaledBy(given);
    return PackColor(Vec3d(std::min(color.X, 1.0f), std::min(color.Y, 1.0f), std::min(color.Z, 1.0f)) * opacity, alpha);
}

// The quad a particle of `facing` draws, as EmissiveShape's high half, its axis and its shape.
struct ParticleQuad
{
    std::uint32_t High = 0;
    std::uint32_t Axis = 0;
    ParticleQuadShape Shape = ParticleQuadShape::Facing;
};

inline ParticleQuad QuadOf(const ParticleEmitterDefinition& emitter, std::uint32_t packedAxis, float turn, const Vec3d& velocity)
{
    switch (emitter.Facing)
    {
    case ParticleFacing::Camera:
        return { .High = PackTurn(turn), .Shape = ParticleQuadShape::Facing };
    case ParticleFacing::Upright:
        return { .Axis = packedAxis, .Shape = ParticleQuadShape::Axial };
    case ParticleFacing::Flat:
        return { .High = PackTurn(turn), .Axis = packedAxis, .Shape = ParticleQuadShape::Across };
    case ParticleFacing::Velocity:
        break;
    }
    const float speed = velocity.Magnitude();
    if (speed <= kParticleStillSpeed)
        return {};
    const float added = 0.5f * std::min(speed * emitter.Stretch, emitter.MaxStretch);
    return { .High = FloatToHalf(added), .Axis = PackOctahedral(velocity), .Shape = ParticleQuadShape::Axial };
}

// A mesh particle's turn: forward (-z) along `velocity` for one oriented by it
// and moving, otherwise about the axis its seed draws; turned by `angle` about
// whichever it has.
Quatf MeshTurn(const ParticleEmitterDefinition& emitter, std::uint32_t seed, float angle, const Vec3d& velocity)
{
    const float speed = velocity.Magnitude();
    if (emitter.Orient == ParticleMeshOrient::Velocity && speed > kParticleStillSpeed)
    {
        const Vec3d along = velocity * (1.0f / speed);
        const Vec3d z = -along;
        const Vec3d reference = std::abs(z.Y) < 0.99f ? Vec3d::Up() : Vec3d::Right();
        const Vec3d x = reference.Cross(z).Normalized();
        return Quatf::FromAxisAngle(along, angle) * Quatf::FromBasis(x, z.Cross(x), z);
    }
    const Vec3d axis = DirectionInCap(Vec3d::Up(), -1.0f, ParticleUnit(seed, ParticleDraw::TumbleAxisU),
                                      ParticleUnit(seed, ParticleDraw::TumbleAxisV));
    return Quatf::FromAxisAngle(axis, angle);
}
// What every quad of one emitter shares, read once per range.
struct QuadLook
{
    const ParticleEmitterDefinition* Emitter = nullptr;
    float Coverage = 1.0f;
    std::uint32_t Emissive = 0;
    // Appearance, but for the frame and the quad shape.
    std::uint32_t Appearance = 0;
    std::uint32_t Soft = 0;
    std::uint32_t PackedAxis = 0;
    bool Velocity = false;
    // Its quads turn: facing the camera or lying flat.
    bool Turns = false;
    // Only a colliding particle comes to rest, so only its rest age is read.
    bool Rests = false;
    float Scale = 1.0f;
    Vec3d Color = Vec3d::One();
    const ParticleEmitterFrame* Local = nullptr;
};

std::uint32_t PackedAxisFor(const ParticleEmitterView& view)
{
    const ParticleEmitterDefinition& emitter = view.Definition;
    if (emitter.Facing != ParticleFacing::Upright && emitter.Facing != ParticleFacing::Flat)
        return 0u;
    return PackOctahedral(emitter.FacingAxis == ParticleFacingAxis::Normal ? view.Axis : UpOf(view.GravityFrame));
}

QuadLook QuadLookOf(const ParticleEmitterDefinition& emitter, std::uint32_t texture, float scale, const Vec3d& color,
                    std::uint32_t packedAxis, const ParticleEmitterFrame* local)
{
    return { .Emitter = &emitter,
             .Coverage = 1.0f - emitter.Additive,
             .Emissive = FloatToHalf(emitter.Emissive),
             .Appearance = texture | (emitter.FlipbookColumns - 1) << 12 | (emitter.FlipbookRows - 1) << 16
                         | LitBit(emitter),
             .Soft = SoftBits(emitter),
             .PackedAxis = packedAxis,
             .Velocity = emitter.Facing == ParticleFacing::Velocity,
             .Turns = emitter.Facing == ParticleFacing::Camera || emitter.Facing == ParticleFacing::Flat,
             .Rests = emitter.Collision.Enabled,
             .Scale = scale,
             .Color = color,
             .Local = local };
}

inline Vec3d PositionOf(const ParticleColumnsView& columns, std::size_t particle, const ParticleEmitterFrame* local)
{
    const Vec3d stored(columns.PositionX[particle], columns.PositionY[particle], columns.PositionZ[particle]);
    return local != nullptr ? local->Origin + local->Rotation.RotateVector(stored) : stored;
}

inline void WriteQuad(const QuadLook& look, const ParticleColumnsView& columns, std::size_t particle,
               ParticleRenderInstance& instance)
{
    const ParticleEmitterDefinition& emitter = *look.Emitter;
    const std::uint32_t seed = columns.Seed[particle];
    const float age = columns.Age[particle];
    const float life = age * columns.InverseLifetime[particle];
    const float opacity = emitter.OpacityOverLife.Evaluate(life);
    const Vec3d position = PositionOf(columns, particle, look.Local);
    instance.Position[0] = position.X;
    instance.Position[1] = position.Y;
    instance.Position[2] = position.Z;
    instance.HalfSize = look.Scale * ParticleHalfSize(emitter, seed, life);
    instance.Color = PackedColorOf(emitter, life, look.Color, opacity, opacity * look.Coverage);
    float turn = 0.0f;
    if (look.Turns)
        turn = ParticleTurnAt(emitter, seed, look.Rests ? std::min(age, columns.RestAge[particle]) : age);
    Vec3d moving = Vec3d::Zero();
    if (look.Velocity)
    {
        moving = Vec3d(columns.VelocityX[particle], columns.VelocityY[particle], columns.VelocityZ[particle]);
        if (look.Local != nullptr)
            moving = look.Local->Rotation.RotateVector(moving);
    }
    const ParticleQuad quad = QuadOf(emitter, look.PackedAxis, turn, moving);
    instance.EmissiveShape = look.Emissive | quad.High << 16;
    instance.AxisSoft = quad.Axis | look.Soft;
    instance.Appearance = look.Appearance | (ParticleFrameOf(emitter, seed) & 0xFFu) << 20 | ShapeBits(quad.Shape);
}

// Calls `visit(particle)` for `count` particles of a block chain, from the
// particle `first` places into `block`.
template <typename Visit>
void ForEachFrom(const ParticleBlockPool& pool, std::uint32_t block, std::uint32_t first, std::uint32_t count,
                 Visit&& visit)
{
    const std::uint32_t size = pool.BlockSize();
    for (std::uint32_t offset = first % size; count > 0; offset = 0, block = pool.NextOf(block))
    {
        const std::size_t start = pool.First(block) + offset;
        const std::uint32_t run = std::min(size - offset, count);
        for (std::size_t particle = start; particle < start + run; ++particle)
            visit(particle);
        count -= run;
    }
}
} // namespace

void ParticleRenderFrame::Clear()
{
    Instances.clear();
    MeshInstances.clear();
    MeshDraws.clear();
    ClearCounts();
}

void ParticleRenderFrame::ClearCounts()
{
    EmittersVisible = 0;
    EmittersCulled = 0;
    ParticlesVisible = 0;
    ParticlesOverBudget = 0;
    SoftParticles = 0;
    MeshParticlesVisible = 0;
    MeshParticlesOverBudget = 0;
    MeshParticlesUnresolved = 0;
}

ParticleExtractor::KeptRecords ParticleExtractor::KeepNearest(const std::vector<Unit>& units,
                                                              const std::vector<std::uint32_t>& order,
                                                              std::uint32_t budget)
{
    KeptRecords kept{ .First = order.size() };
    while (kept.First > 0 && kept.Count < budget)
    {
        const std::uint32_t count = units[order[kept.First - 1]].Count;
        const std::uint32_t taken = std::min(count, budget - kept.Count);
        kept.Skip = count - taken;
        kept.Count += taken;
        --kept.First;
    }
    return kept;
}

void ParticleExtractor::Extract(const ParticleRuntime& runtime, const CameraRenderData& camera,
                                const TextureCache* textures, std::uint32_t budget, ParticleRenderFrame& out,
                                const ParticleMeshSource& meshes, JobSystem* jobs)
{
    // The streams keep last frame's records: each is resized to this frame's
    // count and every record rewritten, so none is cleared first.
    out.ClearCounts();
    out.MeshDraws.clear();
    out.CameraRight = Vec3d(camera.View[0][0], camera.View[0][1], camera.View[0][2]);
    out.CameraUp = Vec3d(camera.View[1][0], camera.View[1][1], camera.View[1][2]);
    ViewPosition = camera.Position;

    Units.clear();
    MeshUnits.clear();
    Ranges.clear();
    runtime.ForEachEmitter([&](const ParticleEmitterView& view) {
        const Aabb3d bounds = ParticleDrawnBounds(view);
        if (!camera.ViewFrustum.IntersectsAabb(bounds))
        {
            ++out.EmittersCulled;
            return;
        }
        const Unit unit{ .Definition = &view.Definition,
                         .State = &view.State,
                         .EffectSlot = view.EffectSlot,
                         .EffectSerial = view.EffectSerial,
                         .Emitter = view.Emitter,
                         .Scale = view.Scale,
                         .Color = view.Color,
                         .Local = view.Local,
                         .Head = view.Head,
                         .PackedAxis = PackedAxisFor(view),
                         .Count = view.State.Count + (view.Head != nullptr ? 1u : 0u),
                         .Centre = bounds.Center() };
        if (view.Definition.Render == ParticleRenderMode::Mesh)
        {
            MeshUnits.push_back(unit);
            out.MeshParticlesVisible += unit.Count;
        }
        else
        {
            Units.push_back(unit);
            out.ParticlesVisible += unit.Count;
        }
    });
    out.EmittersVisible = static_cast<std::uint32_t>(Units.size() + MeshUnits.size());

    PlanQuads(runtime, textures, budget, out);
    PlanMeshes(runtime, textures, meshes, out);
    WriteAll(runtime, out, jobs);
}

ParticleMeshSource ParticleMeshSourceOf(const StaticMeshCache& meshes, std::uint32_t budget)
{
    return { .Find = [&meshes](std::string_view path) { return meshes.Find(path); },
             .Get = [&meshes](StaticMeshHandle mesh) { return meshes.Get(mesh); },
             .Budget = budget };
}

ParticleExtractor::SlotResources& ParticleExtractor::ResourcesOf(const Unit& unit)
{
    if (Resolved.size() <= unit.EffectSlot)
        Resolved.resize(unit.EffectSlot + 1);
    SlotResources& slot = Resolved[unit.EffectSlot];
    if (slot.Serial != unit.EffectSerial)
    {
        slot.Serial = unit.EffectSerial;
        slot.Bindless.fill(kUnresolvedTexture);
        slot.Meshes.fill(StaticMeshHandle{});
    }
    return slot;
}

std::uint32_t ParticleExtractor::TextureOf(const Unit& unit, const TextureCache* textures)
{
    if (unit.Definition->Texture.empty() || textures == nullptr)
        return kParticleNoTexture;
    std::uint32_t& bindless = ResourcesOf(unit).Bindless[unit.Emitter];
    if (bindless == kUnresolvedTexture)
    {
        // Not resident yet is not cached: the next frame asks again.
        const BindlessImageIndex index = textures->GetBindlessIndex(textures->Find(unit.Definition->Texture));
        if (!index.IsValid() || index.Value >= kParticleNoTexture)
            return kParticleNoTexture;
        bindless = index.Value;
    }
    return bindless;
}

// The effect's dependency lease keeps its mesh resident, so its handle holds for the slot's serial.
const GpuStaticMesh* ParticleExtractor::MeshOf(const Unit& unit, const ParticleMeshSource& source)
{
    if (!source.Find || !source.Get)
        return nullptr;
    StaticMeshHandle& mesh = ResourcesOf(unit).Meshes[unit.Emitter];
    if (!mesh.IsValid())
        mesh = source.Find(unit.Definition->Mesh);
    const GpuStaticMesh* resident = mesh.IsValid() ? source.Get(mesh) : nullptr;
    if (resident == nullptr)
        mesh = {};
    return resident;
}

void ParticleExtractor::PlanQuads(const ParticleRuntime& runtime, const TextureCache* textures, std::uint32_t budget,
                                  ParticleRenderFrame& out)
{
    BuildBackToFrontOrder(static_cast<std::uint32_t>(Units.size()), ViewPosition,
                          [this](std::uint32_t index) { return Units[index].Centre; }, Order, OrderKeys);
    // Kept from the nearest outward, so a full budget drops the farthest first.
    const KeptRecords kept = KeepNearest(Units, Order, budget);
    out.ParticlesOverBudget = out.ParticlesVisible - kept.Count;
    std::size_t written = 0;
    for (std::size_t position = kept.First; position < Order.size(); ++position)
    {
        const Unit& unit = Units[Order[position]];
        const std::uint32_t skip = position == kept.First ? kept.Skip : 0;
        const ParticleEmitterDefinition& emitter = *unit.Definition;
        const WriteKind kind = emitter.Render == ParticleRenderMode::Ribbon ? WriteKind::Ribbon
                             : emitter.SortParticles                     ? WriteKind::SortedQuads
                                                                          : WriteKind::Quads;
        AddRanges(runtime, { .Of = &unit, .Kind = kind, .Out = written, .Texture = TextureOf(unit, textures) }, skip);
        written += unit.Count - skip;
        out.SoftParticles += emitter.Soft > 0.0f ? unit.Count - skip : 0;
    }
    out.Instances.resize(written);
}

void ParticleExtractor::PlanMeshes(const ParticleRuntime& runtime, const TextureCache* textures,
                                   const ParticleMeshSource& source, ParticleRenderFrame& out)
{
    BuildBackToFrontOrder(static_cast<std::uint32_t>(MeshUnits.size()), ViewPosition,
                          [this](std::uint32_t index) { return MeshUnits[index].Centre; }, Order, OrderKeys);
    const KeptRecords kept = KeepNearest(MeshUnits, Order, source.Budget);
    out.MeshParticlesOverBudget = out.MeshParticlesVisible - kept.Count;
    std::size_t written = 0;
    for (std::size_t position = kept.First; position < Order.size(); ++position)
    {
        const Unit& unit = MeshUnits[Order[position]];
        const std::uint32_t skip = position == kept.First ? kept.Skip : 0;
        const GpuStaticMesh* mesh = MeshOf(unit, source);
        const float radius = mesh != nullptr ? mesh->LocalBounds.ReachFromOrigin() : 0.0f;
        if (mesh == nullptr || mesh->IndexCount == 0 || !(radius > 0.0f))
        {
            out.MeshParticlesUnresolved += unit.Count - skip;
            continue;
        }
        const auto first = static_cast<std::uint32_t>(written);
        const std::uint32_t added = unit.Count - skip;
        ParticleMeshDraw* last = out.MeshDraws.empty() ? nullptr : &out.MeshDraws.back();
        if (last != nullptr && last->VertexBuffer == mesh->VertexBuffer && last->IndexBuffer == mesh->IndexBuffer)
            last->InstanceCount += added;
        else
            out.MeshDraws.push_back({ .VertexBuffer = mesh->VertexBuffer,
                                      .IndexBuffer = mesh->IndexBuffer,
                                      .IndexCount = mesh->IndexCount,
                                      .FirstInstance = first,
                                      .InstanceCount = added });
        AddRanges(runtime,
                  { .Of = &unit, .Kind = WriteKind::Meshes, .Out = written, .Texture = TextureOf(unit, textures),
                    .MeshRadius = radius },
                  skip);
        written += added;
    }
    out.MeshInstances.resize(written);
}

void ParticleExtractor::AddRanges(const ParticleRuntime& runtime, const WriteRange& whole, std::uint32_t skip)
{
    const std::uint32_t count = whole.Of->Count;
    if (whole.Kind == WriteKind::SortedQuads || whole.Kind == WriteKind::Ribbon)
    {
        WriteRange range = whole;
        range.First = skip;
        range.Count = count - skip;
        Ranges.push_back(range);
        return;
    }
    const ParticleBlockPool& pool = runtime.Blocks();
    std::uint32_t block = whole.Of->State->Head;
    std::uint32_t blockFirst = 0;
    for (std::uint32_t first = skip; first < count;)
    {
        while (first - blockFirst >= pool.BlockSize())
        {
            block = pool.NextOf(block);
            blockFirst += pool.BlockSize();
        }
        WriteRange range = whole;
        range.First = first;
        range.Count = std::min(kRecordsPerJob, count - first);
        range.Block = block;
        range.Out = whole.Out + (first - skip);
        Ranges.push_back(range);
        first += range.Count;
    }
}

void ParticleExtractor::WriteAll(const ParticleRuntime& runtime, ParticleRenderFrame& out, JobSystem* jobs)
{
    const std::size_t records = out.Instances.size() + out.MeshInstances.size();
    const bool across = jobs != nullptr && jobs->WorkerCount() > 0 && records >= kParallelRecords && Ranges.size() > 1;
    const std::size_t threads = across ? jobs->WorkerCount() + 1 : 1;
    if (Scratches.size() < threads)
        Scratches.resize(threads);
    const auto write = [&](std::uint32_t index, Scratch& scratch) {
        const WriteRange& range = Ranges[index];
        switch (range.Kind)
        {
        case WriteKind::Quads:
            Write(runtime, range, scratch, out);
            return;
        case WriteKind::SortedQuads:
            WriteSorted(runtime, range, scratch, out);
            return;
        case WriteKind::Ribbon:
            WriteRibbon(runtime, range, scratch, out);
            return;
        case WriteKind::Meshes:
            WriteMeshes(runtime, range, out);
            return;
        }
    };
    if (!across)
    {
        for (std::uint32_t index = 0; index < Ranges.size(); ++index)
            write(index, Scratches[0]);
        return;
    }
    jobs->ParallelFor(static_cast<std::uint32_t>(Ranges.size()),
                      [&](std::uint32_t index) { write(index, Scratches[jobs->CurrentWorkerIndex()]); });
}

void ParticleExtractor::Write(const ParticleRuntime& runtime, const WriteRange& range, Scratch&,
                              ParticleRenderFrame& out) const
{
    const Unit& unit = *range.Of;
    const QuadLook look = QuadLookOf(*unit.Definition, range.Texture, unit.Scale, unit.Color, unit.PackedAxis, unit.Local);
    const ParticleColumnsView columns = runtime.Blocks().Columns();
    ParticleRenderInstance* record = out.Instances.data() + range.Out;
    ForEachFrom(runtime.Blocks(), range.Block, range.First, range.Count,
                [&](std::size_t particle) { WriteQuad(look, columns, particle, *record++); });
}

void ParticleExtractor::WriteSorted(const ParticleRuntime& runtime, const WriteRange& range, Scratch& scratch,
                                    ParticleRenderFrame& out) const
{
    const Unit& unit = *range.Of;
    const QuadLook look = QuadLookOf(*unit.Definition, range.Texture, unit.Scale, unit.Color, unit.PackedAxis, unit.Local);
    const ParticleColumnsView columns = runtime.Blocks().Columns();
    // Local-space particles are sorted against the camera brought into their space.
    const Vec3d sortFrom = unit.Local != nullptr
                             ? unit.Local->Rotation.Conjugate().RotateVector(ViewPosition - unit.Local->Origin)
                             : ViewPosition;
    scratch.Particles.clear();
    runtime.ForEachRun(*unit.State, [&](std::size_t first, std::uint32_t count) {
        for (std::uint32_t i = 0; i < count; ++i)
            scratch.Particles.push_back(first + i);
    });
    BuildBackToFrontOrder(static_cast<std::uint32_t>(scratch.Particles.size()), sortFrom,
                          [&](std::uint32_t index) {
                              const std::size_t particle = scratch.Particles[index];
                              return Vec3d(columns.PositionX[particle], columns.PositionY[particle],
                                           columns.PositionZ[particle]);
                          },
                          scratch.Order, scratch.Keys);
    ParticleRenderInstance* record = out.Instances.data() + range.Out;
    for (std::uint32_t n = range.First; n < range.First + range.Count; ++n)
        WriteQuad(look, columns, scratch.Particles[scratch.Order[n]], *record++);
}

void ParticleExtractor::WriteRibbon(const ParticleRuntime& runtime, const WriteRange& range, Scratch& scratch,
                                    ParticleRenderFrame& out) const
{
    const Unit& unit = *range.Of;
    const ParticleEmitterDefinition& emitter = *unit.Definition;
    const ParticleColumnsView columns = runtime.Blocks().Columns();
    const float coverage = 1.0f - emitter.Additive;
    const std::uint32_t emissive = FloatToHalf(emitter.Emissive);
    const std::uint32_t soft = SoftBits(emitter);
    const std::uint32_t strip = range.Texture | ShapeBits(ParticleQuadShape::Ribbon) | LitBit(emitter);

    // In storage order, which is the order they spawned (docs/renderer/particles.md, "Ribbons").
    std::vector<Joint>& joints = scratch.Joints;
    joints.clear();
    runtime.ForEachRun(*unit.State, [&](std::size_t first, std::uint32_t count) {
        for (std::size_t particle = first; particle < first + count; ++particle)
        {
            const float age = columns.Age[particle];
            joints.push_back({ .Position = PositionOf(columns, particle, unit.Local),
                               .Seed = columns.Seed[particle],
                               .Age = age,
                               .Life = age * columns.InverseLifetime[particle],
                               .StartsStrip = columns.StartsStrip[particle] != 0 });
        }
    });
    if (unit.Head != nullptr)
        joints.push_back({ .Position = *unit.Head,
                           .Seed = joints.empty() ? 0u : joints.back().Seed,
                           .StartsStrip = unit.State->StripBroken });

    const std::size_t count = joints.size();
    ParticleRenderInstance* record = out.Instances.data() + range.Out;
    for (std::size_t k = range.First; k < range.First + range.Count; ++k)
    {
        const Joint& joint = joints[k];
        const bool starts = k == 0 || joint.StartsStrip;
        const bool ends = k + 1 == count || joints[k + 1].StartsStrip;
        const Vec3d along = (ends ? joint.Position : joints[k + 1].Position)
                          - (starts ? joint.Position : joints[k - 1].Position);
        const float opacity = emitter.OpacityOverLife.Evaluate(joint.Life);
        ParticleRenderInstance& instance = *record++;
        instance.Position[0] = joint.Position.X;
        instance.Position[1] = joint.Position.Y;
        instance.Position[2] = joint.Position.Z;
        instance.HalfSize = unit.Scale * ParticleHalfSize(emitter, joint.Seed, joint.Life);
        instance.Color = PackedColorOf(emitter, joint.Life, unit.Color, opacity, opacity * coverage);
        instance.EmissiveShape = emissive | UnitShort(joint.Life) << 16;
        instance.AxisSoft = PackOctahedral(along) | soft;
        instance.Appearance = strip | (ends ? kParticleRibbonEnds : 0u);
    }
}

void ParticleExtractor::WriteMeshes(const ParticleRuntime& runtime, const WriteRange& range,
                                    ParticleRenderFrame& out) const
{
    const Unit& unit = *range.Of;
    const ParticleEmitterDefinition& emitter = *unit.Definition;
    const ParticleColumnsView columns = runtime.Blocks().Columns();
    const std::uint32_t look = FloatToHalf(emitter.Emissive) | range.Texture << 16;
    const Quatf frame = unit.Local != nullptr ? unit.Local->Rotation : Quatf::Identity();
    ParticleMeshInstance* record = out.MeshInstances.data() + range.Out;
    ForEachFrom(runtime.Blocks(), range.Block, range.First, range.Count, [&](std::size_t particle) {
        const float age = columns.Age[particle];
        const float life = age * columns.InverseLifetime[particle];
        const std::uint32_t seed = columns.Seed[particle];
        const float turning = ParticleTurnAt(emitter, seed, std::min(age, columns.RestAge[particle]));
        const Vec3d velocity(columns.VelocityX[particle], columns.VelocityY[particle], columns.VelocityZ[particle]);
        const Quatf turn = frame * MeshTurn(emitter, seed, turning, velocity);
        const Vec3d at = PositionOf(columns, particle, unit.Local);
        ParticleMeshInstance& instance = *record++;
        instance.Position[0] = at.X;
        instance.Position[1] = at.Y;
        instance.Position[2] = at.Z;
        instance.Scale = unit.Scale * ParticleHalfSize(emitter, seed, life) / range.MeshRadius;
        instance.Rotation[0] = SnormShort(turn.X) | SnormShort(turn.Y) << 16;
        instance.Rotation[1] = SnormShort(turn.Z) | SnormShort(turn.W) << 16;
        instance.Color = PackedColorOf(emitter, life, unit.Color, 1.0f, 0.0f);
        instance.EmissiveTexture = look;
    });
}
