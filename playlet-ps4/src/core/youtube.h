#pragma once

#include <cstdint>
#include <string>
#include <vector>

#include "json.h"

namespace yt
{
struct Video
{
    std::string id;
    std::string title;
    std::string author;
    std::string channelId;
    std::string duration;  // "12:34", empty for live
    std::string meta;      // "1.2M views • 3 days ago"
    bool live = false;

    json::Value ToJson() const;
    static Video FromJson(const json::Value& v);
};

struct Page
{
    std::vector<Video> videos;
    std::string continuation;
    std::string error;
};

struct Format
{
    int itag = 0;
    std::string url;
    std::string mimeType;
    std::string quality; // "360p"
    int width = 0;
    int height = 0;
    int fps = 0;
    int64_t bitrate = 0;
    int64_t contentLength = 0;
    bool hasVideo = false;
    bool hasAudio = false;
};

struct Stream
{
    std::string error;
    std::string videoId;
    std::string title;
    std::string author;
    std::string channelId;
    int lengthSeconds = 0;
    bool live = false;
    std::vector<Format> muxed;    // audio+video in one file (itag 18)
    std::vector<Format> adaptive; // separate audio / video (H.264 + AAC only)
    std::string hlsUrl;
    bool poToken = false; // links carry a proof-of-origin token
};

struct Votes
{
    int64_t likes = -1;
    int64_t dislikes = -1;
};

// A titled row of videos from YouTube's TV pages (home recommendations, subscriptions)
struct Shelf
{
    std::string title;
    std::vector<Video> videos;
};

// Search filters (protobuf "sp" values)
extern const char* kFilterPopularThisWeek; // videos uploaded this week, by view count
extern const char* kFilterLive;            // live now

Page Search(const std::string& query, const std::string& filter = "");
Page SearchMore(const std::string& continuation);
Page Related(const std::string& videoId);
Page ChannelVideos(const std::string& channelId);
Stream GetStream(const std::string& videoId);

// Need a signed-in account (see auth.h)
std::vector<Shelf> Recommended(std::string& error); // the account's TV home page
Page Subscriptions();                               // newest videos from subscribed channels
Votes GetVotes(const std::string& videoId); // Return YouTube Dislike (community estimate)
std::string ThumbnailUrl(const std::string& videoId);

// Exposed for tests
void CollectVideos(const json::Value& node, std::vector<Video>& out, std::string& continuation);
} // namespace yt
