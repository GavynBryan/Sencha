#include "CandidateSlotQueries.h"

#include <authored/AuthoredQueryDispatcher.h>
#include <authored/AuthoredQueryRegistry.h>
#include <authored/AuthoredValueTraits.h>

#include <algorithm>
#include <format>

namespace
{
    [[nodiscard]] bool IsPlaceRecord(const DataFieldSchema& field)
    {
        static const DataFieldSchema kPlace = [] {
            DataFieldSchema place;
            AuthoredValueTraits<CandidatePoint>::Describe(place);
            return place;
        }();
        return field.Kind == DataFieldKind::Record
            && std::ranges::equal(field.Children, kPlace.Children, [](const DataFieldSchema& a, const DataFieldSchema& b) {
                   return a.Key == b.Key && a.Kind == b.Kind;
               });
    }

    [[nodiscard]] bool IsPlace(const DataFieldSchema& field)
    {
        return field.Kind == DataFieldKind::Entity || (field.Kind == DataFieldKind::Vector && field.VectorLength == 3)
            || IsPlaceRecord(field);
    }

    [[nodiscard]] bool AnswersWithPlaces(const DataFieldSchema& result)
    {
        return IsPlace(result) || (result.Kind == DataFieldKind::Array && IsPlace(result.Children.front()));
    }

    [[nodiscard]] CandidatePoint PlaceFrom(const AuthoredValue& value)
    {
        CandidatePoint place;
        if (value.Kind() == AuthoredValueKind::Record)
        {
            (void)AuthoredValueTraits<Vec3d>::Decode(value.Children()[0], place.Position);
            (void)AuthoredValueTraits<Vec3d>::Decode(value.Children()[1], place.Forward);
            (void)value.Children()[2].TryGetEntity(place.Entity);
        }
        else if (!value.TryGetEntity(place.Entity))
            (void)AuthoredValueTraits<Vec3d>::Decode(value, place.Position);
        return place;
    }
}

std::optional<CandidateEvaluation::SlotQuery> BindSlotQuery(const CandidateSlotDesc& slot, std::uint8_t index,
                                                            const AuthoredQueryRegistry* queries,
                                                            std::vector<std::string>& errors)
{
    const std::string subject = std::format("slot '{}'", slot.Name);
    if (queries == nullptr)
    {
        errors.push_back(std::format("{}: no authored query catalog to resolve '{}' against", subject, slot.Query));
        return std::nullopt;
    }
    CandidateEvaluation::SlotQuery bound;
    bound.Slot = index;
    std::vector<std::string_view> asker;
    if (const AuthoredQueryDefinition* definition = queries->Get(queries->Find(slot.Query)))
        if (const std::optional<std::string_view> argument = AskerArgumentOf(*definition);
            argument && slot.Constants.Find(*argument) == nullptr)
            asker.push_back(*argument);
    bound.AskerSlots.resize(asker.size());
    if (!CompileAuthoredQueryCall(*queries, slot.Query, slot.Constants, asker, bound.AskerSlots, subject, bound.Call, errors))
        return std::nullopt;
    if (!AnswersWithPlaces(queries->Get(bound.Call.Query.Slot)->Result))
    {
        errors.push_back(std::format("{}: '{}' does not answer with places", subject, slot.Query));
        return std::nullopt;
    }
    return bound;
}

void AppendSlotAnswer(const CandidateEvaluation::SlotQuery& query, const AuthoredQueryDispatcher& queries, EntityId asker,
                      AuthoredArguments& arguments, AuthoredValue& answer, std::vector<CandidatePoint>& points)
{
    arguments.Resize(query.Call.Arguments.Size());
    for (std::size_t slot = 0; slot < query.Call.Arguments.Size(); ++slot)
        arguments.Set(slot, query.Call.Arguments.At(slot));
    for (const std::size_t slot : query.AskerSlots)
        arguments.Set(slot, AuthoredValue::Entity(asker));
    if (queries.Evaluate(query.Call.Query, arguments.Values(), answer) != AuthoredQueryStatus::Value)
        return;
    if (answer.Kind() != AuthoredValueKind::Array)
        points.push_back(PlaceFrom(answer));
    else
        for (const AuthoredValue& place : answer.Children())
            points.push_back(PlaceFrom(place));
}
