#pragma once

#include <string>
#include <vector>

// Our own SponsorBlock client (crowd-sourced skip segments from sponsor.ajay.app).
// Lookups use the first 4 characters of the video id's SHA-256, so the server never
// learns which video is being watched.
namespace sponsorblock
{
enum class Mode
{
    Off,
    Ask,  // show "Skip?" prompt
    Auto, // skip right away, with a notice
};

struct Category
{
    const char* id;    // API name
    const char* label; // shown in the UI
    unsigned color;    // 0xAARRGGBB on the progress bar
    Mode defaultMode;
};

const std::vector<Category>& Categories();
const Category* FindCategory(const std::string& id);

struct Segment
{
    double start = 0;
    double end = 0;
    std::string category;
    std::string actionType; // skip, mute, poi (highlight), full
    std::string uuid;
};

// Blocking; call from a worker thread. Empty list if there are none or on error.
std::vector<Segment> Fetch(const std::string& videoId);
} // namespace sponsorblock
