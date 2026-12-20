#include "parallel.h"

#include <condition_variable>
#include <mutex>
#include <thread>
#include <vector>

namespace parallel
{
namespace
{
std::mutex gMutex;
std::condition_variable gWork;
std::condition_variable gDone;
std::vector<std::thread> gThreads;
const std::function<void(int, int)>* gFn = nullptr;
int gN = 0;
int gParts = 1;
int gNextPart = 0;
int gPending = 0;
uint64_t gGeneration = 0;

void RunParts()
{
    while (true)
    {
        int part;
        {
            std::lock_guard<std::mutex> lock(gMutex);
            if (gNextPart >= gParts)
                return;
            part = gNextPart++;
        }
        int begin = (int)((int64_t)gN * part / gParts);
        int end = (int)((int64_t)gN * (part + 1) / gParts);
        if (end > begin)
            (*gFn)(begin, end);
        std::lock_guard<std::mutex> lock(gMutex);
        if (--gPending == 0)
            gDone.notify_all();
    }
}

void Worker()
{
    uint64_t seen = 0;
    while (true)
    {
        {
            std::unique_lock<std::mutex> lock(gMutex);
            gWork.wait(lock, [&] { return gGeneration != seen; });
            seen = gGeneration;
        }
        RunParts();
    }
}
} // namespace

void Init(int workers)
{
    for (int i = 0; i < workers; i++)
    {
        gThreads.emplace_back(Worker);
        gThreads.back().detach();
    }
}

void For(int n, const std::function<void(int, int)>& fn)
{
    if (gThreads.empty() || n < 64)
    {
        fn(0, n);
        return;
    }
    {
        std::lock_guard<std::mutex> lock(gMutex);
        gFn = &fn;
        gN = n;
        gParts = (int)gThreads.size() * 2 + 2;
        gNextPart = 0;
        gPending = gParts;
        gGeneration++;
    }
    gWork.notify_all();
    RunParts();
    std::unique_lock<std::mutex> lock(gMutex);
    gDone.wait(lock, [] { return gPending == 0; });
    gFn = nullptr;
}
} // namespace parallel
