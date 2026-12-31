#pragma once

#include <authored/AuthoredDataRead.h>
#include <core/json/JsonValue.h>

#include <string>
#include <vector>

// A query that answers a number, or a yes or no, and what content gives it: "query" and "arguments" in
// whatever record holds one inline. Docs: docs/gameplay/authored-api.md, "Data types".
struct AuthoredQuestion
{
    std::string Query;
    JsonValue Constants{ JsonValue::Object{} };
};

[[nodiscard]] std::vector<DataFieldSchema> MakeAuthoredQuestionFields();

template<>
struct AuthoredValueTraits<AuthoredQuestion>
{
    static void Describe(DataFieldSchema& field)
    {
        field.Kind = DataFieldKind::Record;
        field.Children = MakeAuthoredQuestionFields();
    }

    // The constants as JSON text: a value holds no members its schema does not name.
    static AuthoredValue Encode(const AuthoredQuestion& question);

    template<typename Reading>
    static bool ReadData(const JsonValue& value, AuthoredQuestion& out, Reading& reading)
    {
        if (const JsonValue* constants = value.Find("arguments"))
            out.Constants = *constants;
        return ReadAuthoredDataMember(value, "query", out.Query, reading);
    }
};
