#include "log.h"

#include <cstdarg>
#include <cstdio>
#include <ctime>
#include <mutex>

static std::mutex gLogMutex;
static FILE* gLogFile = nullptr;

void LogInit(const std::string& path)
{
    std::lock_guard<std::mutex> lock(gLogMutex);
    if (gLogFile)
        fclose(gLogFile);
    // Keep only the latest run: the file stays small and easy to send.
    gLogFile = fopen(path.c_str(), "w");
}

void Log(const char* fmt, ...)
{
    char buf[2048];
    va_list args;
    va_start(args, fmt);
    vsnprintf(buf, sizeof(buf), fmt, args);
    va_end(args);

    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    char line[2200];
    snprintf(line, sizeof(line), "[%5ld.%03ld] %s\n", (long)ts.tv_sec % 100000, ts.tv_nsec / 1000000, buf);

    std::lock_guard<std::mutex> lock(gLogMutex);
    fputs(line, stdout);
    if (gLogFile)
    {
        fputs(line, gLogFile);
        fflush(gLogFile);
    }
}
