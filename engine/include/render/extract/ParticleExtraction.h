#pragma once

#include <graphics/BufferHandle.h>
#include <math/Vec.h>
#include <particles/ParticleEffect.h>
#include <render/static_mesh/StaticMeshHandle.h>

#include <array>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <string_view>
#include <vector>

class JobSystem;
class ParticleRuntime;
struct ParticleEmitterFrame;
struct ParticleEmitterState;
struct GpuStaticMesh;
class StaticMeshCache;
class TextureCache;
struct CameraRenderData;

inline constexpr std::uint32_t kParticleNoTexture = 0xFFFu;
// Below this speed, in m/s, a velocity-facing particle has no direction and
// draws as an unturned camera-facing square of its size.
inline constexpr float kParticleStillSpeed = 1.0e-3f;

// How the vertex shader builds a quad, in ParticleRenderInstance::Appearance.
enum class ParticleQuadShape : std::uint32_t
{
    // Along the camera's right and up, turned.
    Facing = 0,
    // Long along Axis, turning about it to face the camera.
    Axial = 1,
    // Across Axis, turned about it.
    Across = 2,
    // A ribbon's joint: the segment from it to the next record, each end as wide
    // as its record, across the camera's view of Axis, the strip's direction there.
    Ribbon = 3,
};

// In Appearance: a ribbon joint that ends its strip, so no segment leaves it.
inline constexpr std::uint32_t kParticleRibbonEnds = 1u << 30;
// In Appearance: takes the view's light.
inline constexpr std::uint32_t kParticleLit = 1u << 31;
// How finely ParticleRenderInstance::AxisSoft holds a soft edge's depth.
inline constexpr float kParticleSoftSteps = 100.0f;
static_assert(kMaxParticleSoftMetres * kParticleSoftSteps <= 255.0f);

// One particle as the billboard pass reads it, mirrored by the vertex inputs of
// particle_billboard.vert.glsl (docs/renderer/particles.md, "The instance record").
struct ParticleRenderInstance
{
    float Position[3]{};
    float HalfSize = 0.0f;
    // Square roots of premultiplied linear RGB, then coverage alpha, a byte each.
    std::uint32_t Color = 0;
    // Low 16 bits the emissive half float; the high 16 by quad shape
    // (docs/renderer/particles.md, "The instance record").
    std::uint32_t EmissiveShape = 0;
    // Low 24 bits axial and across quads' axis, or a ribbon's direction at its
    // joint, octahedral (math/OctahedralVector.h); the high 8 its soft edge in
    // centimetres.
    std::uint32_t AxisSoft = 0;
    // Low 12 bits the bindless texture or kParticleNoTexture, then flipbook
    // columns less one (4), rows less one (4), the frame (8), the quad shape
    // (2), kParticleRibbonEnds and kParticleLit.
    std::uint32_t Appearance = 0;
};
static_assert(sizeof(ParticleRenderInstance) == 32);

// One mesh particle as the mesh particle pass reads it, mirrored by the
// instance inputs of particle_mesh.vert.glsl.
struct ParticleMeshInstance
{
    float Position[3]{};
    // Multiplies the mesh's model space.
    float Scale = 0.0f;
    // The quaternion's x, y, z and w as 16-bit signed normalized values, two a word.
    std::uint32_t Rotation[2]{};
    // Square roots of linear RGB, a byte each; the top byte unused.
    std::uint32_t Color = 0;
    // Low 16 bits the emissive scale as a half float, then the bindless texture
    // (12 bits, kParticleNoTexture for none).
    std::uint32_t EmissiveTexture = 0;
};
static_assert(sizeof(ParticleMeshInstance) == 32);

// One instanced draw of a mesh: a run of the frame's mesh instances.
struct ParticleMeshDraw
{
    BufferHandle VertexBuffer;
    BufferHandle IndexBuffer;
    std::uint32_t IndexCount = 0;
    std::uint32_t FirstInstance = 0;
    std::uint32_t InstanceCount = 0;
};

// The frame's particles in render form, farthest emitter first: quads and
// ribbon joints as one instanced stream, mesh particles as runs of instances
// sharing a mesh.
struct ParticleRenderFrame
{
    std::vector<ParticleRenderInstance> Instances;
    std::vector<ParticleMeshInstance> MeshInstances;
    std::vector<ParticleMeshDraw> MeshDraws;
    Vec3d CameraRight = Vec3d::Right();
    Vec3d CameraUp = Vec3d::Up();
    std::uint32_t EmittersVisible = 0;
    std::uint32_t EmittersCulled = 0;
    // Records in view: a particle each, and a ribbon's head.
    std::uint32_t ParticlesVisible = 0;
    // Visible records left out because the frame's instance budget was full,
    // the farthest first.
    std::uint32_t ParticlesOverBudget = 0;
    // Records kept that fade at the opaque scene, which the pass then samples the depth of.
    std::uint32_t SoftParticles = 0;
    std::uint32_t MeshParticlesVisible = 0;
    std::uint32_t MeshParticlesOverBudget = 0;
    // Mesh particles in view whose mesh is not resident, so not drawn.
    std::uint32_t MeshParticlesUnresolved = 0;

    void Clear();
    // The counters alone: extraction resizes the streams to its own counts.
    void ClearCounts();
};

// Where mesh particles' meshes come from, and how many a frame draws; the
// engine's look in its StaticMeshCache. With none, mesh particles count unresolved.
struct ParticleMeshSource
{
    // A null handle while the mesh is not resident. Asked once per effect slot and emitter.
    std::function<StaticMeshHandle(std::string_view path)> Find;
    std::function<const GpuStaticMesh*(StaticMeshHandle mesh)> Get;
    std::uint32_t Budget = 0;
};

