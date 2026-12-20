#include "sponsorblock.h"

#include <algorithm>

#include "http.h"
#include "json.h"
#include "log.h"
#include "util.h"

namespace sponsorblock
{
const std::vector<Category>& Categories()
{
    static const std::vector<Category> categories = {
        {"sponsor", "Sponsor", 0xFF00D400, Mode::Auto},
        {"selfpromo", "Self promotion", 0xFFFFFF00, Mode::Auto},
        {"interaction", "Subscribe reminder", 0xFFCC00FF, Mode::Auto},
        {"intro", "Intro", 0xFF00FFFF, Mode::Ask},
        {"outro", "Credits / outro", 0xFF0202ED, Mode::Ask},
        {"preview", "Preview / recap", 0xFF008FD6, Mode::Ask},
        {"music_offtopic", "Non-music part", 0xFFFF9900, Mode::Ask},
        {"filler", "Filler / tangent", 0xFF7300FF, Mode::Off},
        {"poi_highlight", "Highlight", 0xFFFF1684, Mode::Ask},
    };
    return categories;
}

const Category* FindCategory(const std::string& id)
{
    for (const auto& c : Categories())
    {
        if (id == c.id)
            return &c;
    }
    return nullptr;
}

std::vector<Segment> Fetch(const std::string& videoId)
{
    std::vector<Segment> out;
    std::string prefix = util::Sha256Hex(videoId).substr(0, 4);
    std::string categories = "[";
    for (const auto& c : Categories())
    {
        if (categories.size() > 1)
            categories += ",";
        categories += "\"" + std::string(c.id) + "\"";
    }
    categories += "]";
    std::string url = "https://sponsor.ajay.app/api/skipSegments/" + prefix +
                      "?categories=" + util::UrlEncode(categories) +
                      "&actionTypes=" + util::UrlEncode("[\"skip\",\"mute\",\"poi\",\"full\"]");
    HttpResponse res = HttpGet(url);
    if (res.status == 404)
        return out; // nothing for any video with this prefix
    json::Value root;
    if (!res.ok() || !json::Parse(res.body, root))
    {
        Log("sponsorblock lookup failed: %s", res.error.c_str());
        return out;
    }
    for (const auto& video : root.items())
    {
        if (video["videoID"].str() != videoId)
            continue;
        for (const auto& s : video["segments"].items())
        {
            Segment seg;
            seg.start = s["segment"][0].num();
            seg.end = s["segment"][1].num();
            seg.category = s["category"].str();
            seg.actionType = s["actionType"].str();
            seg.uuid = s["UUID"].str();
            if (FindCategory(seg.category))
                out.push_back(seg);
        }
    }
    std::sort(out.begin(), out.end(), [](const Segment& a, const Segment& b) { return a.start < b.start; });
    Log("sponsorblock %s: %d segments", videoId.c_str(), (int)out.size());
    return out;
}
} // namespace sponsorblock
