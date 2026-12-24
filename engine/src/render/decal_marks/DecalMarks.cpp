#include <render/decal_marks/DecalMarks.h>

#include <assets/static_mesh/MeshTriangles.h>
#include <ecs/World.h>
#include <render/static_mesh/StaticMeshCache.h>

#include <algorithm>
#include <bit>
#include <limits>
#include <optional>
#include <utility>

DecalMarks::DecalMarks(std::uint32_t framesInFlight)
    : FramesInFlight(framesInFlight)
{
}

bool DecalMarks::Leave(DecalMarkRequest request)
{
    const bool isOptional = request.Priority == DecalMarkPriority::Optional;
    if (Waiting.size() >= kMostWaitingMarks)
    {
        ++RefusedSinceUpdate;
        if (isOptional || Waiting.back().Priority == DecalMarkPriority::Wanted)
            return false;
        Waiting.pop_back();
    }
    const auto place = isOptional
        ? Waiting.end()
        : std::ranges::find(Waiting, DecalMarkPriority::Optional, &DecalMarkRequest::Priority);
    Waiting.insert(place, std::move(request));
    return true;
}

void DecalMarks::Update(const MarkSurroundings& around, double seconds, GpuFrameRetirement clock)
{
    Now = seconds;
    Clock = clock;
    Writes.clear();
    Stats = { .RefusedWaiting = std::exchange(RefusedSinceUpdate, 0) };

    if (Slots.SlotCount() == 0)
    {
        PiecesWithSlots = MaxPieces;
        Slots = DecalSlotPool(DecalSlotsFor(PiecesWithSlots, kMostNewDecalPieces, FramesInFlight));
    }
    Slots.Reclaim(clock);
    RemoveMarksPastTheirTime(around);
    MakeRoomFor(0);
    LandWaiting(around);
    Stats.Waiting = static_cast<std::uint32_t>(Waiting.size());
    ListDraws();
}

std::span<const DecalMarkDraw> DecalMarks::On(EntityId receiver) const
{
    if (Draws.empty())
        return {};
    const auto found = DrawsOfReceiver.find(receiver);
    if (found == DrawsOfReceiver.end())
        return {};
    return std::span(Draws).subspan(found->second.First, found->second.Count);
}

void DecalMarks::Clear()
{
    // The frame begun since the last Update draws them still.
    const GpuFrameRetirement begunSince{ .Current = Clock.Current + 1, .RetiredThrough = Clock.RetiredThrough };
    for (const Mark& mark : Marks)
        GiveUpSlotsOf(mark, begunSince);
    Marks.clear();
    Waiting.clear();
    Writes.clear();
    ListDraws();
}

bool DecalMarks::IsOutOfDate(const Piece& piece, const MarkSurroundings& around)
{
    const MarkReceiver& on = piece.Receiver;
    const StaticMeshComponent* drawn = around.Entities.TryGetIfRegistered<StaticMeshComponent>(on.Entity);
    return drawn == nullptr || drawn->Mesh != on.Mesh || around.Meshes.ReloadCount(on.Mesh) != piece.ReceiverReloads;
}

float DecalMarks::OpacityOf(const Mark& mark) const
{
    const double left = mark.GoneAt - Now;
    return left >= mark.FadeSeconds ? 1.0f : static_cast<float>(std::max(left / mark.FadeSeconds, 0.0));
}

std::uint32_t DecalMarks::MostLivingPieces() const
{
    return std::min(MaxPieces, PiecesWithSlots);
}

void DecalMarks::GiveUpSlotsOf(const Mark& mark, GpuFrameRetirement clock)
{
    for (const Piece& piece : mark.Pieces)
        Slots.GiveUp(piece.Slot, clock);
    PieceCount -= static_cast<std::uint32_t>(mark.Pieces.size());
}

void DecalMarks::RemoveMarksPastTheirTime(const MarkSurroundings& around)
{
    std::erase_if(Marks, [&](const Mark& mark) {
        const bool stays = Now < mark.GoneAt
            && std::ranges::none_of(mark.Pieces, [&](const Piece& piece) { return IsOutOfDate(piece, around); });
        if (!stays)
            GiveUpSlotsOf(mark, Clock);
        return !stays;
    });
}

bool DecalMarks::GivesWayTo(const Mark& mark, DecalMarkPriority landing)
{
    return landing == DecalMarkPriority::Wanted || mark.Priority == DecalMarkPriority::Optional;
}

