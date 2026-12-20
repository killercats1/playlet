#pragma once

#include <map>
#include <string>
#include <vector>

#include "sponsorblock.h"
#include "youtube.h"

// Things kept on the console between runs: settings, watch history, resume points.
// Only touched from the UI thread.
namespace library
{
struct Settings
{
    std::map<std::string, sponsorblock::Mode> sponsorModes; // by category id
    bool autoplay = true;
    bool showDislikes = true;
    // 360 = the single-file 360p stream (most reliable), 720 / 1080 = separate HD video + audio
    int quality = 360;
};

Settings& GetSettings();
void SaveSettings();
sponsorblock::Mode ModeFor(const std::string& category);

const std::vector<yt::Video>& History();
void AddToHistory(const yt::Video& v);
void RemoveFromHistory(const std::string& videoId);
void ClearHistory();

// Resume points (seconds), saved when you leave a video part way through
double ResumePoint(const std::string& videoId);
void SetResumePoint(const std::string& videoId, double seconds);

void Load();
} // namespace library
