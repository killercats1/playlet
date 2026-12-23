#include "library.h"

#include <algorithm>

#include "json.h"
#include "storage.h"

namespace library
{
static Settings gSettings;
static std::vector<yt::Video> gHistory;
static std::vector<std::pair<std::string, double>> gResume; // most recent first

static const size_t kMaxHistory = 200;
static const size_t kMaxResume = 100;

static const char* ModeName(sponsorblock::Mode m)
{
    switch (m)
    {
    case sponsorblock::Mode::Off:
        return "off";
    case sponsorblock::Mode::Ask:
        return "ask";
    default:
        return "auto";
    }
}

static sponsorblock::Mode ParseMode(const std::string& s, sponsorblock::Mode fallback)
{
    if (s == "off")
        return sponsorblock::Mode::Off;
    if (s == "ask")
        return sponsorblock::Mode::Ask;
    if (s == "auto")
        return sponsorblock::Mode::Auto;
    return fallback;
}

void Load()
{
    for (const auto& c : sponsorblock::Categories())
        gSettings.sponsorModes[c.id] = c.defaultMode;

    std::string text;
    json::Value v;
    if (storage::ReadFile(storage::PathFor("settings.json"), text) && json::Parse(text, v))
    {
        for (const auto& c : sponsorblock::Categories())
            gSettings.sponsorModes[c.id] = ParseMode(v["sponsorblock"][c.id].str(), c.defaultMode);
        gSettings.autoplay = v["autoplay"].boolean(true);
        gSettings.showDislikes = v["showDislikes"].boolean(true);
        gSettings.quality = (int)v["quality"].i64(360);
        if (gSettings.quality != 720 && gSettings.quality != 1080)
            gSettings.quality = 360;
        gSettings.captions = v["captions"].boolean(false);
        gSettings.captionLanguage = v["captionLanguage"].str("en");
        gSettings.translateTo = v["translateTo"].str();
        gSettings.captionSize = std::min(2, std::max(0, (int)v["captionSize"].i64(1)));
        gSettings.dearrow = v["dearrow"].boolean(false);
        gSettings.phoneRemote = v["phoneRemote"].boolean(true);
        gSettings.remoteKey = v["remoteKey"].str();
        gSettings.speedPercent = (int)v["speedPercent"].i64(100);
    }
    if (storage::ReadFile(storage::PathFor("history.json"), text) && json::Parse(text, v))
    {
        for (const auto& item : v.items())
        {
            yt::Video video = yt::Video::FromJson(item);
            if (!video.id.empty())
                gHistory.push_back(video);
        }
    }
    if (storage::ReadFile(storage::PathFor("resume.json"), text) && json::Parse(text, v))
    {
        for (const auto& item : v.items())
            gResume.emplace_back(item["id"].str(), item["t"].num());
    }
}

Settings& GetSettings()
{
    return gSettings;
}

void SaveSettings()
{
    json::Value v = json::Value::Object();
    json::Value sb = json::Value::Object();
    for (const auto& kv : gSettings.sponsorModes)
        sb.set(kv.first, ModeName(kv.second));
    v.set("sponsorblock", sb);
    v.set("autoplay", gSettings.autoplay);
    v.set("showDislikes", gSettings.showDislikes);
    v.set("quality", gSettings.quality);
    v.set("captions", gSettings.captions);
    v.set("captionLanguage", gSettings.captionLanguage);
    v.set("translateTo", gSettings.translateTo);
    v.set("captionSize", gSettings.captionSize);
    v.set("dearrow", gSettings.dearrow);
    v.set("phoneRemote", gSettings.phoneRemote);
    v.set("remoteKey", gSettings.remoteKey);
    v.set("speedPercent", gSettings.speedPercent);
    storage::WriteFile(storage::PathFor("settings.json"), v.dump());
}

sponsorblock::Mode ModeFor(const std::string& category)
{
    auto it = gSettings.sponsorModes.find(category);
    if (it != gSettings.sponsorModes.end())
        return it->second;
    const sponsorblock::Category* c = sponsorblock::FindCategory(category);
    return c ? c->defaultMode : sponsorblock::Mode::Off;
}

static void SaveHistory()
{
    json::Value v = json::Value::Array();
    for (const auto& video : gHistory)
        v.push(video.ToJson());
    storage::WriteFile(storage::PathFor("history.json"), v.dump());
}

const std::vector<yt::Video>& History()
{
    return gHistory;
}

void AddToHistory(const yt::Video& video)
{
    if (video.id.empty())
        return;
    gHistory.erase(std::remove_if(gHistory.begin(), gHistory.end(), [&](const yt::Video& v) { return v.id == video.id; }), gHistory.end());
    gHistory.insert(gHistory.begin(), video);
    if (gHistory.size() > kMaxHistory)
        gHistory.resize(kMaxHistory);
    SaveHistory();
}

void RemoveFromHistory(const std::string& videoId)
{
    gHistory.erase(std::remove_if(gHistory.begin(), gHistory.end(), [&](const yt::Video& v) { return v.id == videoId; }), gHistory.end());
    SaveHistory();
}

void ClearHistory()
{
    gHistory.clear();
    gResume.clear();
    SaveHistory();
    storage::WriteFile(storage::PathFor("resume.json"), "[]");
}

double ResumePoint(const std::string& videoId)
{
    for (const auto& kv : gResume)
    {
        if (kv.first == videoId)
            return kv.second;
    }
    return 0;
}

void SetResumePoint(const std::string& videoId, double seconds)
{
    gResume.erase(std::remove_if(gResume.begin(), gResume.end(), [&](const std::pair<std::string, double>& kv) { return kv.first == videoId; }), gResume.end());
    if (seconds > 0)
        gResume.insert(gResume.begin(), {videoId, seconds});
    if (gResume.size() > kMaxResume)
        gResume.resize(kMaxResume);
    json::Value v = json::Value::Array();
    for (const auto& kv : gResume)
    {
        json::Value item = json::Value::Object();
        item.set("id", kv.first);
        item.set("t", kv.second);
        v.push(item);
    }
    storage::WriteFile(storage::PathFor("resume.json"), v.dump());
}
} // namespace library
