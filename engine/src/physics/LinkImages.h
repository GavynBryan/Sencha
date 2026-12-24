#pragma once

// Internal Jolt-side header: keeps an image of each body and character near an opening where the link puts it, for
// what comes from the far side to meet (docs/physics/rigid-bodies.md, "Images through a link").

#include <physics/BodyInOpening.h>

#include <cstddef>
#include <optional>
#include <vector>

struct PhysicsWorldImpl;

class LinkImages
{
public:
    explicit LinkImages(PhysicsWorldImpl& world);

    // Makes, moves and removes images so that each body of World.InOpenings that may be met through its opening
    // has one.
    void Update();
    // The aperture a character stands at, whose body this is, until told again; null away from any.
    void SetOpeningOfCharacter(PhysicsBodyId body, const KeyedAperture* aperture);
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

    [[nodiscard]] const BodyInOpening* OpeningOf(PhysicsBodyId body) const;
    [[nodiscard]] bool MayBeMetFar(const BodyInOpening& opening) const;
    void Place(const Image& image);
    [[nodiscard]] std::optional<Image> Make(const BodyInOpening& source);
    void Destroy(const Image& image);

    PhysicsWorldImpl& World;
    std::vector<BodyInOpening> Characters;
    std::vector<Image> Images;
};
