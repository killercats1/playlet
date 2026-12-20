#include "tasks.h"

#include <condition_variable>
#include <deque>
#include <mutex>
#include <thread>
#include <vector>

namespace tasks
{
static std::mutex gMutex;
static std::condition_variable gCv;
static std::deque<std::function<void()>> gWork;
static std::mutex gPostMutex;
static std::vector<std::function<void()>> gPosted;

static void Worker()
{
    while (true)
    {
        std::function<void()> job;
        {
            std::unique_lock<std::mutex> lock(gMutex);
            gCv.wait(lock, [] { return !gWork.empty(); });
            job = std::move(gWork.front());
            gWork.pop_front();
        }
        job();
    }
}

void Init(int workers)
{
    for (int i = 0; i < workers; i++)
        std::thread(Worker).detach();
}

void Run(std::function<void()> work)
{
    {
        std::lock_guard<std::mutex> lock(gMutex);
        gWork.push_back(std::move(work));
    }
    gCv.notify_one();
}

void Post(std::function<void()> fn)
{
    std::lock_guard<std::mutex> lock(gPostMutex);
    gPosted.push_back(std::move(fn));
}

bool RunPosted()
{
    std::vector<std::function<void()>> batch;
    {
        std::lock_guard<std::mutex> lock(gPostMutex);
        batch.swap(gPosted);
    }
    for (auto& fn : batch)
        fn();
    return !batch.empty();
}
} // namespace tasks
