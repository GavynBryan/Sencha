#pragma once

#include <assets/data/DataAssetHandle.h>
#include <authored/AuthoredQueryCall.h>
#include <ecs/EntityId.h>

#include <cstdint>
#include <optional>
#include <string_view>
#include <unordered_map>

class AuthoredQueryDispatcher;
class DataAssetCache;
class Logger;
class World;
struct SoundPitchFollow;

// Asks what each sound's pitch follows (SoundDefinition::PitchFollows). A question is compiled once for all
// playings of its sound, and again once the sound is reloaded. Main thread only.
class SoundPitchQuestions
{
public:
    // Everything given outlives it. Without `queries` no pitch follows anything, as in an editor.
    SoundPitchQuestions(Logger& log, const DataAssetCache& definitions, const AuthoredQueryDispatcher* queries);

    // Where the answer for `asker` stands between the two `follow` names, 0 to 1. Nothing when there is none;
    // the log says so once when the content is at fault.
    [[nodiscard]] std::optional<float> ShareFor(const World& world, DataAssetHandle sound, const SoundPitchFollow& follow,
                                                EntityId asker);
    void ForgetUnloaded();

private:
    struct Question
    {
        std::uint64_t ReloadVersion = 0;
        std::optional<AskedQueryCall> Call{};
        bool Reported = false;
    };

    [[nodiscard]] Question& QuestionOf(const World& world, DataAssetHandle sound, const SoundPitchFollow& follow);
    void Report(Question& question, DataAssetHandle sound, std::string_view problem);

    Logger& Log;
    const DataAssetCache& Definitions;
    const AuthoredQueryDispatcher* Queries;
    std::unordered_map<DataAssetHandle, Question> Questions;
    AuthoredArguments Arguments; // kept for its storage
    AuthoredValue Answer;
};
