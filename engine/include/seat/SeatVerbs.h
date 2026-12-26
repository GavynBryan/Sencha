#pragma once

#include <authored/AuthoredAnnotations.h>
#include <authored/AuthoredApiDefinition.h>
#include <authored/VerbResult.h>
#include <core/metadata/EnumSchema.h>
#include <ecs/EntityId.h>

#include <array>
#include <cstdint>

class CharacterMoverPool;
class World;

enum class SeatRefusal : std::uint8_t
{
    None,
    NotCharacter,
    AlreadySeated,
    NoSeat,
    Taken,
    NotSeated,
    NoRoom,
};

template <>
struct EnumSchema<SeatRefusal>
{
    static constexpr std::array Values = {
        EnumValue{ SeatRefusal::None, "none" },
        EnumValue{ SeatRefusal::NotCharacter, "not_character", "Not a character", "Only a character that walks can sit." },
        EnumValue{ SeatRefusal::AlreadySeated, "already_seated", "Already seated" },
        EnumValue{ SeatRefusal::NoSeat, "no_seat", "No seat", "It is no seat, and no seat is fixed to it." },
        EnumValue{ SeatRefusal::Taken, "taken", "Taken", "Someone sits in every seat of it." },
        EnumValue{ SeatRefusal::NotSeated, "not_seated", "Not seated" },
        EnumValue{ SeatRefusal::NoRoom, "no_room", "No room", "Nothing beside or on top of it has room to stand." },
    };
};

class SeatOperations
{
public:
    SeatOperations(World& entities, CharacterMoverPool& movers)
        : Entities(&entities)
        , Movers(&movers)
    {
    }

    SENCHA_VERB("seat.enter")
    SENCHA_LABEL("Sit down")
    SENCHA_PHRASE("Sit {occupant} in {seat}")
    SENCHA_CATEGORY("Seats")
    SENCHA_REFUSES("not_character,already_seated,no_seat,taken")
    SENCHA_DESCRIPTION("Sits a character down, facing the way the seat does.")
    VerbRefusal<SeatRefusal> Enter(
        SENCHA_TARGET("occupant") SENCHA_LABEL("Occupant") EntityId occupant,
        SENCHA_ARG("seat") SENCHA_LABEL("Seat")
            SENCHA_DESCRIPTION("A seat, or the vehicle it is in: then a free seat of it, one that drives first and then "
                               "the nearest.") EntityId seat);

    SENCHA_VERB("seat.leave")
    SENCHA_LABEL("Get up")
    SENCHA_PHRASE("Have {occupant} get up")
    SENCHA_CATEGORY("Seats")
    SENCHA_REFUSES("not_seated,no_room")
    SENCHA_DESCRIPTION("Puts who sits beside what the seat is in, at the speed that goes.")
    VerbRefusal<SeatRefusal> Leave(SENCHA_TARGET("occupant") SENCHA_LABEL("Occupant") EntityId occupant);

    SENCHA_QUERY("seat.seated")
    SENCHA_LABEL("Seated")
    SENCHA_PHRASE("{occupant} is seated")
    SENCHA_CATEGORY("Seats")
    SENCHA_DESCRIPTION("Whether it sits in a seat.")
    bool Seated(SENCHA_ARG("occupant") SENCHA_LABEL("Occupant") EntityId occupant) const;

    [[nodiscard]] const World& AuthoredWorld() const { return *Entities; }

private:
    World* Entities;
    CharacterMoverPool* Movers;
};

#if !defined(SENCHA_CODEGEN)
#  include <seat/SeatVerbs.sencha.h>
#endif
