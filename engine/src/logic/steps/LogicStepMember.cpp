#include <logic/steps/LogicStepMember.h>

std::vector<std::string_view> LogicMemberNames(std::span<const LogicStepMember> members)
{
    std::vector<std::string_view> names;
    for (const LogicStepMember& member : members)
        names.push_back(member.Name);
    return names;
}
