#pragma once

#include <anatomy/AnatomyData.h>

#include <cstddef>
#include <cstdint>
#include <functional>
#include <optional>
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

// The part across the middle, where what is done to this one is done to that too.
[[nodiscard]] std::optional<std::size_t> PartDoneWith(const AnatomyCharacter& character, const AnatomyData& body,
                                                      std::size_t part, AnatomySides sides);

// What keeping parts of the guess comes to, for whoever says it before it is done and for doing it.
struct AnatomyKeeping
{
    AnatomyData Body; // with them kept
    // Of its parts, the new ones: those asked for, and those that come with them so that everything hangs together.
    std::vector<std::size_t> Asked = {};
    std::vector<std::size_t> Joining = {};
    // The body can hold no such many: nothing of it is to be done.
    bool HasRoom = true;

    [[nodiscard]] std::size_t Added() const { return Asked.size() + Joining.size(); }
};
// Of a bone the guess has made part of another, a part of its own. With no bones, only what joins the body's loose
// parts.
[[nodiscard]] AnatomyKeeping KeepPartsOn(const AnatomyCharacter& character, const AnatomyReading& reading,
                                         std::span<const std::uint16_t> bones, AnatomySides sides);
[[nodiscard]] AnatomyData RemovePart(const AnatomyCharacter& character, const AnatomyData& body, std::size_t part,
                                     AnatomySides sides);

using AnatomyPartChange = std::function<void(AnatomyPart&)>;
[[nodiscard]] AnatomyData ChangePart(const AnatomyCharacter& character, AnatomyData body, std::size_t part,
                                     const AnatomyPartChange& change, AnatomySides sides);
// How many more the body then has: the part across is given all of this one's, however many it had.
[[nodiscard]] std::size_t ShapesSplittingAdds(const AnatomyCharacter& character, const AnatomyData& body,
                                              std::size_t part, AnatomySides sides);
// One of a part's shapes made two, each fitted to its half of the flesh.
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
// The joint its clips suggest in place of its own; none for a part that hangs from nothing. The other side keeps its own.
[[nodiscard]] AnatomyData GuessJointAgain(const AnatomyCharacter& character, const AnatomyReading& reading,
                                          std::size_t part);
// Off what it hangs from, and onto what the guess has it on; from nothing where that is nothing.
[[nodiscard]] AnatomyData HangAsGuessed(const AnatomyCharacter& character, const AnatomyReading& reading,
                                        std::size_t part);
// Its joint allowing all that the clips use of it too, and the one across from it what they use of either.
[[nodiscard]] AnatomyData AllowWhatClipsUse(const AnatomyCharacter& character, const AnatomyReading& reading,
                                            std::size_t part, AnatomySides sides);
