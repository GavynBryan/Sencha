#pragma once

#include <authored/VerbResult.h>

template <AuthoredRefusalReason E>
[[nodiscard]] bool Refused(const VerbAnswer& answer, E reason)
{
    return answer.Status == VerbAdmission::Refused && answer.Detail == static_cast<std::uint16_t>(reason);
}
