#include "../CandidateOperationSupport.h"

#include <authored/AuthoredQueryCall.h>
#include <authored/AuthoredQueryDispatcher.h>
#include <authored/AuthoredQueryRegistry.h>

#include <format>

namespace candidate_operation
{
    namespace
    {
        struct AuthoredQueryPrepared
        {
            std::string Query;
            std::string EntityArgument;
            JsonValue Constants;
        };

        struct AuthoredQueryBound
        {
            AuthoredQueryCall Call;
            std::size_t EntitySlot = 0;
            MeasuredKind Answers = MeasuredKind::Number;
        };

        CandidatePrepared PrepareAuthoredQuery(const JsonValue& arguments, const CandidatePrepareContext&,
                                               std::string_view, std::vector<std::string>&)
        {
            const JsonValue* constants = arguments.Find("arguments");
            return Prepared(AuthoredQueryPrepared{ std::string(StringOr(arguments, "query", "")),
                                                   std::string(StringOr(arguments, "entity_argument", "")),
                                                   constants != nullptr ? *constants : JsonValue(JsonValue::Object{}) });
        }

        // The query's constants compile against its own declaration, exactly
        // as a verb binding's literals do, so both fail the same way.
        std::shared_ptr<const void> BindAuthoredQuery(const void* prepared, const CandidateBindEnvironment& environment,
                                                      std::string_view subject, std::vector<std::string>& errors)
        {
            const auto& authored = *static_cast<const AuthoredQueryPrepared*>(prepared);
            if (environment.Queries == nullptr)
            {
                errors.push_back(std::format("{}: no authored query catalog to resolve '{}' against", subject, authored.Query));
                return nullptr;
            }
            AuthoredQueryBound bound;
            const std::string_view entityArgument = authored.EntityArgument;
            const bool ok = CompileAuthoredQueryCall(*environment.Queries, environment.Tags, authored.Query, authored.Constants,
                                                     std::span(&entityArgument, 1), std::span(&bound.EntitySlot, 1),
                                                     subject, bound.Call, errors);
            if (!ok)
                return nullptr;
            const std::optional<MeasuredKind> answers =
                MeasuredKindOf(environment.Queries->Get(bound.Call.Query.Slot)->Result.Kind);
            if (!answers)
            {
                errors.push_back(std::format("{}: '{}' answers with a value no measure can rank", subject, authored.Query));
                return nullptr;
            }
            bound.Answers = *answers;
            return std::make_shared<const AuthoredQueryBound>(std::move(bound));
        }

        [[nodiscard]] CandidateMeasureStatus FromQuery(AuthoredQueryStatus status)
        {
            switch (status)
            {
            case AuthoredQueryStatus::Value: return CandidateMeasureStatus::Ok;
            case AuthoredQueryStatus::Unavailable:
            case AuthoredQueryStatus::NotYetKnown: return CandidateMeasureStatus::NotApplicable;
            case AuthoredQueryStatus::Stale:
            case AuthoredQueryStatus::Unbound: return CandidateMeasureStatus::Stale;
            case AuthoredQueryStatus::InvalidArguments:
            case AuthoredQueryStatus::InvalidResult: return CandidateMeasureStatus::Failed;
            }
            return CandidateMeasureStatus::Failed;
        }

        [[nodiscard]] MeasuredKind AnswerKind(const void* bound)
        {
            return static_cast<const AuthoredQueryBound*>(bound)->Answers;
        }

        void MeasureAuthoredQuery(CandidateRun& run, const void* state, std::span<const std::uint32_t> rows,
                                  std::span<float> values, std::span<CandidateMeasureStatus> statuses)
        {
            const auto& bound = *static_cast<const AuthoredQueryBound*>(state);
            const AuthoredQueryDispatcher* dispatcher = run.Queries();
            if (dispatcher == nullptr)
            {
                for (const std::uint32_t row : rows)
                    statuses[row] = CandidateMeasureStatus::NotApplicable;
                return;
            }

            AuthoredArguments& arguments = run.QueryArguments();
            arguments = bound.Call.Arguments;
            AuthoredValue& answer = run.QueryAnswer();
            for (const std::uint32_t row : rows)
            {
                arguments.Set(bound.EntitySlot, AuthoredValue::Entity(run.Entity(row)));
                const AuthoredQueryStatus status = dispatcher->Evaluate(bound.Call.Query, arguments.Values(), answer);
                statuses[row] = FromQuery(status);
                if (statuses[row] == CandidateMeasureStatus::Stale)
                    run.MarkDefinitionStale();
                double number = 0.0;
                if (status == AuthoredQueryStatus::Value)
                    (void)answer.TryGetNumber(number);
                values[row] = static_cast<float>(number);
            }
        }
    }

    CandidateMeasureDefinition AuthoredQueryMeasure()
    {
        CandidateMeasureDefinition definition;
        definition.Name = "candidates.measure.authored_query";
        definition.DisplayName = "Authored query";
        definition.Description = "Asks a game-declared authored query about each entity candidate. The engine's "
                                 "side of the call allocates nothing with non-string constants; the game's "
                                 "implementation is its own.";
        DataFieldSchema constants = MakeDataField(DataFieldKind::Record, "arguments", "Constant arguments");
        constants.Required = false;
        DataFieldSchema query = MakeDataField(DataFieldKind::String, "query", "Query");
        query.Reference.NamedIn = kMeasurableQueryNames;
        definition.Arguments = Record({ std::move(query),
                                        MakeDataField(DataFieldKind::String, "entity_argument", "Entity argument",
                                                      "The query's Entity argument that receives the candidate."),
                                        std::move(constants) });
        definition.OpenArguments = true;
        definition.Cost = CandidateCostClass::Entity;
        definition.AppliesTo = CandidateAppliesTo::Entity;
        definition.Prepare = PrepareAuthoredQuery;
        definition.Bind = BindAuthoredQuery;
        definition.KindOnceBound = AnswerKind;
        definition.Measure = MeasureAuthoredQuery;
        return definition;
    }
}
