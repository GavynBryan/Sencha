#pragma once

#include <ecs/EntityId.h>
#include <graphics/GpuFrameRetirement.h>
#include <math/geometry/3d/Aabb3d.h>
#include <render/DecalClip.h>
#include <render/MaterialCache.h>
#include <render/decal_marks/DecalMarkPriority.h>
#include <render/decal_marks/DecalPieces.h>
#include <render/decal_marks/DecalSlotPool.h>
#include <render/decal_marks/MarkReceivers.h>
#include <render/static_mesh/StaticMeshHandle.h>

#include <cstddef>
#include <cstdint>
#include <deque>
#include <span>
#include <unordered_map>
#include <vector>

// docs/renderer/constraints.md, "Marks", says why each is what it is.
inline constexpr std::uint32_t kDefaultMaxDecalPieces = 768;
inline constexpr std::uint32_t kDefaultMaxDecalOverlap = 4;
inline constexpr std::uint32_t kMostNewDecalPieces = 64; // a frame
inline constexpr std::size_t kMostPiecesInMark = 4;
inline constexpr std::size_t kMostWaitingMarks = 128;

struct DecalMarkRequest
{
    MaterialCacheHandle Material;
    DecalBox Box; // about the point struck
    // What was struck. With none, or one that has no mesh, the mark lands on what stands still at the point.
    EntityId Target;
    // Before it begins to fade. Zero leaves it until it makes room for a newer one.
    float LifetimeSeconds = 0.0f;
    float FadeSeconds = 0.0f;
    float AgeSeconds = 0.0f; // how much of its lifetime and fade is over when it lands
    DecalMarkPriority Priority = DecalMarkPriority::Wanted;
};

// One piece as extraction draws it.
struct DecalMarkDraw
{
    MaterialHandle Material;
    std::uint32_t Section = 0; // of the receiver, which hides the piece when it is hidden
    std::uint32_t Slot = 0;
    std::uint32_t IndexCount = 0;
    std::uint32_t LandingOrder = 0; // a newer mark's is higher
    float Opacity = 1.0f;
    Aabb3d Bounds = Aabb3d::Empty(); // in the receiver's space
};

// A piece to write into its slot before this frame draws.
struct DecalSlotWrite
{
    std::uint32_t Slot = 0;
    DecalPiece Piece;
};

struct DecalMarkStats
{
    std::uint32_t Landed = 0;
    std::uint32_t FoundNothing = 0; // no surface that takes a mark at the point
    std::uint32_t Waiting = 0;      // for a slot or for the next frame's share
    std::uint32_t WentForRoom = 0;     // past MaxPieces, those not left at all among them
    std::uint32_t WentFromPile = 0;    // past MaxOverlap, likewise
    std::uint32_t RefusedWaiting = 0;  // past kMostWaitingMarks
    std::uint32_t RefusedDetailed = 0; // past kMostPiecesInMark
};

// A World resource on a machine that presents, never replicated or saved: the marks play leaves on surfaces.
// docs/renderer/decals.md, "Marks".
class DecalMarks
{
public:
    explicit DecalMarks(std::uint32_t framesInFlight);

    // Both may change at any time. The first Update makes slots for MaxPieces, and it counts no further than that later.
    std::uint32_t MaxPieces = kDefaultMaxDecalPieces;
    std::uint32_t MaxOverlap = kDefaultMaxDecalOverlap;

    // False when kMostWaitingMarks wait already and none of them gives way to it.
    bool Leave(DecalMarkRequest request);

    // Once a frame, before any view extracts. `seconds` is the clock marks age on, `clock` the frame clock as it
    // stands now, and not a frame's copy of it.
    void Update(const MarkSurroundings& around, double seconds, GpuFrameRetirement clock);

    // What Update put into slots.
    [[nodiscard]] std::span<const DecalSlotWrite> NewPieces() const { return Writes; }
    [[nodiscard]] std::span<const DecalMarkDraw> On(EntityId receiver) const;
    [[nodiscard]] const DecalMarkStats& LastUpdate() const { return Stats; }

