#include <anim/SkeletonJointNames.h>

#include <format>

SkeletonJointNames::SkeletonJointNames(const SkeletonData& skeleton)
{
    ByName.reserve(skeleton.Joints.size());
    for (std::size_t j = 0; j < skeleton.Joints.size(); ++j)
    {
        const auto [it, inserted] = ByName.emplace(skeleton.Joints[j].Name, static_cast<int>(j));
        if (!inserted)
            it->second = kAmbiguous;
    }
}

SkeletonJointNames::Match SkeletonJointNames::Find(std::string_view name) const
{
    const auto found = ByName.find(name);
    if (found == ByName.end())
        return {};
    if (found->second == kAmbiguous)
        return { .Result = Status::Ambiguous };
    return { .Result = Status::Found, .Joint = static_cast<std::uint16_t>(found->second) };
}

std::string DescribeJointNameFault(SkeletonJointNames::Status status, std::string_view skeleton, std::string_view joint)
{
    if (status == SkeletonJointNames::Status::Ambiguous)
        return std::format("'{}' has more than one joint named '{}'; reimport it so every joint has its own name",
                           skeleton, joint);
    return std::format("'{}' has no joint named '{}'", skeleton, joint);
}
