#pragma once

#include <assets/runtime/RuntimeAssets.h>
#include <core/assets/AssetRegistry.h>
#include <core/logging/LoggingProvider.h>
#include <gtest/gtest.h>
#include <ui/UiDiagnostic.h>
#include <ui/UiService.h>
#include <world/serialization/ComponentSerializerRegistry.h>

#include <memory>
#include <string>
#include <vector>

// A UI service with no window, over the engine's content as this tree holds it and any other
// roots: the sources, and the artifacts committed beside them.
class ShippedUiContent
{
public:
    explicit ShippedUiContent(const std::vector<std::string>& moreRoots = {})
        : Mounted(Logging, Serializers, RuntimeAssets::ReferenceOnly{})
    {
        Mount(std::string(SENCHA_REPO_ROOT) + "/engine/assets");
        for (const std::string& root : moreRoots)
            Mount(root);
        Ui = std::make_unique<UiService>(Logging, Mounted.Assets, Mounted.UiPackages, Mounted.Fonts, nullptr, nullptr);
    }
    ~ShippedUiContent() { Ui->Shutdown(); }

    UiService& Service() { return *Ui; }
    RuntimeAssets& Assets() { return Mounted; }

private:
    void Mount(const std::string& root)
    {
        ScanAssetsDirectory(root, Mounted.Registry, Mounted.Assets.Kinds());
        ScanAssetsDirectory(root + "/.cooked", Mounted.Registry, Mounted.Assets.Kinds());
        RegisterCookedAssets(root, Mounted.Registry);
    }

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
