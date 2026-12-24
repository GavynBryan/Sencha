#include "CandidateOperationSupport.h"

#include <gameplay_tags/GameplayTagQueryNames.h>
#include <gameplay_tags/GameplayTagRegistry.h>
#include <navigation/NavigationQuery.h>

#include <algorithm>
#include <cmath>
#include <format>
#include <limits>
#include <utility>

namespace candidate_operation
{
    DataFieldSchema SlotField(std::string key, std::string displayName, std::string fallback)
    {
        DataFieldSchema field = MakeDataField(DataFieldKind::String, std::move(key), std::move(displayName),
                                              "A slot the evaluation declares, or \"querier\".");
        if (!fallback.empty())
        {
            field.Required = false;
            field.Default = std::move(fallback);
        }
        return field;
    }

    DataFieldSchema FloatField(std::string key, std::string displayName, std::optional<double> fallback,
                               std::optional<double> minimum)
    {
        DataFieldSchema field = MakeDataField(DataFieldKind::Float, std::move(key), std::move(displayName));
        field.Numeric.Minimum = minimum;
        if (fallback)
        {
            field.Required = false;
            field.Default = *fallback;
        }
        return field;
    }

    DataFieldSchema IntField(std::string key, std::string displayName, std::int64_t fallback, std::int64_t minimum)
    {
        DataFieldSchema field = MakeDataField(DataFieldKind::Int, std::move(key), std::move(displayName));
        field.Numeric.Minimum = static_cast<double>(minimum);
        field.Required = false;
        field.Default = fallback;
        return field;
    }

    DataFieldSchema BoolField(std::string key, std::string displayName, bool fallback)
    {
        DataFieldSchema field = MakeDataField(DataFieldKind::Bool, std::move(key), std::move(displayName));
        field.Required = false;
        field.Default = fallback;
        return field;
    }

    DataFieldSchema EnumField(std::string key, std::string displayName,
                              std::initializer_list<std::string_view> choices, std::string_view fallback)
    {
        DataFieldSchema field = MakeDataField(DataFieldKind::Enum, std::move(key), std::move(displayName));
        for (const std::string_view choice : choices)
            field.EnumChoices.push_back(DataEnumChoice{ std::string(choice), std::string(choice), {} });
        if (!fallback.empty())
        {
            field.Required = false;
            field.Default = std::string(fallback);
        }
        return field;
    }

    DataFieldSchema Record(std::initializer_list<DataFieldSchema> fields)
    {
        DataFieldSchema record = AuthoredRecordRoot();
        record.Children.assign(fields.begin(), fields.end());
        return record;
    }

    std::string_view StringOr(const JsonValue& arguments, std::string_view key, std::string_view fallback)
    {
        const JsonValue* value = arguments.Find(key);
        return value != nullptr && value->IsString() ? std::string_view(value->AsString()) : fallback;
    }

    bool BoolOr(const JsonValue& arguments, std::string_view key, bool fallback)
    {
        const JsonValue* value = arguments.Find(key);
        return value != nullptr && value->IsBool() ? value->AsBool() : fallback;
    }

    float FloatOr(const JsonValue& arguments, std::string_view key, float fallback)
    {
        return static_cast<float>(arguments.NumberOr(key, fallback));
    }

    float FiniteFloatOr(const JsonValue& arguments, std::string_view key, float fallback,
                        std::string_view subject, std::vector<std::string>& errors)
    {
        const double value = arguments.NumberOr(key, fallback);
        if (std::isfinite(value) && std::abs(value) <= std::numeric_limits<float>::max())
            return static_cast<float>(value);
        errors.push_back(std::format("{}: {} is a finite number", subject, key));
        return fallback;
    }

    std::uint32_t StepCountOr(const JsonValue& arguments, std::string_view key, std::uint32_t fallback,
                              std::string_view subject, std::vector<std::string>& errors)
    {
        const double value = arguments.NumberOr(key, fallback);
        if (value >= 1.0 && value <= kMaxGeneratorSteps && value == std::floor(value))
            return static_cast<std::uint32_t>(value);
        errors.push_back(std::format("{}: {} is a whole number from 1 to {}", subject, key, kMaxGeneratorSteps));
        return fallback;
    }

    GridExtent ReadGridExtent(const JsonValue& arguments, std::string_view subject, std::vector<std::string>& errors)
    {
        GridExtent grid;
        grid.Radius = FiniteFloatOr(arguments, "radius", 0.0f, subject, errors);
        grid.Spacing = FiniteFloatOr(arguments, "spacing", 1.0f, subject, errors);
        if (!(grid.Spacing > 0.0f))
        {
            errors.push_back(std::string(subject) + ": spacing is positive");
            return GridExtent{};
        }
        const double steps = std::floor(static_cast<double>(grid.Radius) / grid.Spacing);
        if (steps > kMaxGeneratorSteps)
        {
            errors.push_back(std::format("{}: radius / spacing is at most {} steps", subject, kMaxGeneratorSteps));
            return GridExtent{};
        }
        grid.Steps = static_cast<int>(std::max(steps, 0.0));
        return grid;
    }

