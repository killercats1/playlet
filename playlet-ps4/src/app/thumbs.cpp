#include "thumbs.h"

#include <algorithm>
#include <condition_variable>
#include <deque>
#include <mutex>
#include <set>
#include <thread>
#include <unordered_map>
#include <vector>

#include "../core/http.h"
#include "../core/log.h"

namespace thumbs
{
namespace
{
struct Request
{
    std::string key;
    std::string videoId;
    int w, h;
};

struct Entry
{
    std::shared_ptr<Image> image;
    uint64_t lastUsed = 0;
};

std::mutex gMutex;
std::condition_variable gCv;
std::deque<Request> gQueue; // newest first: what's on screen now wins
std::set<std::string> gPending;
std::vector<std::pair<std::string, std::shared_ptr<Image>>> gDone;

// UI thread only
std::unordered_map<std::string, Entry> gCache;
uint64_t gClock = 0;
const size_t kMaxCached = 220;
const size_t kMaxQueued = 48;

void Worker()
{
    while (true)
    {
        Request req;
        {
            std::unique_lock<std::mutex> lock(gMutex);
            gCv.wait(lock, [] { return !gQueue.empty(); });
            req = gQueue.front();
            gQueue.pop_front();
        }
        const char* name = req.w > 640 ? "hqdefault" : "mqdefault";
        HttpResponse res = HttpGet("https://i.ytimg.com/vi/" + req.videoId + "/" + name + ".jpg");
        std::shared_ptr<Image> img;
        if (res.ok())
            img = Image::Decode(res.body, req.w, req.h);
        if (!img)
        {
            // keep a placeholder so we don't retry in a loop
            img = std::make_shared<Image>();
        }
        std::lock_guard<std::mutex> lock(gMutex);
        gDone.emplace_back(req.key, img);
    }
}
} // namespace

void Init(int workers)
{
    for (int i = 0; i < workers; i++)
        std::thread(Worker).detach();
}

std::shared_ptr<Image> Get(const std::string& videoId, int w, int h)
{
    if (videoId.empty())
        return nullptr;
    std::string key = videoId + "@" + std::to_string(w) + "x" + std::to_string(h);
    auto it = gCache.find(key);
    if (it != gCache.end())
    {
        it->second.lastUsed = ++gClock;
        return it->second.image && it->second.image->width > 0 ? it->second.image : nullptr;
    }
    std::lock_guard<std::mutex> lock(gMutex);
    if (gPending.count(key))
        return nullptr;
    gPending.insert(key);
    gQueue.push_front({key, videoId, w, h});
    while (gQueue.size() > kMaxQueued)
    {
        gPending.erase(gQueue.back().key);
        gQueue.pop_back();
    }
    gCv.notify_one();
    return nullptr;
}

bool Update()
{
    std::vector<std::pair<std::string, std::shared_ptr<Image>>> done;
    {
        std::lock_guard<std::mutex> lock(gMutex);
        done.swap(gDone);
        for (auto& d : done)
            gPending.erase(d.first);
    }
    for (auto& d : done)
        gCache[d.first] = {d.second, ++gClock};
    if (gCache.size() > kMaxCached)
    {
        // drop the least recently drawn quarter
        std::vector<std::pair<uint64_t, std::string>> order;
        for (auto& kv : gCache)
            order.emplace_back(kv.second.lastUsed, kv.first);
        std::sort(order.begin(), order.end());
        for (size_t i = 0; i < order.size() / 4; i++)
            gCache.erase(order[i].second);
    }
    return !done.empty();
}
} // namespace thumbs
