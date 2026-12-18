#include <app/Application.h>
#include <platform/UserPaths.h>

#include "app/KyusuApp.h"
#include "project/ProjectArgs.h"

int main(int argc, char** argv)
{
    Application app(argc, argv);
    app.Configure([](EngineConfig& config) {
        config.App.Name = "Kyusu";
        config.Debug.LogRoot = (UserDataDirectory() / "sencha").string();
    });
    return app.Run<KyusuApp>(ResolveProjectPath(argc, argv));
}
