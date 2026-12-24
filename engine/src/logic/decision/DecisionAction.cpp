#include <logic/decision/DecisionAction.h>

std::string DecisionAction::Finish(DecisionAction& action)
{
    if (action.ToLastSeen && !action.Position.empty())
        return "it goes both to a chosen place and to the last seen one";
    if (action.Position.empty() && !action.PositionParameters.empty())
        return "it gives parameters to a position it does not name";
    return {};
}
