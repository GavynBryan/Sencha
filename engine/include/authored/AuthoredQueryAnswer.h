#pragma once

#include <authored/AuthoredQueryStatus.h>

#include <cassert>
#include <optional>
#include <utility>

// What a generated query method answers when it can also tell that the answer is not known yet. One that either has
// a value or does not apply returns std::optional.
template<typename T>
class AuthoredQueryAnswer
{
public:
    AuthoredQueryAnswer(T value)
        : Held(std::move(value))
    {
    }

    AuthoredQueryAnswer(AuthoredQueryStatus whyNot)
        : Outcome(whyNot)
    {
        assert(whyNot != AuthoredQueryStatus::Value);
    }

    [[nodiscard]] AuthoredQueryStatus Status() const { return Outcome; }
    [[nodiscard]] const std::optional<T>& Value() const { return Held; }

private:
    std::optional<T> Held;
    AuthoredQueryStatus Outcome = AuthoredQueryStatus::Value;
};
