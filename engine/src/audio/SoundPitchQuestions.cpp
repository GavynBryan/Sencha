#include <audio/SoundPitchQuestions.h>

#include <assets/data/DataAssetCache.h>
#include <audio/SoundDefinition.h>
#include <authored/AuthoredQueryDispatcher.h>
#include <core/logging/Logger.h>
#include <ecs/World.h>
#include <gameplay_tags/GameplayTagRegistry.h>
#include <math/ConsiderationRule.h>

#include <algorithm>
#include <format>
#include <string>
#include <vector>

SoundPitchQuestions::SoundPitchQuestions(Logger& log, const DataAssetCache& definitions,
                                         const AuthoredQueryDispatcher* queries)
    : Log(log)
    , Definitions(definitions)
    , Queries(queries)
{
}

std::optional<float> SoundPitchQuestions::ShareFor(const World& world, DataAssetHandle sound,
                                                   const SoundPitchFollow& follow, EntityId asker)
{
    if (Queries == nullptr)
        return std::nullopt;
    Question& question = QuestionOf(world, sound, follow);
    if (!question.Call)
        return std::nullopt;
    const AuthoredQueryStatus status = AskFor(*question.Call, asker, *Queries, question.Arguments, Answer);
    double number = 0.0;
    if (status == AuthoredQueryStatus::Value && Answer.TryGetNumber(number))
        return follow.ShareAt(static_cast<float>(number));
    if (status == AuthoredQueryStatus::InvalidArguments)
        Report(question, sound, std::format("'{}' refuses what it is given", follow.Question.Query));
    else if (status != AuthoredQueryStatus::Unavailable && status != AuthoredQueryStatus::NotYetKnown)
        Report(question, sound, std::format("nothing here answers '{}'", follow.Question.Query));
    return std::nullopt;
}

SoundPitchQuestions::Question& SoundPitchQuestions::QuestionOf(const World& world, DataAssetHandle sound,
                                                               const SoundPitchFollow& follow)
{
    const GameplayTagRegistry* tags = world.TryGetResource<GameplayTagRegistry>();
    const CompiledFor now{ .Reload = Definitions.GetReloadVersion(sound),
                           .Queries = CatalogStamp::Of(Queries->Registry()),
                           .Tags = tags != nullptr ? TagVocabularyStamp::Of(*tags) : TagVocabularyStamp{} };
    Question& question = Questions[sound];
    if (question.For == now)
        return question;
    question = Question{ .For = now };
    std::vector<std::string> errors;
    AskedQueryCall call;
    const bool compiled = CompileAskedQueryCall(Queries->Registry(), tags,
                                                follow.Question.Query, follow.Question.Constants, "pitch_follows", call,
                                                errors);
    if (!compiled)
        Report(question, sound, errors.front());
    else if (!MeasuredKindOf(Queries->Registry().Get(call.Call.Query.Slot)->Result.Kind))
        Report(question, sound, std::format("'{}' answers neither a number nor a yes or no", follow.Question.Query));
    else
        question.Call = std::move(call);
    return question;
}

void SoundPitchQuestions::Report(Question& question, DataAssetHandle sound, std::string_view problem)
{
    if (!question.Reported)
        Log.Warn("the pitch of '{}' follows nothing: {}", Definitions.GetName(sound), problem);
    question.Reported = true;
}

void SoundPitchQuestions::ForgetUnloaded()
{
    std::erase_if(Questions, [&](const auto& question) {
        return Definitions.TryGet<SoundDefinition>(question.first, kSoundDefinitionType) == nullptr;
    });
}