    [[nodiscard]] std::uint32_t LivingPieces() const { return PieceCount; }
    [[nodiscard]] std::size_t LivingMarks() const { return Marks.size(); }
    // Zero before the first Update.
    [[nodiscard]] std::uint32_t SlotCount() const { return Slots.SlotCount(); }

    // Every mark and every one waiting, with the materials they hold.
    void Clear();

private:
    struct Piece
    {
        MarkReceiver Receiver;
        std::uint32_t ReceiverReloads = 0;
        std::uint32_t Section = 0;
        std::uint32_t Slot = 0;
        std::uint32_t IndexCount = 0;
        Aabb3d Bounds = Aabb3d::Empty();
        // The mark's centre along the receiver's axes, in metres.
        Vec3d Center;
    };
    struct Mark
    {
        std::uint32_t LandingOrder = 0;
        MaterialCacheHandle Material;
        float Width = 0.0f; // metres
        double GoneAt = 0.0;
        float FadeSeconds = 0.0f;
        DecalMarkPriority Priority = DecalMarkPriority::Wanted;
        std::vector<Piece> Pieces;
    };
    // A mark cut out of what it lands on, with no slot yet.
    struct CutMark
    {
        bool TooDetailed = false;
        std::vector<Piece> Pieces;
        std::vector<DecalPiece> Geometry; // of each of Pieces
    };

    [[nodiscard]] static bool LieOverOneAnother(const Mark& one, const Mark& other);
    [[nodiscard]] static bool GivesWayTo(const Mark& mark, DecalMarkPriority landing);
    [[nodiscard]] static bool IsOutOfDate(const Piece& piece, const MarkSurroundings& around);
    [[nodiscard]] float OpacityOf(const Mark& mark) const;
    [[nodiscard]] std::uint32_t MostLivingPieces() const;

    void GiveUpSlotsOf(const Mark& mark, GpuFrameRetirement clock);
    void RemoveMarksPastTheirTime(const MarkSurroundings& around);
    [[nodiscard]] bool CanMakeRoomFor(std::size_t pieces, DecalMarkPriority landing) const;
    [[nodiscard]] std::size_t MostInPile() const; // the landing one included, which no limit keeps out
    [[nodiscard]] bool CanMakeRoomInPile(const Mark& landing) const;
    // Both remove whatever is first in line, so ask CanMakeRoom… whether that may be done for the landing one.
    void MakeRoomFor(std::size_t pieces);
    void MakeRoomInPile(const Mark& landing);
    // The first of those `isAmong` picks to make room: the oldest optional one, or the oldest where none is optional.
    template <typename Predicate>
    [[nodiscard]] std::deque<Mark>::iterator FirstToMakeRoom(Predicate&& isAmong);

    void LandWaiting(const MarkSurroundings& around);
    [[nodiscard]] static CutMark CutOutOf(const MarkSurroundings& around, const DecalBox& box,
                                          std::span<const MarkReceiver> receivers);
    void Land(DecalMarkRequest& request, CutMark cut);
    void ListDraws();

    std::uint32_t FramesInFlight;
    DecalSlotPool Slots;
    std::uint32_t PiecesWithSlots = 0; // MaxPieces when the slots were made
    double Now = 0.0;
    GpuFrameRetirement Clock;
    std::uint32_t LastLandingOrder = 0;
    std::uint32_t PieceCount = 0;
    std::deque<Mark> Marks; // oldest first
    std::vector<DecalMarkRequest> Waiting; // the wanted ones first, each kind in the order it was left
    std::uint32_t RefusedSinceUpdate = 0;
    DecalMarkStats Stats;
    StillMeshSearch StillMeshes;
    std::vector<DecalSlotWrite> Writes;

    struct Stretch
    {
        std::uint32_t First = 0;
        std::uint32_t Count = 0;
    };
    std::vector<DecalMarkDraw> Draws; // by receiver
    std::unordered_map<EntityId, Stretch, EntityIdHash> DrawsOfReceiver;
};