template <typename Predicate>
std::deque<DecalMarks::Mark>::iterator DecalMarks::FirstToMakeRoom(Predicate&& isAmong)
{
    const auto optional = std::ranges::find_if(Marks, [&](const Mark& mark) {
        return mark.Priority == DecalMarkPriority::Optional && isAmong(mark);
    });
    return optional != Marks.end() ? optional : std::ranges::find_if(Marks, isAmong);
}

bool DecalMarks::CanMakeRoomFor(std::size_t pieces, DecalMarkPriority landing) const
{
    std::size_t staying = 0;
    for (const Mark& mark : Marks)
        staying += GivesWayTo(mark, landing) ? 0 : mark.Pieces.size();
    return staying + pieces <= MostLivingPieces();
}

void DecalMarks::MakeRoomFor(std::size_t pieces)
{
    while (!Marks.empty() && PieceCount + pieces > MostLivingPieces())
    {
        const auto mark = FirstToMakeRoom([](const Mark&) { return true; });
        GiveUpSlotsOf(*mark, Clock);
        Marks.erase(mark);
        ++Stats.WentForRoom;
    }
}

bool DecalMarks::LieOverOneAnother(const Mark& one, const Mark& other)
{
    const float near = 0.5f * std::min(one.Width, other.Width);
    return std::ranges::any_of(one.Pieces, [&](const Piece& piece) {
        return std::ranges::any_of(other.Pieces, [&](const Piece& under) {
            return piece.Receiver.Entity == under.Receiver.Entity
                && (piece.Center - under.Center).SqrMagnitude() < near * near;
        });
    });
}

std::size_t DecalMarks::MostInPile() const
{
    return std::max(MaxOverlap, 1u);
}

bool DecalMarks::CanMakeRoomInPile(const Mark& landing) const
{
    const auto staying = std::ranges::count_if(
        Marks, [&](const Mark& mark) { return !GivesWayTo(mark, landing.Priority) && LieOverOneAnother(landing, mark); });
    return static_cast<std::size_t>(staying) < MostInPile();
}

void DecalMarks::MakeRoomInPile(const Mark& landing)
{
    const auto isInPile = [&](const Mark& mark) { return LieOverOneAnother(landing, mark); };
    auto under = static_cast<std::size_t>(std::ranges::count_if(Marks, isInPile));
    for (; under >= MostInPile(); --under)
    {
        const auto mark = FirstToMakeRoom(isInPile);
        GiveUpSlotsOf(*mark, Clock);
        Marks.erase(mark);
        ++Stats.WentFromPile;
    }
}

void DecalMarks::LandWaiting(const MarkSurroundings& around)
{
    // Each mark that lands takes a slot at least, so no more marks than this can land now.
    const std::size_t pieceBudget = std::min<std::size_t>(kMostNewDecalPieces, Slots.FreeCount());
    const std::span<DecalMarkRequest> landing = std::span(Waiting).first(std::min(Waiting.size(), pieceBudget));
    if (landing.empty())
        return;

    std::vector<MeshesOfTarget> targets;
    std::vector<DecalBox> onStillThings;
    for (const DecalMarkRequest& request : landing)
    {
        targets.push_back(FindMeshesOfTarget(around, request.Target, request.Box.Center));
        if (!targets.back().OnlyThese)
            onStillThings.push_back(request.Box);
    }
    std::vector<StillMesh> still;
    StillMeshes.Find(around, onStillThings, still);

    const auto cutOut = [&](const DecalMarkRequest& request, const MeshesOfTarget& target) -> CutMark {
        if (target.OnlyThese)
        {
            const std::optional<BoxOnTarget> moved = MoveBoxOntoTarget(around, request.Box, target.Receivers);
            return moved.has_value() ? CutOutOf(around, moved->Box, moved->Receivers) : CutMark{};
        }
        const Aabb3d bounds = BoundsInSurfaceSpace(request.Box, Transform3f::Identity());
        std::vector<MarkReceiver> near;
        for (const StillMesh& mesh : still)
            if (mesh.WorldBounds.Intersects(bounds))
                near.push_back(mesh.Receiver);
        return CutOutOf(around, request.Box, near);
    };

    std::size_t handled = 0;
    for (; handled < landing.size(); ++handled)
    {
        const bool isWorthCutting = CanMakeRoomFor(1, landing[handled].Priority);
        if (!isWorthCutting)
        {
            ++Stats.WentForRoom;
            continue;
        }
        CutMark cut = cutOut(landing[handled], targets[handled]);
        if (Writes.size() + cut.Pieces.size() > pieceBudget)
            break;
        Land(landing[handled], std::move(cut));
    }
    Waiting.erase(Waiting.begin(), Waiting.begin() + static_cast<std::ptrdiff_t>(handled));
}

