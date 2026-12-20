#pragma once

#include <functional>

// Background work for network calls. Results come back to the UI thread through Post().
namespace tasks
{
void Init(int workers);
void Run(std::function<void()> work);
void Post(std::function<void()> onUiThread);
bool RunPosted(); // UI thread; true if anything ran
} // namespace tasks
