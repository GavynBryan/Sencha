#pragma once

// Internal Jolt-side header: keeps an image of each body that is partly through a link where the link puts it, for
// characters and queries to meet on the far side (docs/physics/rigid-bodies.md, "Images through a link").

#include <physics/BodyInOpening.h>

#include <cstddef>
#include <optional>
#include <vector>

struct PhysicsWorldImpl;

class LinkImages
{
public:
    explicit LinkImages(PhysicsWorldImpl& world);

    // Makes, moves and removes images so that each body of World.InOpenings that reaches behind its opening has one.
    void Update();
    void UpdateOf(PhysicsBodyId body);
    void RemoveOf(PhysicsBodyId body);

    [[nodiscard]] std::size_t Count() const { return Images.size(); }
    // The body it is an image of and the way through; null for a body that is no image.
    [[nodiscard]] const BodyInOpening* SourceOf(PhysicsBodyId image) const;
    // The body it is an image of; any other body is itself.
    [[nodiscard]] PhysicsBodyId RealBody(PhysicsBodyId body) const;

private:
    struct Image
    {
        BodyInOpening Source{};
        PhysicsBodyId Body{};
    };

    [[nodiscard]] const BodyInOpening* OpeningReachedThroughBy(PhysicsBodyId body) const;
    void Place(const Image& image);
    [[nodiscard]] std::optional<Image> Make(const BodyInOpening& source);
    void Destroy(const Image& image);

    PhysicsWorldImpl& World;
    std::vector<Image> Images;
};
