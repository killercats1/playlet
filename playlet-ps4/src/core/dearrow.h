#pragma once

#include <string>
#include <vector>

#include "youtube.h"

// DeArrow (the "Community titles" setting, off by default): titles the DeArrow community
// wrote in place of clickbait ones, from sponsor.ajay.app, as in the Roku app's DeArrow.bs.
// Community thumbnails are WebP images, which this app can't decode, so only titles change.
namespace dearrow
{
// Blocking (call on a worker thread): looks up every video at once and swaps in the titles.
void Apply(std::vector<yt::Video>& videos);
// The community title for one video's branding JSON, or "" (exposed for tests)
std::string TitleFromBranding(const std::string& json);
} // namespace dearrow
