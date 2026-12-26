// Values a definition declares and leaves to whoever uses it.

#include <authored/AuthoredDataRead.h>
#include <authored/AuthoredParameters.h>
#include <core/json/JsonParser.h>
#include <core/json/JsonStringify.h>

#include <gtest/gtest.h>

#include <string>
#include <string_view>
#include <vector>

namespace
{
    template<typename Record>
    std::vector<Record> Read(std::string_view json, std::string& error)
    {
        std::vector<Record> records;
        (void)CheckAndReadAuthoredData(*JsonParse(json), records, error, "$.parameters");
        return records;
    }

    const std::vector<AuthoredParameter> kDeclared{
        { .Key = "radius", .Default = 4.0 },
        { .Key = "school", .Type = AuthoredParameterType::String, .DefaultText = "frost" },
    };

    std::string Filled(std::string_view json, const std::vector<AuthoredParameterValue>& given, std::string& errors)
    {
        AuthoredParameterFill fill;
        std::vector<std::string> problems;
        (void)FillAuthoredParameters(*JsonParse(json), kDeclared, given, fill, problems);
        errors.clear();
        for (const std::string& problem : problems)
            errors += problem + "\n";
        return JsonStringify(fill.Document);
    }

    std::string Same(std::string_view json) { return JsonStringify(*JsonParse(json)); }
}

TEST(AuthoredParameters, ADeclarationIsRefusedWithWhereAndWhy)
{
    struct Case
    {
        std::string_view Json;
        std::string_view Error;
    };
    for (const Case& refused : {
             Case{ R"([ { "default": 2 } ])", "$.parameters[0].key: required field is missing" },
             Case{ R"([ { "key": "a" }, { "key": "a" } ])", "$.parameters[1].key: key 'a' is already used by element 0" },
             Case{ R"([ { "key": "a", "type": "string", "default": 2 } ])", "$.parameters[0]: a string's or tag's default" },
             Case{ R"([ { "key": "a", "default_text": "x" } ])", "$.parameters[0]: a number's default is 'default'" },
             Case{ R"([ { "key": "a", "typ": "tag" } ])", "$.parameters[0].typ: unknown field" },
             Case{ R"([ { "key": "a", "min": 3, "max": 2, "default": 3 } ])", "$.parameters[0]: 'min' exceeds 'max'" },
             Case{ R"([ { "key": "a", "min": 1 } ])", "$.parameters[0]: its default is 0, below its least of 1" },
             Case{ R"([ { "key": "a", "type": "tag", "max": 2 } ])", "$.parameters[0]: only a number has 'min', 'max'" },
             Case{ R"([ { "key": "a", "default": 1, "min": 0.5, "whole": true } ])", "$.parameters[0]: a whole number's 'min'" },
             Case{ R"([ { "key": "a", "default": 1.5, "whole": true } ])", "$.parameters[0]: its default is 1.5, not a whole" },
             Case{ R"([ { "key": "a", "type": "string", "units": "s" } ])", "$.parameters[0]: only a number has" },
         })
    {
        std::string error;
        (void)Read<AuthoredParameter>(refused.Json, error);
        EXPECT_NE(error.find(refused.Error), std::string::npos) << refused.Json << " gave: " << error;
    }
}

TEST(AuthoredParameters, AGivenValueIsANumberOrTextAndNeverBothOrNeither)
{
    std::string error;
    EXPECT_EQ(Read<AuthoredParameterValue>(R"([ { "key": "a", "value": 3 }, { "key": "b", "text": "x" } ])", error),
              (std::vector<AuthoredParameterValue>{ { .Key = "a", .Value = 3.0 }, { .Key = "b", .Text = "x" } }));
    EXPECT_EQ(error, "");
    for (const std::string_view refused : { R"([ { "key": "a" } ])", R"([ { "key": "a", "value": 3, "text": "x" } ])" })
    {
        (void)Read<AuthoredParameterValue>(refused, error);
        EXPECT_NE(error.find("$.parameters[0]: a parameter is given a number"), std::string::npos) << error;
    }
}

