#pragma once

#include <anatomy/AnatomyData.h>
#include <core/json/JsonValue.h>

#include <functional>
#include <string>

class AnatomySubject;
class AnatomyWriting;
class AnimationPreviewWorkspace;
class DataDocument;
class ProjectFileSteps;

// Changes to the open rig's anatomy, each one undo step. One is open at a time: begun, previewed as often as it
// moves, then kept or put back. The first part a rig is given makes the asset, beside the rig, and names it there.
// A change that WhyRefused has something against is not made, whichever way it was asked for, and Error says why.
class AnatomyEditing
{
public:
    // `files` makes the file part of the step; null leaves a file an undone first part made where it is.
    AnatomyEditing(AnimationPreviewWorkspace& workspace, AnatomySubject& subject, ProjectFileSteps* files);

    // False where there is nothing to edit. Holds the pose still, so what is dragged stays under the pointer.
    [[nodiscard]] bool Begin();
    // False once something else has ended the edit.
    [[nodiscard]] bool IsOpen() const;
    // The body as Begin found it.
    [[nodiscard]] const AnatomyData& Before() const { return Before_; }
    void Preview(const AnatomyData& after);
    // Ends the edit on the document it began on, as Cancel does where the change is not made.
    bool Commit(const AnatomyData& after);
    void Cancel();

    // A whole change as one step, the first of all of them included. False where it is not made.
    bool Step(const AnatomyData& after);
    // What a body's values do not hold: names and the weight. False changes nothing.
    bool Write(const std::function<bool(AnatomyWriting&)>& change);

    // Why the last change was not made; empty where it was.
    [[nodiscard]] const std::string& Error() const { return Error_; }
    void ForgetError() { Error_.clear(); }

private:
    [[nodiscard]] bool Open();
    // Null once something else has ended the edit.
    [[nodiscard]] DataDocument* EditedDocument() const;
    // The document as it was before the open edit.
    [[nodiscard]] AnatomyWriting WritingFromBefore();
    // Shows it as the edit's document, or that as it was before the edit where it is refused.
    bool Put(JsonValue root);
    bool Put(const AnatomyData& after);
    void KeepWhatIsPut();
    bool Make(const AnatomyData& body);

    AnimationPreviewWorkspace& Workspace;
    AnatomySubject& Subject;
    ProjectFileSteps* Files;
    // What the open edit began on, by its path: it may close mid-edit, or the rig come to name another.
    std::string Edited;
    AnatomyData Before_;
    std::string Error_;
};
