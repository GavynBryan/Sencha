#pragma once

#include <assets/data/DataAssetTypeRegistry.h>
#include <core/assets/AssetRef.h>
#include <core/json/JsonValue.h>
#include <core/metadata/DataSchema.h>
#include <math/Vec.h>
#include <particles/ParticleLifetimeTable.h>

#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

inline constexpr std::string_view kParticleEffectType = "particle.effect";

inline constexpr std::size_t kMaxParticleEmitters = 8;
inline constexpr std::size_t kMaxParticleBursts = 16;
inline constexpr std::size_t kMaxParticleCurveKeys = 16;
inline constexpr std::uint32_t kMaxParticlesPerEmitter = 16384;
inline constexpr std::uint32_t kMaxParticleFlipbookCells = 16;
// The shortest loop, so one step of at most a second crosses at most twenty cycles.
inline constexpr float kMinParticleLoopSeconds = 0.05f;
inline constexpr std::uint32_t kMaxParticleBouncesPerStep = 4;
// How far a particle is left off a surface it touched, so its next ray starts clear of it.
inline constexpr float kParticleContactSeparation = 0.002f;
// A rebound slower than this along the normal, in m/s, comes to rest.
inline constexpr float kParticleRestSpeed = 0.25f;
inline constexpr float kMaxParticleSoftMetres = 2.5f;

enum class ParticleSpawnShape : std::uint8_t
{
    Point,
    Sphere,
    Cone,
};

struct ParticleRange
{
    float Min = 0.0f;
    float Max = 0.0f;

    [[nodiscard]] float At(float unit) const { return Min + (Max - Min) * unit; }
};

struct ParticleBurst
{
    float Time = 0.0f;
    std::uint32_t Count = 0;
};

enum class ParticleContactResponse : std::uint8_t
{
    Bounce,
    Stop,
    Destroy,
};

// What a colliding particle does in a frame whose collision rays have run out.
enum class ParticleRayShortfall : std::uint8_t
{
    // Moves without a ray, so it may pass through a surface.
    Skip,
    Destroy,
};

// Which way a particle's quad turns to the camera (docs/renderer/particles.md, "Facing").
enum class ParticleFacing : std::uint8_t
{
    Camera,
    // Long along its velocity by the distance it covers in Stretch seconds, at most MaxStretch.
    Velocity,
    // Stands along its ParticleFacingAxis, turning only about that.
    Upright,
    // Lies across its ParticleFacingAxis.
    Flat,
};

enum class ParticleFacingAxis : std::uint8_t
{
    // The up of whatever emitted it.
    Up,
    // The way the effect faces: out of the surface it was played on.
    Normal,
};

// What an emitter's particles are drawn as (docs/renderer/particles.md).
enum class ParticleRenderMode : std::uint8_t
{
    // A quad each, turned as its facing says.
    Billboard,
    // One strip facing the camera through the particles in the order they
    // spawned, ending at the emitter while it emits.
    Ribbon,
    // A mesh asset each, opaque, drawn before the scene's blended surfaces.
    Mesh,
};

// How a mesh particle turns.
enum class ParticleMeshOrient : std::uint8_t
{
    // About an axis drawn from its seed, by its rotation and spin.
    Tumble,
    // Its forward (-z) along its velocity, turned about it by its rotation and spin.
    Velocity,
};

// Cosmetic collision against the physics world: never a body, never read by gameplay.
struct ParticleCollisionDefinition
{
    bool Enabled = false;
    ParticleContactResponse Response = ParticleContactResponse::Bounce;
    // Of the speed along the normal kept by a bounce.
    float Restitution = 0.5f;
    // Of the speed along the surface lost by a bounce.
    float Friction = 0.2f;
    std::uint32_t BouncesPerStep = 2;
    bool HitsCharacters = false;
    // This emitter's own rays per frame; zero leaves it to its share of the frame's.
    std::uint32_t MaxRays = 0;
    ParticleRayShortfall OutOfRays = ParticleRayShortfall::Skip;
    // A particle.effect played where a particle strikes, facing the surface.
    std::string ContactEffect;
    // A decal.mark left on the surface where a particle strikes.
    std::string ContactMark;
    // The share of particles whose contacts play the effect and leave the mark.
    float ContactChance = 1.0f;
};

// One emitter as the runtime reads it: every value checked and every curve
// baked, so nothing is interpreted while particles move or are drawn. Angles
// are radians, times seconds, lengths metres.
struct ParticleEmitterDefinition
{
    std::uint32_t MaxParticles = 256;

    float Rate = 0.0f;
    // Particles per metre the emitter travels.
    float PerMetre = 0.0f;
    // Before anything spawns; burst times and the window are measured from its end.
    float Delay = 0.0f;
    // How long rate and distance emission last; zero lasts until stopped.
    float Duration = 0.0f;
    // Repeats the bursts and the window every Duration seconds.
    bool Loop = false;
    std::vector<ParticleBurst> Bursts;
    // The fraction of the emitter's own velocity a particle starts with.
    float InheritVelocity = 0.0f;
    // Emits until stopped: a loop, or a rate or distance without a duration.
    bool Endless = false;
    // Emitter time after which it spawns nothing more; infinite when Endless.
    double EmissionEnd = 0.0;