DecalMarks::CutMark DecalMarks::CutOutOf(const MarkSurroundings& around, const DecalBox& box,
                                         std::span<const MarkReceiver> receivers)
{
    CutMark cut;
    for (const MarkReceiver& receiver : receivers)
        for (std::uint32_t left = receiver.Sections; left != 0; left &= left - 1)
        {
            const std::uint32_t section = static_cast<std::uint32_t>(std::countr_zero(left));
            const DecalGeometry geometry =
                ClipMeshToDecalBox(*around.Meshes.Triangles(receiver.Mesh), 1u << section, receiver.ToWorld, box);
            std::optional<std::vector<DecalPiece>> pieces =
                CutIntoPieces(geometry, kMostPiecesInMark - cut.Pieces.size());
            if (!pieces.has_value())
                return CutMark{ .TooDetailed = true, .Pieces = {}, .Geometry = {} };
            for (DecalPiece& piece : *pieces)
            {
                cut.Pieces.push_back({ .Receiver = receiver,
                                       .ReceiverReloads = around.Meshes.ReloadCount(receiver.Mesh),
                                       .Section = section,
                                       .Slot = 0,
                                       .IndexCount = static_cast<std::uint32_t>(piece.Indices.size()),
                                       .Bounds = piece.Bounds,
                                       .Center = receiver.ToWorld.Rotation.Conjugate().RotateVector(
                                           box.Center - receiver.ToWorld.Position) });
                cut.Geometry.push_back(std::move(piece));
            }
        }
    return cut;
}

void DecalMarks::Land(DecalMarkRequest& request, CutMark cut)
{
    if (cut.Pieces.empty())
    {
        ++(cut.TooDetailed ? Stats.RefusedDetailed : Stats.FoundNothing);
        return;
    }

    constexpr double never = std::numeric_limits<double>::infinity();
    const double livesFor = static_cast<double>(request.LifetimeSeconds) + static_cast<double>(request.FadeSeconds)
        - static_cast<double>(request.AgeSeconds);
    Mark mark{ .LandingOrder = 0, // once it is certain to land
               .Material = std::move(request.Material),
               .Width = request.Box.Size.X,
               .GoneAt = request.LifetimeSeconds != 0.0f ? Now + livesFor : never,
               .FadeSeconds = request.FadeSeconds,
               .Priority = request.Priority,
               .Pieces = std::move(cut.Pieces) };
    if (!CanMakeRoomFor(mark.Pieces.size(), mark.Priority))
    {
        ++Stats.WentForRoom;
        return;
    }
    if (!CanMakeRoomInPile(mark))
    {
        ++Stats.WentFromPile;
        return;
    }
    mark.LandingOrder = ++LastLandingOrder;
    MakeRoomInPile(mark);
    MakeRoomFor(mark.Pieces.size());
    for (std::size_t i = 0; i < mark.Pieces.size(); ++i)
    {
        mark.Pieces[i].Slot = Slots.Take();
        Writes.push_back({ .Slot = mark.Pieces[i].Slot, .Piece = std::move(cut.Geometry[i]) });
    }
    PieceCount += static_cast<std::uint32_t>(mark.Pieces.size());
    ++Stats.Landed;
    Marks.push_back(std::move(mark));
}

void DecalMarks::ListDraws()
{
    // Counted, placed, then filled in, so a receiver's draws stand together with nothing to sort.
    for (auto& [receiver, stretch] : DrawsOfReceiver)
        stretch.Count = 0;
    for (const Mark& mark : Marks)
        for (const Piece& piece : mark.Pieces)
            ++DrawsOfReceiver[piece.Receiver.Entity].Count;
    std::erase_if(DrawsOfReceiver, [](const auto& entry) { return entry.second.Count == 0; });
    std::uint32_t first = 0;
    for (auto& [receiver, stretch] : DrawsOfReceiver)
    {
        stretch.First = first;
        first += std::exchange(stretch.Count, 0);
    }
    Draws.resize(PieceCount);
    for (const Mark& mark : Marks)
        for (const Piece& piece : mark.Pieces)
        {
            Stretch& stretch = DrawsOfReceiver[piece.Receiver.Entity];
            Draws[stretch.First + stretch.Count++] = { .Material = mark.Material.GetToken(),
                                                       .Section = piece.Section,
                                                       .Slot = piece.Slot,
                                                       .IndexCount = piece.IndexCount,
                                                       .LandingOrder = mark.LandingOrder,
                                                       .Opacity = OpacityOf(mark),
                                                       .Bounds = piece.Bounds };
        }
}