TEST(AuthoredParameters, ADocumentTakesWhatWasGivenAndTheDefaultOfTheRest)
{
    constexpr std::string_view kDocument =
        R"({ "steps": [ { "radius": { "param": "radius" }, "keep": 1 } ], "school": { "param": "school" } })";
    std::string errors;
    EXPECT_EQ(Filled(kDocument, {}, errors), Same(R"({ "steps": [ { "radius": 4, "keep": 1 } ], "school": "frost" })"));
    EXPECT_EQ(Filled(kDocument, { { .Key = "radius", .Value = 9.0 }, { .Key = "school", .Text = "fire" } }, errors),
              Same(R"({ "steps": [ { "radius": 9, "keep": 1 } ], "school": "fire" })"));
    EXPECT_EQ(errors, "");
}

TEST(AuthoredParameters, WhatCannotBeFilledIsAllReported)
{
    std::string errors;
    (void)Filled(R"({ "at": [ { "param": "raduis" } ] })",
                 { { .Key = "range", .Value = 1.0 }, { .Key = "radius", .Text = "far" }, { .Key = "school", .Value = 2.0 } },
                 errors);
    EXPECT_EQ(errors, "parameter 'range' is not declared\n"
                      "parameter 'radius' is a number, not text\n"
                      "parameter 'school' is text, not a number\n"
                      "$.at[0]: no parameter 'raduis' is declared\n");
}

// A user in C++ is not read from a file, which would have refused these.
TEST(AuthoredParameters, AValueAtALimitIsTakenAndOnePastItIsNot)
{
    const std::vector<AuthoredParameter> declared{ { .Key = "turn", .Default = 90.0, .Min = 0.0, .Max = 180.0 },
                                                   { .Key = "least", .Min = 0.0 },
                                                   { .Key = "count", .Default = 2.0, .Whole = true } };
    EXPECT_EQ(AuthoredParameterProblem(declared, { .Key = "turn", .Value = 0.0 }), "");
    EXPECT_EQ(AuthoredParameterProblem(declared, { .Key = "turn", .Value = 180.0 }), "");
    EXPECT_EQ(AuthoredParameterProblem(declared, { .Key = "turn", .Value = 181.0 }), "is 181, above its most of 180");
    EXPECT_EQ(AuthoredParameterProblem(declared, { .Key = "turn", .Value = -1.0 }), "is -1, below its least of 0");
    EXPECT_EQ(AuthoredParameterProblem(declared, { .Key = "least", .Value = 1e9 }), "");
    EXPECT_EQ(AuthoredParameterProblem(declared, { .Key = "count", .Value = 3.0 }), "");
    EXPECT_EQ(AuthoredParameterProblem(declared, { .Key = "count", .Value = 3.5 }), "is 3.5, not a whole number");
}

TEST(AuthoredParameters, AValueGivenAsBothOrNeitherCannotSetAParameter)
{
    constexpr std::string_view kWhy = "is given both a number and text, or neither";
    for (const char* key : { "radius", "school" })
    {
        EXPECT_EQ(AuthoredParameterProblem(kDeclared, { .Key = key }), kWhy) << key;
        EXPECT_EQ(AuthoredParameterProblem(kDeclared, { .Key = key, .Value = 1.0, .Text = "x" }), kWhy) << key;
    }
}

TEST(AuthoredParameters, AnErrorAboutAPlaceNamesTheParametersSetAtItOrBelow)
{
    const std::vector<AuthoredParameterUse> uses{ { "$.a[1].min", "low" }, { "$.a[1].max", "high" }, { "$.a[1].x", "low" },
                                                  { "$.a[10].min", "other" } };
    EXPECT_EQ(AuthoredParametersSettingText(uses, "$.a[1]"), " (set by 'low', 'high')");
    EXPECT_EQ(AuthoredParametersSettingText(uses, "$.a[1].max"), " (set by 'high')");
    EXPECT_EQ(AuthoredParametersSettingText(uses, "$.b"), "");
}
