#include "document/DocumentSerialization.h"
#include "document/EditorDocument.h"
#include "document/commands/ValueCommand.h"

#include <core/logging/LoggingProvider.h>

#include <gtest/gtest.h>

#include <filesystem>
#include <memory>

namespace
{
PresentationSettingsLayer Bloom(float intensity)
{
    PresentationSettingsLayer layer;
    layer.Bloom.Enabled = true;
    layer.Bloom.Intensity = intensity;
    return layer;
}
} // namespace

TEST(ScenePresentationEdit, IsUndoableAndSurvivesASave)
{
    RegisterDocumentSerializers();
    const std::filesystem::path path = std::filesystem::temp_directory_path() / "scene_presentation_edit.sscene";
    LoggingProvider logging;
    EditorDocument doc(logging);
    ASSERT_TRUE(doc.SaveAs(path.generic_string()));
    ASSERT_FALSE(doc.IsDirty());

    const std::unique_ptr<ICommand> edit = MakeSetPresentationCommand(doc.GetPresentation(), Bloom(0.8f), doc);
    edit->Execute();
    EXPECT_TRUE(doc.IsDirty());
    EXPECT_EQ(doc.GetPresentation(), Bloom(0.8f));
    edit->Undo();
    EXPECT_TRUE(doc.GetPresentation().IsEmpty());
    edit->Execute();
    ASSERT_TRUE(doc.Save());

    EditorDocument reloaded(logging);
    ASSERT_TRUE(reloaded.Load(path.generic_string()));
    EXPECT_EQ(reloaded.GetPresentation(), Bloom(0.8f));
}
