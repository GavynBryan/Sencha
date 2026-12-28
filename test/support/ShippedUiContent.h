#pragma once

#include <assets/runtime/ContentMount.h>
#include <assets/runtime/EngineContentRoot.h>
#include <assets/runtime/RuntimeAssets.h>
#include <core/assets/AssetRegistry.h>
#include <core/logging/LoggingProvider.h>
#include <gtest/gtest.h>
#include <ui/UiDiagnostic.h>
#include <ui/UiService.h>
#include <world/serialization/ComponentSerializerRegistry.h>

#include <filesystem>
#include <memory>
#include <vector>

// A UI service with no window, over the engine's content as it ships and any other roots.
class ShippedUiContent
{
public:
    explicit ShippedUiContent(const std::vector<std::filesystem::path>& moreRoots = {})
        : Mounted(Logging, Serializers, RuntimeAssets::ReferenceOnly{})
    {
        EXPECT_EQ(MountContentRoot(EngineContentRoot(), Mounted).Error, "");
        for (const std::filesystem::path& root : moreRoots)
            EXPECT_EQ(MountContentRoot(root, Mounted).Error, "");
        Ui = std::make_unique<UiService>(Logging, Mounted.Assets, Mounted.UiPackages, Mounted.Fonts, nullptr, nullptr);
    }
    ~ShippedUiContent() { Ui->Shutdown(); }

    UiService& Service() { return *Ui; }
    RuntimeAssets& Assets() { return Mounted; }

private:
    LoggingProvider Logging;
    ComponentSerializerRegistry Serializers;
    RuntimeAssets Mounted;
    std::unique_ptr<UiService> Ui;
};

// A document naming something its model does not publish is refused by nothing: that part of
// it renders blank.
inline void ExpectEveryExpressionResolved(UiService& ui)
{
    for (const UiDiagnostic& entry : ui.DrainDiagnostics())
    {
        const bool unresolved = entry.Kind == UiDiagnosticKind::BindingMissing
                             || entry.Kind == UiDiagnosticKind::MemberMissing
                             || entry.Kind == UiDiagnosticKind::EventCallbackMissing;
        EXPECT_FALSE(unresolved) << "'" << entry.Variable.value_or("?") << "': " << entry.Message;
    }
}
