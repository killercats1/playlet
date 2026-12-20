#pragma once

#include <functional>

// Splits [0, n) across a few persistent worker threads plus the calling thread.
// Used for converting and scaling video frames, which is the hot path on the PS4's CPU.
namespace parallel
{
void Init(int workers);
void For(int n, const std::function<void(int begin, int end)>& fn);
} // namespace parallel
