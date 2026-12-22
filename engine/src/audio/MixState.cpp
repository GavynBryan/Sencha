#include <audio/MixState.h>

#include <algorithm>
#include <format>

static_assert(DataTypeDefinition<MixState>::TypeName == kMixStateType);

std::string MixState::Finish(MixState& state)
{
    if (state.Changes.empty())
        return "a mix state changes at least one bus";
    for (const MixChange& change : state.Changes)
    {
        if (change.Bus.empty())
            return "a change names no bus";
        if (std::ranges::count(state.Changes, change.Bus, &MixChange::Bus) > 1)
            return std::format("it changes bus '{}' twice", change.Bus);
    }
    return {};
}
