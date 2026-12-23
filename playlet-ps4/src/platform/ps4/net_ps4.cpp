// The phone remote's TCP server on the console, with libSceNet (BSD-style sockets) and
// libSceNetCtl for the console's IP address.
#include "../../core/net.h"

#include <cstring>

#include "../../core/log.h"
#include "sce.h"

namespace net
{
namespace
{
bool gCtlReady = false;
}

std::string LocalIp()
{
    if (!gCtlReady)
    {
        int r = sceNetCtlInit();
        if (r < 0 && r != (int)0x80412102) // already initialised is fine
        {
            Log("net: sceNetCtlInit failed 0x%08X", r);
            return "";
        }
        gCtlReady = true;
    }
    // SceNetCtlInfo is a union; the address is a NUL-terminated string at its start
    alignas(8) char info[512];
    memset(info, 0, sizeof(info));
    int r = sceNetCtlGetInfo(SCE_NET_CTL_INFO_IP_ADDRESS, info);
    if (r < 0)
    {
        Log("net: sceNetCtlGetInfo failed 0x%08X", r);
        return "";
    }
    info[15] = '\0';
    return info;
}

int Listen(int port)
{
    int s = sceNetSocket("playlet-remote", SCE_NET_AF_INET, SCE_NET_SOCK_STREAM, 0);
    if (s < 0)
    {
        Log("net: sceNetSocket failed 0x%08X", s);
        return -1;
    }
    int one = 1;
    sceNetSetsockopt(s, SCE_NET_SOL_SOCKET, SCE_NET_SO_REUSEADDR, &one, sizeof(one));
    SceNetSockaddrIn addr;
    memset(&addr, 0, sizeof(addr));
    addr.sin_len = sizeof(addr);
    addr.sin_family = SCE_NET_AF_INET;
    addr.sin_port = sceNetHtons((uint16_t)port);
    addr.sin_addr = 0; // any
    int r = sceNetBind(s, (SceNetSockaddr*)&addr, sizeof(addr));
    if (r >= 0)
        r = sceNetListen(s, 8);
    if (r < 0)
    {
        Log("net: bind/listen on %d failed 0x%08X", port, r);
        sceNetSocketClose(s);
        return -1;
    }
    return s;
}

int Accept(int listener)
{
    int s = sceNetAccept(listener, nullptr, nullptr);
    return s < 0 ? -1 : s;
}

int Recv(int s, char* buf, int len, int timeoutMs)
{
    int usec = timeoutMs * 1000;
    sceNetSetsockopt(s, SCE_NET_SOL_SOCKET, SCE_NET_SO_RCVTIMEO, &usec, sizeof(usec));
    int n = sceNetRecv(s, buf, (size_t)len, 0);
    return n < 0 ? -1 : n;
}

bool SendAll(int s, const std::string& data)
{
    size_t sent = 0;
    while (sent < data.size())
    {
        int n = sceNetSend(s, data.data() + sent, data.size() - sent, 0);
        if (n <= 0)
            return false;
        sent += (size_t)n;
    }
    return true;
}

void Close(int s)
{
    if (s >= 0)
        sceNetSocketClose(s);
}
} // namespace net
