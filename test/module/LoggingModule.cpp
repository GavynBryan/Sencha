// Logs under a category only this module names, then is unloaded.

#include <core/logging/LoggingProvider.h>

struct LoggedByAnUnloadedModule;

extern "C" __attribute__((visibility("default"))) void LogFromModule(LoggingProvider& logging)
{
    logging.GetLogger<LoggedByAnUnloadedModule>().Info("from the module");
}
