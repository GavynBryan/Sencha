#pragma once

#include <anatomy/AnatomyData.h>
#include <math/Quat.h>

#include <cstddef>
#include <cstdint>
#include <functional>
#include <span>
#include <string>
#include <vector>

struct AnatomyCharacter;
struct AnatomyReading;

// What somebody does to a body, as the body it makes: each done to the limb across the middle too when both sides are
// asked for and there is one.
enum class AnatomySides : std::uint8_t
{
    One,
    Both,
};

[[nodiscard]] AnatomyData KeepGuesses(const AnatomyCharacter& character, const AnatomyReading& reading,
                                      std::span<const std::size_t> guesses, AnatomySides sides);
// A part for a bone the guess has made part of another.
[[nodiscard]] AnatomyData AddPartOn(const AnatomyCharacter& character, const AnatomyReading& reading,
                                    std::uint16_t bone, AnatomySides sides);
[[nodiscard]] AnatomyData RemovePart(const AnatomyCharacter& character, const AnatomyData& body, std::size_t part,
                                     AnatomySides sides);

using AnatomyPartChange = std::function<void(AnatomyPart&)>;
[[nodiscard]] AnatomyData ChangePart(const AnatomyCharacter& character, AnatomyData body, std::size_t part,
                                     const AnatomyPartChange& change, AnatomySides sides);
// One of a part's shapes made two, each fitted to its half of the flesh. Unchanged where the body can hold no more.
[[nodiscard]] AnatomyData SplitShape(const AnatomyCharacter& character, const AnatomyReading& reading, std::size_t part,
                                     std::size_t shape, AnatomySides sides);
// Across the middle, the shape with the same number.
[[nodiscard]] AnatomyData CountHitsAs(const AnatomyCharacter& character, AnatomyData body, std::size_t part,
                                      std::size_t shape, const std::string& region, AnatomySides sides);
// It keeps the joint it has, or is given the one its clips suggest where it hung from nothing.
[[nodiscard]] AnatomyData HangPart(const AnatomyCharacter& character, const AnatomyReading& reading, std::size_t part,
                                   std::size_t onto, AnatomySides sides);
[[nodiscard]] AnatomyData BendPartAs(const AnatomyCharacter& character, const AnatomyReading& reading,
                                     std::size_t part, AnatomyJointKind kind, AnatomySides sides);
// The parts nobody has shaped, as this fineness has them. One it has none for goes, unless somebody has named it or
// said what a hit there counts as.
[[nodiscard]] AnatomyData DivideAs(const AnatomyCharacter& character, const AnatomyReading& reading,
                                   std::size_t fineness);
// A changed part as the guess has it again.
[[nodiscard]] AnatomyData UseGuessFor(const AnatomyCharacter& character, const AnatomyReading& reading,
                                      std::size_t part, AnatomySides sides);

// The turns the character's clips make of a part against what it hangs from.
[[nodiscard]] std::vector<Quatf> ClipTurns(const AnatomyCharacter& character, const AnatomyReading& reading,
                                           std::size_t part);
