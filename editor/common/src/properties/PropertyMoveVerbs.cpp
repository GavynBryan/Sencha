#include "properties/PropertyMoveVerbs.h"

#include <string>

void AppendMoveVerbs(std::vector<PropertyVerb>& verbs, std::size_t index, std::size_t count)
{
    if (index > 0)
        verbs.push_back({ .Id = std::string(kMoveEarlierVerb), .Label = "Move earlier" });
    if (index + 1 < count)
        verbs.push_back({ .Id = std::string(kMoveLaterVerb), .Label = "Move later" });
}

int MoveVerbPlaces(std::string_view verb)
{
    return verb == kMoveEarlierVerb ? -1 : verb == kMoveLaterVerb ? 1 : 0;
}
