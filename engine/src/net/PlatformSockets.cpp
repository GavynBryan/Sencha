#include <net/PlatformSockets.h>

#if defined(_WIN32)
#include <winsock2.h>
#endif

bool PlatformSocketsReady()
{
#if defined(_WIN32)
    static const bool started = [] {
        WSADATA data;
        return ::WSAStartup(MAKEWORD(2, 2), &data) == 0;
    }();
    return started;
#else
    return true;
#endif
}
