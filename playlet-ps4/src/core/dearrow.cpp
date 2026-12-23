#include "dearrow.h"

#include <memory>
#include <mutex>
#include <unordered_map>

#include "http.h"
#include "json.h"
#include "log.h"
#include "thread.h"
#include "util.h"

namespace dearrow
{
namespace
{
const size_t kMaxVideos = 30;
const int kParallel = 6;

std::mutex gCacheMutex;
std::unordered_map<std::string, std::string> gCache; // video id -> title ("" = none)

// a submission the community stands behind: locked, or not voted down
bool Trusted(const json::Value& s)
{
    return s["locked"].boolean() || (s["votes"].isNumber() && s["votes"].num() >= 0);
}
} // namespace

std::string TitleFromBranding(const std::string& body)
{
    json::Value v;
    if (!json::Parse(body, v))
        return "";
    for (const auto& t : v["titles"].items())
    {
        if (!Trusted(t))
            continue;
        if (t["original"].boolean())
            return "";
        std::string text = util::Trim(t["title"].str());
        if (!text.empty() && text[0] == '>') // ">" = "don't auto-format"
            text = util::Trim(text.substr(1));
        return text;
    }
    return "";
}

void Apply(std::vector<yt::Video>& videos)
{
    std::vector<std::string> ids;
    {
        std::lock_guard<std::mutex> lock(gCacheMutex);
        for (size_t i = 0; i < videos.size() && ids.size() < kMaxVideos; i++)
            if (!videos[i].id.empty() && !gCache.count(videos[i].id))
                ids.push_back(videos[i].id);
    }
    // a few at a time, each on its own thread (the HTTP layer is blocking)
    for (size_t start = 0; start < ids.size(); start += kParallel)
    {
        std::vector<std::unique_ptr<sys::Thread>> threads;
        for (size_t i = start; i < ids.size() && i < start + kParallel; i++)
        {
            std::string id = ids[i];
            auto t = std::make_unique<sys::Thread>();
            t->Start([id] {
                HttpRequest req;
                req.url = "https://sponsor.ajay.app/api/branding?videoID=" + util::UrlEncode(id);
                req.timeoutSeconds = 4;
                HttpResponse res = HttpFetch(req);
                std::string title = res.ok() ? TitleFromBranding(res.body) : "";
                std::lock_guard<std::mutex> lock(gCacheMutex);
                gCache[id] = title;
            }, 256 * 1024);
            threads.push_back(std::move(t));
        }
        for (auto& t : threads)
            t->Join();
    }
    int changed = 0;
    std::lock_guard<std::mutex> lock(gCacheMutex);
    for (auto& v : videos)
    {
        auto it = gCache.find(v.id);
        if (it != gCache.end() && !it->second.empty() && it->second != v.title)
        {
            v.title = it->second;
            changed++;
        }
    }
    if (!ids.empty())
        Log("dearrow: %d new lookups, %d titles changed", (int)ids.size(), changed);
}
} // namespace dearrow