    int GridRowReach(const GridExtent& grid, int row)
    {
        const float radiusSquared = grid.Radius * grid.Radius;
        const float dz = static_cast<float>(row) * grid.Spacing;
        const auto inside = [&](int x) {
            const float dx = static_cast<float>(x) * grid.Spacing;
            return dx * dx + dz * dz <= radiusSquared;
        };
        if (!inside(0))
            return -1;
        // The half-chord in closed form, nudged to agree exactly with `inside`.
        const float chord = std::sqrt(std::max(radiusSquared - dz * dz, 0.0f)) / grid.Spacing;
        int reach = std::min(static_cast<int>(chord), grid.Steps);
        while (reach > 0 && !inside(reach))
            --reach;
        while (reach < grid.Steps && inside(reach + 1))
            ++reach;
        return reach;
    }

    void CheckGridFits(const GridExtent& grid, const CandidatePrepareContext& context, std::string_view subject,
                       std::vector<std::string>& errors)
    {
        std::uint64_t points = 0;
        for (int row = -grid.Steps; row <= grid.Steps; ++row)
        {
            const int reach = GridRowReach(grid, row);
            points += reach >= 0 ? 2u * static_cast<std::uint64_t>(reach) + 1u : 0u;
        }
        if (points > context.GenerationAttempts)
            errors.push_back(std::format("{}: radius {} at spacing {} is {} points, and limits.generation_attempts is {}",
                                         subject, grid.Radius, grid.Spacing, points, context.GenerationAttempts));
    }

    std::optional<std::uint8_t> ReadSlot(const JsonValue& arguments,
                                         std::string_view key,
                                         std::string_view fallback,
                                         const CandidatePrepareContext& context,
                                         std::string_view subject,
                                         std::vector<std::string>& errors)
    {
        const std::string_view name = StringOr(arguments, key, fallback);
        const std::optional<std::uint8_t> slot = context.FindSlot(name);
        if (!slot)
            errors.push_back(std::format("{}: '{}' names no slot this evaluation declares", subject, name));
        return slot;
    }

    DataFieldSchema ReduceField()
    {
        return EnumField("reduce", "Reduce", { "min", "max" }, "min");
    }

    Reduce ReadReduce(const JsonValue& arguments)
    {
        return StringOr(arguments, "reduce", "min") == "max" ? Reduce::Max : Reduce::Min;
    }

    DataFieldSchema TagQueryField(std::string key, std::string displayName)
    {
        DataFieldSchema query = MakeTagQueryNamesField(std::move(key), std::move(displayName));
        query.Children.push_back(EnumField("match", "Match", { "exact", "hierarchical" }, "exact"));
        return query;
    }

    TagQueryNames ReadTagQuery(const JsonValue& arguments, std::string_view key)
    {
        TagQueryNames names;
        const JsonValue* query = arguments.Find(key);
        if (query == nullptr)
            return names;
        GameplayTagQueryNames lists = ReadTagQueryNames(*query);
        names.All = std::move(lists.All);
        names.Any = std::move(lists.Any);
        names.None = std::move(lists.None);
        if (StringOr(*query, "match", "exact") == "hierarchical")
            names.Match = GameplayTagMatchMode::Hierarchical;
        return names;
    }

    bool BindTagQuery(const TagQueryNames& names,
                      const CandidateBindEnvironment& environment,
                      std::string_view subject,
                      std::vector<std::string>& errors,
                      GameplayTagQuery& out)
    {
        if (names.Empty())
            return true;
        if (environment.Tags == nullptr)
        {
            errors.push_back(std::format("{}: no tag registry to resolve tags against", subject));
            return false;
        }
        bool ok = true;
        const auto add = [&](const std::vector<std::string>& list, auto addClause) {
            for (const std::string& name : list)
            {
                const GameplayTagId tag = environment.Tags->FindTag(name);
                if (!tag.IsValid())
                {
                    errors.push_back(std::format("{}: '{}' is not a registered gameplay tag", subject, name));
                    ok = false;
                    continue;
                }
                (out.*addClause)(tag, names.Match);
            }
        };
        add(names.All, &GameplayTagQuery::AddAll);
        add(names.Any, &GameplayTagQuery::AddAny);
        add(names.None, &GameplayTagQuery::AddNone);
        return ok;
    }

    std::vector<DataFieldSchema> ProjectionFields()
    {
        return { BoolField("project", "Project onto navigation", true),
                 FloatField("project_height", "Projection height", 2.0, 0.0),
                 BoolField("keep_unprojected", "Keep unprojected points", false) };
    }

    Projection ReadProjection(const JsonValue& arguments)
    {
        return Projection{ BoolOr(arguments, "project", true), FloatOr(arguments, "project_height", 2.0f),
                           BoolOr(arguments, "keep_unprojected", false) };
    }

    bool AppendSample(CandidateRun& run, const Vec3d& point, const Projection& projection)
    {
        const ZoneNavigation* navigation = run.Navigation();
        if (!projection.Project || navigation == nullptr)
            return run.Append(point);

        const Vec3d extents(0.5f, projection.Height, 0.5f);
        const NavProjectResult projected =
            NavProjectPoint(*navigation, run.NavContext(), run.NavRequest(), point, extents);
        if (projected.Status == NavStatus::Success)
            return run.Append(projected.Location.Position, {}, projected.Location);
        if (projection.KeepUnprojected)
            return run.Append(point);
        run.CountDroppedAtGeneration();
        return !run.Full();
    }

    DataFieldSchema OutsideZoneField()
    {
        return EnumField("outside_zone", "Outside the querier's zone", { "reject", "estimate" }, "reject");
    }

    OutsideZone ReadOutsideZone(const JsonValue& arguments)
    {
        return StringOr(arguments, "outside_zone", "reject") == "estimate" ? OutsideZone::Estimate
                                                                          : OutsideZone::Reject;
    }
}
