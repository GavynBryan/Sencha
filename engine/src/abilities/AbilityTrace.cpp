#include <abilities/AbilityTrace.h>

std::string_view AbilityRefusalName(AbilityRefusal refusal)
{
    switch (refusal)
    {
    case AbilityRefusal::None: return "none";
    case AbilityRefusal::NotGranted: return "not granted";
    case AbilityRefusal::Undefined: return "undefined";
    case AbilityRefusal::ActivationFailed: return "activation failed";
    case AbilityRefusal::Instances: return "at its instance limit";
    case AbilityRefusal::Capacity: return "no room";
    case AbilityRefusal::CostFailed: return "cannot pay";
    case AbilityRefusal::PredictionFull: return "too many guesses undecided";
    case AbilityRefusal::TagsFull: return "no room for its tags";
    case AbilityRefusal::Stopped: return "its time is stopped";
    }
    return "unknown";
}
