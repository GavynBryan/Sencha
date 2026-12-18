#ifdef TEST_LOGGING_MODULE_PATH

#include "CapturedLog.h"

#include <core/logging/LoggingProvider.h>

#include <gtest/gtest.h>

#include <dlfcn.h>

// A logger made by a module must not point into it: the module is unmapped while
// the provider lives on.
TEST(LoggingModuleUnload, TheLoggersAModuleMadeWorkAfterItIsGone)
{
    LoggingProvider logging;
    const CapturedLog& sink = logging.AddSink<CapturedLog>();

    void* module = dlopen(TEST_LOGGING_MODULE_PATH, RTLD_NOW | RTLD_LOCAL);
    ASSERT_NE(module, nullptr) << dlerror();
    reinterpret_cast<void (*)(LoggingProvider&)>(dlsym(module, "LogFromModule"))(logging);
    dlclose(module);
    ASSERT_EQ(dlopen(TEST_LOGGING_MODULE_PATH, RTLD_NOW | RTLD_NOLOAD), nullptr)
        << "the module stayed mapped, so this proves nothing";

    logging.GetLogger("LoggedByAnUnloadedModule").Info("after it");
    EXPECT_EQ(sink.From("LoggedByAnUnloadedModule").size(), 2u);
}

#endif
