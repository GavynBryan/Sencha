#pragma once

#include <anatomy/AnatomyData.h>

#include <functional>
#include <string>

class AnatomySubject;
class AnatomyWriting;
class AnimationPreviewWorkspace;
class DataDocument;
class ProjectFileSteps;

// Changes to the open rig's anatomy, each one undo step. One is open at a time: begun, previewed as often as it
// moves, then kept or put back. The first part a rig is given makes the asset, beside the rig, and names it there.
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
    void Commit(const AnatomyData& after);
    void Cancel();

    // A whole change as one step, the first of all of them included.
    void Step(const AnatomyData& after);
    // What a body's values do not hold: names and the weight. False changes nothing.
    bool Write(const std::function<bool(AnatomyWriting&)>& change);

    [[nodiscard]] const std::string& Error() const { return Error_; }

private:
    [[nodiscard]] bool Open();
    // Null once something else has ended the edit.
    [[nodiscard]] DataDocument* EditedDocument() const;
    // The document as it was before the open edit, and then changed to `after`.
    void Put(const AnatomyData& after);
    void Make(const AnatomyData& body);

    AnimationPreviewWorkspace& Workspace;
    AnatomySubject& Subject;
    ProjectFileSteps* Files;
    // What the open edit began on, by its path: it may close mid-edit, or the rig come to name another.
    std::string Edited;
    AnatomyData Before_;
    std::string Error_;
};
