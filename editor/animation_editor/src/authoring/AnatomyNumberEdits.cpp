#include "authoring/AnatomyNumberEdits.h"

#include "authoring/AnatomyAuthoring.h"

PropertyEditResult PreviewAnatomyNumber(AnatomyAuthoring& body, const AnatomyNumberChange& change)
{
    const std::optional<std::size_t> part = body.PickedPart();
    if (!part || !body.Editing.IsOpen())
        return PropertyEditResult::Gone;
    const std::optional<AnatomyPartChange> changed = change(body.Editing.Before().Parts[*part]);
    if (!changed)
        return PropertyEditResult::Refused;
    body.PreviewPart(*part, *changed);
    return PropertyEditResult::Applied;
}

PropertyEditResult CommitAnatomyNumber(AnatomyAuthoring& body, const AnatomyNumberChange& change)
{
    const std::optional<std::size_t> part = body.PickedPart();
    if (!part || !body.Editing.IsOpen())
        return PropertyEditResult::Gone;
    const std::optional<AnatomyPartChange> changed = change(body.Editing.Before().Parts[*part]);
    if (!changed)
    {
        body.Editing.Cancel();
        return PropertyEditResult::Refused;
    }
    body.CommitPart(*part, *changed);
    return PropertyEditResult::Applied;
}
