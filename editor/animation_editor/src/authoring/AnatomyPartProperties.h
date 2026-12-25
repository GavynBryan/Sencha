#pragma once

#include "authoring/AnatomyRegions.h"
#include "properties/PropertySource.h"

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

struct AnatomyAuthoring;

// The Body lens's card for the picked part: what it hangs from, its shapes, what a hit there counts as, how it bends,
// and its numbers folded beneath.
class AnatomyPartProperties final : public IPropertySource
{
public:
    explicit AnatomyPartProperties(AnatomyAuthoring& body) : Body(body) {}

    [[nodiscard]] std::string Title() const;
    // Moves on with the part picked.
    [[nodiscard]] std::uint64_t Revision() const;

    [[nodiscard]] std::vector<PropertyNode> Nodes() const override;
    bool BeginEdit(std::string_view key) override;
    PropertyEditResult PreviewEdit(std::string_view key, std::string_view value) override;
    PropertyEditResult CommitEdit(std::string_view key, std::string_view value) override;
    void CancelEdit(std::string_view key) override;
    PropertyEditResult Act(std::string_view key, std::string_view verb, std::string_view choice) override;

private:
    void AppendShapes(std::size_t part, std::vector<PropertyNode>& nodes) const;
    [[nodiscard]] PropertyNode Region(std::size_t part) const;
    [[nodiscard]] PropertyNode Numbers(std::size_t part) const;
    // What a hit on the picked shape counts as; none for a part without shapes.
    [[nodiscard]] std::string PickedRegion(std::size_t part) const;
    [[nodiscard]] std::vector<RegionChoice> Regions(std::size_t part) const;
    [[nodiscard]] std::optional<std::size_t> PartAcross(std::size_t part) const;
    [[nodiscard]] PropertyEditResult Rename(std::size_t part, std::string_view name);
    [[nodiscard]] PropertyEditResult ChangeShapes(std::size_t part, std::string_view verb);
    [[nodiscard]] PropertyEditResult SetRegion(std::size_t part, std::string_view text);
    [[nodiscard]] PropertyEditResult Bend(std::size_t part, std::string_view kind);
    [[nodiscard]] PropertyEditResult Hang(std::size_t part, std::string_view onto);

    AnatomyAuthoring& Body;
};

inline constexpr std::string_view kAnatomyPartName = "name";
