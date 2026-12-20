#pragma once

#include <functional>
#include <pthread.h>

// Threads with an explicit 1 MB stack. std::thread can't choose the stack size, and the
// PS4's default thread stack is too small for network buffers and JSON parsing.
namespace sys
{
class Thread
{
public:
    Thread() = default;
    Thread(const Thread&) = delete;
    Thread& operator=(const Thread&) = delete;
    ~Thread() { Join(); }

    bool Start(std::function<void()> fn, size_t stackBytes = 1024 * 1024);
    void Join();
    bool Running() const { return started_; }

private:
    pthread_t thread_{};
    bool started_ = false;
};

// Starts a thread that is never joined.
bool Spawn(std::function<void()> fn, size_t stackBytes = 1024 * 1024);
} // namespace sys
