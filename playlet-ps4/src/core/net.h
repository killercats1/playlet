#pragma once

#include <string>

// A minimal TCP server API for the phone remote (app/remote.h).
// Implemented per platform: net_linux.cpp (POSIX sockets), net_ps4.cpp (libSceNet).
namespace net
{
std::string LocalIp();   // this machine's address on the local network, "" if unknown
int Listen(int port);    // a listening socket, or -1
int Accept(int listener); // blocks; the connection, or -1
// Reads what's there (waits at most timeoutMs); bytes read, 0 at end, -1 on error/timeout
int Recv(int s, char* buf, int len, int timeoutMs);
bool SendAll(int s, const std::string& data);
void Close(int s);
} // namespace net
