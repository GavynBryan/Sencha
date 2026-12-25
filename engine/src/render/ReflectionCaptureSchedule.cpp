#include <render/ReflectionCaptureSchedule.h>

#include <math/geometry/3d/AabbDistance.h>

#include <algorithm>
#include <cassert>

void ReflectionCaptureSchedule::Update(const Frame& frame)
{
    for (Slot& slot : Slots)
        if (IsShown(slot))
            slot.ShownSeconds += frame.Seconds;

    RankVolumes(frame);
    AssignSlots();
    MarkWhatChanged();
    if (Current.FacesDrawn == 0)
        BeginNextCapture();
    ChooseJob(frame.FaceBudget);
}

void ReflectionCaptureSchedule::RankVolumes(const Frame& frame)
{
    Ranking.clear();
    for (const PlacedReflectionVolume& volume : frame.Volumes)
        Ranking.push_back(Ranked{ .Volume = &volume,
                                  .Distance = DistanceToBounds(frame.Eye, volume.Box),
                                  .HoldsSlot = SlotHeldBy(volume.Key).has_value() });

    const auto rankedDistance = [](const Ranked& ranked) {
        return ranked.HoldsSlot ? ranked.Distance * kHolderDistanceScale : ranked.Distance;
    };
    std::ranges::sort(Ranking, [&](const Ranked& a, const Ranked& b) {
        if (rankedDistance(a) != rankedDistance(b))
            return rankedDistance(a) < rankedDistance(b);
        if (a.HoldsSlot != b.HoldsSlot)
            return a.HoldsSlot;
        return a.Volume->Key < b.Volume->Key;
    });

    const std::size_t given = std::min<std::size_t>(Ranking.size(), kMaxReflectionCubes);
    WithoutSlot = static_cast<std::uint32_t>(Ranking.size() - given);
    Ranking.resize(given);
}

void ReflectionCaptureSchedule::AssignSlots()
{
    for (std::uint32_t index = 0; index < kMaxReflectionCubes; ++index)
    {
        const bool keepsIt = std::ranges::any_of(
            Ranking, [&](const Ranked& ranked) { return ranked.Volume->Key == Slots[index].Volume.Key; });
        if (Slots[index].State != SlotState::Free && !keepsIt)
            Release(index);
    }

    for (const Ranked& ranked : Ranking)
    {
        const std::optional<std::uint32_t> held = SlotHeldBy(ranked.Volume->Key);
        Slot& slot = Slots[held ? *held : FirstFreeSlot()];
        if (slot.State == SlotState::Free)
            slot.State = SlotState::AwaitingFirstPicture;
        slot.Volume = *ranked.Volume;
        slot.Distance = ranked.Distance;
    }
}

void ReflectionCaptureSchedule::MarkWhatChanged()
{
    for (Slot& slot : Slots)
        if (slot.State == SlotState::Shown && slot.Pictured.Content != slot.Volume.Content)
            slot.State = SlotState::ShownOutOfDate;
    if (Current.State == CaptureState::Drawing && Current.Volume.Content != Slots[Current.Slot].Volume.Content)
        Current.State = CaptureState::DrawingOutOfDate;
}

void ReflectionCaptureSchedule::BeginNextCapture()
{
    Current = {};
    const auto goesBefore = [](const Slot& a, const Slot& b) {
        if (a.PicturedAt != b.PicturedAt)
            return a.PicturedAt < b.PicturedAt;
        if (a.Distance != b.Distance)
            return a.Distance < b.Distance;
        return a.Volume.Key < b.Volume.Key;
    };
    const Slot* next = nullptr;
    for (const Slot& slot : Slots)
    {
        const bool isDue = slot.State == SlotState::AwaitingFirstPicture || slot.State == SlotState::ShownOutOfDate;
        if (isDue && (next == nullptr || goesBefore(slot, *next)))
            next = &slot;
    }
    if (next != nullptr)
        Current = Capture{ .State = CaptureState::Drawing,
                           .Slot = static_cast<std::uint32_t>(next - Slots.data()),
                           .Volume = next->Volume };
}

void ReflectionCaptureSchedule::ChooseJob(std::uint32_t faceBudget)
{
    FrameJob.reset();
    const std::uint32_t facesLeft = kReflectionCubeFaces - Current.FacesDrawn;
    if (Current.State == CaptureState::Idle || (faceBudget == 0 && facesLeft != 0))
        return;
    FrameJob = ReflectionCaptureJob{ .Volume = Current.Volume,
                                     .FirstFace = Current.FacesDrawn,
                                     .FaceCount = std::min(faceBudget, facesLeft),
                                     .Slot = Current.Slot };
}

void ReflectionCaptureSchedule::ConfirmJobDone()
{
    if (!FrameJob)
        return;
    const bool isInItsSlot = FrameJob->FillsSlot();
    Current.FacesDrawn += FrameJob->FaceCount;
    FrameJob.reset();
    if (!isInItsSlot)
        return;

    Slot& slot = Slots[Current.Slot];
    slot.State = Current.State == CaptureState::DrawingOutOfDate ? SlotState::ShownOutOfDate : SlotState::Shown;
    slot.Pictured = Current.Volume;
    slot.PicturedAt = ++PicturesFinished;
    Current = {};
}

std::optional<ReflectionCube> ReflectionCaptureSchedule::CubeOf(RenderEntityKey volume,
                                                                ViewDrawn view) const
{
    const std::optional<std::uint32_t> held = SlotHeldBy(volume);
    if (!held || !IsShown(Slots[*held]))
        return std::nullopt;
    const bool seesTheJobDone = view == ViewDrawn::AfterTheJob && IsFilledThisFrame(*held);
    const PlacedReflectionVolume& pictured = seesTheJobDone ? FrameJob->Volume : Slots[*held].Pictured;
    return ReflectionCube{ .Slot = *held,
                           .CapturePoint = pictured.CapturePoint,
                           .Weight = std::min(Slots[*held].ShownSeconds / kFadeInSeconds, 1.0f) };
}

void ReflectionCaptureSchedule::InvalidateAll()
{
    for (Slot& slot : Slots)
        if (slot.State == SlotState::Shown)
            slot.State = SlotState::ShownOutOfDate;
    if (Current.State == CaptureState::Drawing)
        Current.State = CaptureState::DrawingOutOfDate;
}

void ReflectionCaptureSchedule::Release(std::uint32_t slot)
{
    Slots[slot] = {};
    if (Current.State != CaptureState::Idle && Current.Slot == slot)
        Current = {};
}

bool ReflectionCaptureSchedule::IsShown(const Slot& slot)
{
    return slot.State == SlotState::Shown || slot.State == SlotState::ShownOutOfDate;
}

bool ReflectionCaptureSchedule::IsFilledThisFrame(std::uint32_t slot) const
{
    return FrameJob && FrameJob->FillsSlot() && FrameJob->Slot == slot;
}

std::optional<std::uint32_t> ReflectionCaptureSchedule::SlotHeldBy(RenderEntityKey volume) const
{
    for (std::uint32_t index = 0; index < kMaxReflectionCubes; ++index)
        if (Slots[index].State != SlotState::Free && Slots[index].Volume.Key == volume)
            return index;
    return std::nullopt;
}

std::uint32_t ReflectionCaptureSchedule::FirstFreeSlot() const
{
    const auto free = std::ranges::find(Slots, SlotState::Free, &Slot::State);
    assert(free != Slots.end() && "no more volumes are ranked than there are slots");
    return static_cast<std::uint32_t>(free - Slots.begin());
}
