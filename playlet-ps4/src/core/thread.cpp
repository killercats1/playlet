#include "thread.h"

#include "log.h"

namespace sys
{
namespace
{
void* Entry(void* arg)
{
    std::function<void()>* fn = (std::function<void()>*)arg;
    (*fn)();
    delete fn;
    return nullptr;
}

bool Create(pthread_t* out, std::function<void()> fn, size_t stackBytes, bool detached)
{
    pthread_attr_t attr;
    pthread_attr_init(&attr);
    pthread_attr_setstacksize(&attr, stackBytes);
    if (detached)
        pthread_attr_setdetachstate(&attr, PTHREAD_CREATE_DETACHED);
    std::function<void()>* heapFn = new std::function<void()>(std::move(fn));
    int rc = pthread_create(out, &attr, Entry, heapFn);
    pthread_attr_destroy(&attr);
    if (rc != 0)
    {
        Log("thread: pthread_create failed %d", rc);
        delete heapFn;
        return false;
    }
    return true;
}
} // namespace

bool Thread::Start(std::function<void()> fn, size_t stackBytes)
{
    Join();
    started_ = Create(&thread_, std::move(fn), stackBytes, false);
    return started_;
}

void Thread::Join()
{
    if (started_)
    {
        pthread_join(thread_, nullptr);
        started_ = false;
    }
}

bool Spawn(std::function<void()> fn, size_t stackBytes)
{
    pthread_t t;
    return Create(&t, std::move(fn), stackBytes, true);
}
} // namespace sys
