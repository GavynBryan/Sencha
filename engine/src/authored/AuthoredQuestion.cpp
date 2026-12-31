#include <authored/AuthoredQuestion.h>

#include <authored/AuthoredQueryRegistry.h>
#include <core/json/JsonStringify.h>

#include <utility>

std::vector<DataFieldSchema> MakeAuthoredQuestionFields()
{
    DataFieldSchema query = MakeDataField(DataFieldKind::String, "query", "Query",
                                          "What is asked: an authored query that answers a number or a yes or no.");
    query.Reference.NamedIn = kMeasurableQueryNames;
    DataFieldSchema constants = MakeOptionalDataField(DataFieldKind::Record, "arguments", "Arguments");
    constants.OpenMembers = true;
    return { std::move(query), std::move(constants) };
}

AuthoredValue AuthoredValueTraits<AuthoredQuestion>::Encode(const AuthoredQuestion& question)
{
    return AuthoredValue::Record({ AuthoredValue::String(question.Query),
                                   AuthoredValue::String(JsonStringify(question.Constants)) });
}