    ParticleSpawnShape Shape = ParticleSpawnShape::Point;
    float Radius = 0.0f;
    float ConeCosine = -1.0f;

    ParticleRange Lifetime{ 1.0f, 1.0f };
    ParticleRange Speed;
    ParticleRange Size{ 0.1f, 0.1f };
    ParticleRange Rotation;
    ParticleRange Spin;
    // How much of the world's gravity it falls with, against the up of whatever emitted it.
    float GravityScale = 0.0f;
    // World space, added to gravity.
    Vec3d Acceleration = Vec3d::Zero();
    float Drag = 0.0f;
    // Scales how far drag pulls the particle toward the wind's velocity.
    float WindResponse = 0.0f;
    // Metres a particle wanders from its path, at TurbulenceFrequency wanderings a second.
    float Turbulence = 0.0f;
    float TurbulenceFrequency = 1.0f;
    ParticleCollisionDefinition Collision;

    ParticleLifetimeTable<float> SizeOverLife;
    ParticleLifetimeTable<float> OpacityOverLife;
    ParticleLifetimeTable<Vec3d> ColorOverLife;

    std::string Texture;
    std::uint32_t FlipbookColumns = 1;
    std::uint32_t FlipbookRows = 1;
    std::uint32_t StartFrameMin = 0;
    std::uint32_t StartFrameMax = 0;
    float Additive = 0.0f;
    float Emissive = 1.0f;
    // Takes the view's ambient light and its lights, without their shadows.
    bool Lit = false;
    // Metres in front of the opaque scene within which it fades out; zero for a hard edge.
    float Soft = 0.0f;
    bool SortParticles = false;
    ParticleRenderMode Render = ParticleRenderMode::Billboard;
    // The static mesh a mesh particle draws, scaled so the sphere about its
    // origin holding it is the particle's size across.
    std::string Mesh;
    ParticleMeshOrient Orient = ParticleMeshOrient::Tumble;
    ParticleFacing Facing = ParticleFacing::Camera;
    ParticleFacingAxis FacingAxis = ParticleFacingAxis::Up;
    // Seconds of travel a velocity-facing quad is drawn longer by.
    float Stretch = 0.05f;
    // The most a velocity-facing quad is drawn longer by, in metres.
    float MaxStretch = 1.0f;

    // How far what a particle draws reaches from its position: a quad's corner,
    // rotation and stretch included; half a ribbon's width; a mesh's sphere.
    float MaxReach = 0.0f;
};

// What an anchored instance does while nothing it holds or could spawn is in
// view (docs/particles/runtime.md, "Level of detail").
enum class ParticleUnseenPolicy : std::uint8_t
{
    // The instance kind's own: a held instance simulates, a placed one pauses.
    ByKind,
    Simulate,
    // Neither moves, ages nor emits, and resumes where it stopped.
    Pause,
};

struct ParticleDetail
{
    ParticleUnseenPolicy WhenUnseen = ParticleUnseenPolicy::ByKind;
    // Metres from the camera past which rate and distance emission are scaled
    // by FarRate; zero for none.
    float FarDistance = 0.0f;
    float FarRate = 0.0f;
};

struct ParticleEffect
{
    std::vector<ParticleEmitterDefinition> Emitters;
    // Some emitter never finishes, so something must stop the effect: a lease
    // or a placed emitter, never vfx.emit.
    bool Endless = false;
    // Some emitter collides, so the effect plays only in world space.
    bool Collides = false;
    // Read for held and placed instances; a transient one always simulates.
    ParticleDetail Detail;
};

// Reads an effect without a World or a file; false with `error` naming the field it
// refuses. `dependencies` receives each texture, mesh and contact effect once.
[[nodiscard]] bool CompileParticleEffect(const JsonValue& data, ParticleEffect& out,
                                         std::vector<AssetRef>& dependencies, std::string& error);

// How a member of an emitter, or of the effect, is used given the record's other
// members: the one answer the compiler and the editors share (docs/gameplay/particles.md).
enum class ParticleFieldUse : std::uint8_t
{
    Read,
    // Unread while what it serves is off, and kept for when it is on again.
    Idle,
    // Unread under the record's choices; CompileParticleEffect refuses it unless it is inert.
    Refused,
};

[[nodiscard]] ParticleFieldUse ParticleEmitterFieldUse(const JsonValue& emitter, std::string_view member);
[[nodiscard]] ParticleFieldUse ParticleEffectFieldUse(const JsonValue& effect, std::string_view member);

// Whether CompileParticleEffect refuses what a Refused member holds: anything but an
// inert value, one that reads as the member's absence would.
[[nodiscard]] bool IsParticleEmitterValueRefused(const JsonValue& emitter, std::string_view member);
[[nodiscard]] bool IsParticleEffectValueRefused(const JsonValue& effect, std::string_view member);

void RegisterParticleEffectData(DataAssetTypeRegistry& types, DataSchemaRegistry& schemas);
