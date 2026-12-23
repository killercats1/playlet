#pragma once

#include <cstdint>
#include <string>
#include <vector>

#include "../core/youtube.h"

class App;

// Phone remote: a small web page served from the console on the local network. Scanning
// the QR code (Settings > Phone remote) opens it on a phone: search, play or queue videos,
// paste a YouTube link, and use the controller buttons from there.
// The address carries a random key, so only someone who saw the QR code can use it.
namespace remote
{
void Start(App* app); // idempotent; runs until the app exits
bool Running();
std::string Url();    // "http://192.168.0.12:8090/?k=..." or "" when not running
std::string Error();  // why it isn't running

// What the page shows; set from the UI thread
void SetNowPlaying(const yt::Video& v, int64_t positionMs, int64_t lengthMs, bool playing);
void ClearNowPlaying();
void SetQueue(const std::vector<yt::Video>& queue);

// Exposed for tests: the response to one request ("GET /api/state?k=..." etc.)
std::string Handle(const std::string& method, const std::string& target);
std::string VideoIdFrom(const std::string& text); // a video id from an id or a YouTube link
} // namespace remote