[[nodiscard]] ParticleMeshSource ParticleMeshSourceOf(const StaticMeshCache& meshes, std::uint32_t budget);

// Copies the visible particles of a ParticleRuntime into a ParticleRenderFrame,
// planned on the calling thread and written in fixed ranges, across `jobs` when
// there are enough (docs/renderer/particles.md, "Extraction", "Extraction across workers").
class ParticleExtractor
{
public:
    // Fewest records written across workers; below it a dispatch costs more
    // than it saves.
    static constexpr std::uint32_t kParallelRecords = 32768;
    // Records one job writes at most: enough to amortise taking it, small
    // enough to balance an uneven population over the workers.
    static constexpr std::uint32_t kRecordsPerJob = 4096;

    void Extract(const ParticleRuntime& runtime, const CameraRenderData& camera, const TextureCache* textures,
                 std::uint32_t budget, ParticleRenderFrame& out, const ParticleMeshSource& meshes = {},
                 JobSystem* jobs = nullptr);

private:
    struct Unit
    {
        const ParticleEmitterDefinition* Definition = nullptr;
        const ParticleEmitterState* State = nullptr;
        std::uint32_t EffectSlot = 0;
        std::uint32_t EffectSerial = 0;
        std::uint32_t Emitter = 0;
        float Scale = 1.0f;
        Vec3d Color = Vec3d::One();
        const ParticleEmitterFrame* Local = nullptr;
        const Vec3d* Head = nullptr;
        // The way up, octahedral, that upright quads stand along and flat ones lie across; zero for the rest.
        std::uint32_t PackedAxis = 0;
        // Records it writes: a particle each, and a ribbon's head.
        std::uint32_t Count = 0;
        Vec3d Centre = Vec3d::Zero();
    };

    // What an effect slot's emitters' texture and mesh resolved to, while the slot holds the same effect.
    struct SlotResources
    {
        std::uint32_t Serial = 0;
        std::array<std::uint32_t, kMaxParticleEmitters> Bindless{};
        std::array<StaticMeshHandle, kMaxParticleEmitters> Meshes{};
    };

    // A ribbon's joint before it is packed: a particle, or the head.
    struct Joint
    {
        Vec3d Position = Vec3d::Zero();
        std::uint32_t Seed = 0;
        float Age = 0.0f;
        float Life = 0.0f;
        bool StartsStrip = false;
    };

    // Of `order` (farthest first), the units kept from the nearest outward
    // within `budget`: the first kept position, the records kept, and how many
    // of the first kept unit's records are left out.
    struct KeptRecords
    {
        std::size_t First = 0;
        std::uint32_t Count = 0;
        std::uint32_t Skip = 0;
    };

    enum class WriteKind : std::uint8_t
    {
        Quads,
        SortedQuads,
        Ribbon,
        Meshes,
    };

    // Records [First, First + Count) of a unit, in storage order (or a sorted
    // unit's or ribbon's from First on), written from record Out of the stream
    // its kind writes. Block is the storage block holding record First.
    struct WriteRange
    {
        const Unit* Of = nullptr;
        WriteKind Kind = WriteKind::Quads;
        std::uint32_t First = 0;
        std::uint32_t Count = 0;
        std::uint32_t Block = 0;
        std::size_t Out = 0;
        std::uint32_t Texture = 0;
        // A mesh's scale divisor: the farthest the mesh reaches from its origin.
        float MeshRadius = 0.0f;
    };

    // One thread's working lists, so ranges written at once share nothing.
    struct Scratch
    {
        std::vector<std::size_t> Particles;
        std::vector<std::uint32_t> Order;
        std::vector<std::uint64_t> Keys;
        std::vector<Joint> Joints;
    };

    [[nodiscard]] static KeptRecords KeepNearest(const std::vector<Unit>& units, const std::vector<std::uint32_t>& order,
                                                 std::uint32_t budget);
    [[nodiscard]] SlotResources& ResourcesOf(const Unit& unit);
    [[nodiscard]] std::uint32_t TextureOf(const Unit& unit, const TextureCache* textures);
    [[nodiscard]] const GpuStaticMesh* MeshOf(const Unit& unit, const ParticleMeshSource& source);
    void PlanQuads(const ParticleRuntime& runtime, const TextureCache* textures, std::uint32_t budget,
                   ParticleRenderFrame& out);
    void PlanMeshes(const ParticleRuntime& runtime, const TextureCache* textures, const ParticleMeshSource& source,
                    ParticleRenderFrame& out);
    // Splits a unit's records from `skip` into ranges of at most kRecordsPerJob.
    void AddRanges(const ParticleRuntime& runtime, const WriteRange& whole, std::uint32_t skip);
    void WriteAll(const ParticleRuntime& runtime, ParticleRenderFrame& out, JobSystem* jobs);
    void Write(const ParticleRuntime& runtime, const WriteRange& range, Scratch& scratch, ParticleRenderFrame& out) const;
    void WriteSorted(const ParticleRuntime& runtime, const WriteRange& range, Scratch& scratch,
                     ParticleRenderFrame& out) const;
    void WriteRibbon(const ParticleRuntime& runtime, const WriteRange& range, Scratch& scratch,
                     ParticleRenderFrame& out) const;
    void WriteMeshes(const ParticleRuntime& runtime, const WriteRange& range, ParticleRenderFrame& out) const;

    Vec3d ViewPosition = Vec3d::Zero();
    std::vector<Unit> Units;
    std::vector<Unit> MeshUnits;
    std::vector<std::uint32_t> Order;
    std::vector<std::uint64_t> OrderKeys;
    std::vector<WriteRange> Ranges;
    std::vector<Scratch> Scratches;
    std::vector<SlotResources> Resolved;
};
