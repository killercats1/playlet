#include "../../core/net.h"

#include <arpa/inet.h>
#include <ifaddrs.h>
#include <netinet/in.h>
#include <poll.h>
#include <sys/socket.h>
#include <unistd.h>

namespace net
{
std::string LocalIp()
{
    std::string found;
    ifaddrs* list = nullptr;
    if (getifaddrs(&list) != 0)
        return "";
    for (ifaddrs* a = list; a; a = a->ifa_next)
    {
        if (!a->ifa_addr || a->ifa_addr->sa_family != AF_INET)
            continue;
        char buf[INET_ADDRSTRLEN];
        inet_ntop(AF_INET, &((sockaddr_in*)a->ifa_addr)->sin_addr, buf, sizeof(buf));
        if (std::string(buf) != "127.0.0.1")
        {
            found = buf;
            break;
        }
    }
    freeifaddrs(list);
    return found;
}

int Listen(int port)
{
    int s = socket(AF_INET, SOCK_STREAM, 0);
    if (s < 0)
        return -1;
    int one = 1;
    setsockopt(s, SOL_SOCKET, SO_REUSEADDR, &one, sizeof(one));
    sockaddr_in addr{};
    addr.sin_family = AF_INET;
    addr.sin_port = htons((uint16_t)port);
    addr.sin_addr.s_addr = htonl(INADDR_ANY);
    if (bind(s, (sockaddr*)&addr, sizeof(addr)) != 0 || listen(s, 8) != 0)
    {
        close(s);
        return -1;
    }
    return s;
}

int Accept(int listener)
{
    return accept(listener, nullptr, nullptr);
}

int Recv(int s, char* buf, int len, int timeoutMs)
{
    pollfd p{s, POLLIN, 0};
    if (poll(&p, 1, timeoutMs) <= 0)
        return -1;
    return (int)recv(s, buf, len, 0);
}

bool SendAll(int s, const std::string& data)
{
    size_t sent = 0;
    while (sent < data.size())
    {
        ssize_t n = send(s, data.data() + sent, data.size() - sent, MSG_NOSIGNAL);
        if (n <= 0)
            return false;
        sent += (size_t)n;
    }
    return true;
}

void Close(int s)
{
    if (s >= 0)
        close(s);
}
} // namespace net
