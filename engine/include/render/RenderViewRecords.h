#pragma once

#include <render/RenderViewFrame.h>

#include <cassert>
#include <cstddef>
#include <memory>
#include <span>

// The records of the views a frame draws: the main view's, built in and never moved, then
// one for each linked view. The linked views' storage is made by the first AddLinked, so a
// game that never draws one does not hold it. docs/renderer/linked-views.md, "Views in the
// runtime frame".
class RenderViewRecords
{
public:
    [[nodiscard]] RenderViewFrame& Main() { return MainRecord; }
    [[nodiscard]] const RenderViewFrame& Main() const { return MainRecord; }

    // This frame's linked views, record 1 first.
    [[nodiscard]] std::span<RenderViewFrame> Linked() { return { LinkedRecords.get(), LinkedCount }; }
    [[nodiscard]] std::span<const RenderViewFrame> Linked() const { return { LinkedRecords.get(), LinkedCount }; }

    // Records in use, the main view's included.
    [[nodiscard]] std::size_t Count() const { return 1 + LinkedCount; }

    [[nodiscard]] RenderViewFrame& operator[](std::size_t record)
    {
        return record == kMainRenderView ? MainRecord : Linked()[LinkedSlot(record)];
    }
    [[nodiscard]] const RenderViewFrame& operator[](std::size_t record) const
    {
        return record == kMainRenderView ? MainRecord : Linked()[LinkedSlot(record)];
    }

    // The next linked record, empty. At most kMaxLinkedViews a frame.
    RenderViewFrame& AddLinked()
    {
        assert(LinkedCount < kMaxLinkedViews);
        if (LinkedRecords == nullptr)
            LinkedRecords = std::make_unique<RenderViewFrame[]>(kMaxLinkedViews);
        return LinkedRecords[LinkedCount++];
    }

    // Empties the linked records in use and takes them back.
    void ClearLinked()
    {
        for (RenderViewFrame& view : Linked())
            view.Reset();
        LinkedCount = 0;
    }

    void Reset()
    {
        MainRecord.Reset();
        ClearLinked();
    }

    [[nodiscard]] bool HoldsLinkedStorage() const { return LinkedRecords != nullptr; }

private:
    [[nodiscard]] std::size_t LinkedSlot(std::size_t record) const
    {
        assert(record < Count());
        return record - 1;
    }

    RenderViewFrame MainRecord;
    std::unique_ptr<RenderViewFrame[]> LinkedRecords;
    std::size_t LinkedCount = 0;
};
