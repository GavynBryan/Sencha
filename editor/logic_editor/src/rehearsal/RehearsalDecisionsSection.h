#pragma once

#include "rehearsal/RehearsalPropertySource.h"
#include "rehearsal/RehearsedCalls.h"

#include <core/json/JsonValue.h>
#include <core/metadata/DataSchema.h>

#include <optional>
#include <string>
#include <string_view>
#include <vector>

struct AuthoringNames;

// What a person decides for a rehearsed graph: what each query it asks answers, and whether each verb it calls does as
// it is told. What it asked in one run is there to decide before it asks in the next.
class RehearsalDecisionsSection final : public RehearsalPropertySource
{
public:
    using RehearsalPropertySource::RehearsalPropertySource;

    // Takes up what was asked by now, and what the script decides about.
    void Follow();
    void Forget();

    [[nodiscard]] std::vector<PropertyNode> Nodes() const override;
    PropertyEditResult CommitEdit(std::string_view key, std::string_view value) override;
    PropertyEditResult Act(std::string_view key, std::string_view verb, std::string_view choice) override;

private:
    struct Known
    {
        RehearsedCall Call;
        // An answer that is being written and was not given yet; null for none.
        JsonValue Draft = {};
    };
    using CallList = RehearsedCallList<Known>;
    // A row whose answer is written.
    struct Answering
    {
        Known& About;
        RehearsalActKind Kind;
        DataFieldSchema Field;
        // Of the answer's own row.
        std::string_view Part;
    };
    // None for a key of no such row.
    [[nodiscard]] std::optional<Answering> AnsweringAt(std::string_view key, const AuthoringNames& names);

    [[nodiscard]] PropertyNode QuestionRow(std::size_t index, const AuthoringNames& names) const;
    [[nodiscard]] PropertyNode AnswerRow(std::string key, std::string label, const Known& known, RehearsalActKind kind,
                                         const DataFieldSchema& field, const AuthoringNames& names) const;
    // What is being written, else what was decided, else what such an answer starts at; null when nothing can be one.
    [[nodiscard]] JsonValue WrittenAnswer(const Known& known, RehearsalActKind kind, const DataFieldSchema& field,
                                          const AuthoringNames& names) const;
    [[nodiscard]] PropertyNode VerbRow(std::size_t index, const AuthoringNames& names) const;
    PropertyEditResult DecideAhead(CallList& list, std::string_view name);
    PropertyEditResult AnswerOrLeaveOpen(std::string_view key, std::string_view verb);
    PropertyEditResult RefuseOrAccept(const RehearsedCall& call, std::string_view verb, std::string_view reason);

    CallList Questions;
    CallList Verbs;
};
