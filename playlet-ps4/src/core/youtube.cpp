// A port of the parts of Playlet's Innertube client (playlet-lib/src/components/Services/Innertube)
// that the console app needs: search, related videos, channel uploads and stream lookup.
#include "youtube.h"

#include <cstdlib>
#include <mutex>
#include <set>

#include "auth.h"
#include "http.h"
#include "log.h"
#include "storage.h"
#include "util.h"

namespace yt
{
// Same values as playlet-lib/src/components/Services/Innertube/Constants.bs
static const char* kSupportServer = "https://playlet-v8556.ondigitalocean.app";

static const char* kWebClientName = "1";
static const char* kWebClientVersion = "2.20260612.01.00";
static const char* kWebUserAgent = "Mozilla/5.0 (Windows NT 10.0; Win64; x64) AppleWebKit/537.36 (KHTML, like Gecko) Chrome/147.0.0.0 Safari/537.36";

static const char* kTvClientName = "2";
static const char* kTvClientVersion = "7.20260611.00.00";
static const char* kTvClientVersionDowngraded = "5.20260114";
static const char* kTvUserAgent = "Mozilla/5.0(SMART-TV; Linux; Tizen 4.0.0.2) AppleWebkit/605.1.15 (KHTML, like Gecko) SamsungBrowser/9.2 TV Safari/605.1.15";

const char* kFilterPopularThisWeek = "CAMSBAgDEAE=";
const char* kFilterLive = "EgJAAQ==";

// ---------------------------------------------------------------------------
// Video <-> JSON (for history)

json::Value Video::ToJson() const
{
    json::Value v = json::Value::Object();
    v.set("id", id);
    v.set("title", title);
    v.set("author", author);
    v.set("channelId", channelId);
    v.set("duration", duration);
    v.set("meta", meta);
    v.set("live", live);
    return v;
}

Video Video::FromJson(const json::Value& v)
{
    Video out;
    out.id = v["id"].str();
    out.title = v["title"].str();
    out.author = v["author"].str();
    out.channelId = v["channelId"].str();
    out.duration = v["duration"].str();
    out.meta = v["meta"].str();
    out.live = v["live"].boolean();
    return out;
}

std::string ThumbnailUrl(const std::string& videoId)
{
    return "https://i.ytimg.com/vi/" + videoId + "/mqdefault.jpg";
}

// ---------------------------------------------------------------------------
// Parsing helpers

static std::string Text(const json::Value& v)
{
    if (v.isString())
        return v.str();
    if (v["simpleText"].isString())
        return v["simpleText"].str();
    if (v["content"].isString())
        return v["content"].str();
    std::string out;
    for (const auto& run : v["runs"].items())
        out += run["text"].str();
    return out;
}

static const json::Value* FindKey(const json::Value& node, const char* key, int depth = 0)
{
    if (depth > 40)
        return nullptr;
    if (node.isObject())
    {
        for (const auto& kv : node.members())
        {
            if (kv.first == key)
                return &kv.second;
        }
        for (const auto& kv : node.members())
        {
            if (const json::Value* found = FindKey(kv.second, key, depth + 1))
                return found;
        }
    }
    else if (node.isArray())
    {
        for (const auto& item : node.items())
        {
            if (const json::Value* found = FindKey(item, key, depth + 1))
                return found;
        }
    }
    return nullptr;
}

static void JoinMeta(std::string& meta, const std::string& part)
{
    if (part.empty())
        return;
    if (!meta.empty())
        meta += " \xE2\x80\xA2 "; // bullet
    meta += part;
}

static bool ParseVideoRenderer(const json::Value& r, Video& v)
{
    v.id = r["videoId"].str();
    if (v.id.empty())
        return false;
    v.title = Text(r["title"]);
    const json::Value* byline = &r["longBylineText"];
    if (byline->isNull())
        byline = &r["ownerText"];
    if (byline->isNull())
        byline = &r["shortBylineText"];
    v.author = Text(*byline);
    v.channelId = (*byline)["runs"][0]["navigationEndpoint"]["browseEndpoint"]["browseId"].str();
    v.duration = Text(r["lengthText"]);
    for (const auto& badge : r["badges"].items())
    {
        if (badge["metadataBadgeRenderer"]["style"].str() == "BADGE_STYLE_TYPE_LIVE_NOW")
            v.live = true;
    }
    for (const auto& overlay : r["thumbnailOverlays"].items())
    {
        if (overlay["thumbnailOverlayTimeStatusRenderer"]["style"].str() == "LIVE")
            v.live = true;
    }
    std::string views = Text(r["shortViewCountText"]);
    if (views.empty())
        views = Text(r["viewCountText"]);
    JoinMeta(v.meta, views);
    JoinMeta(v.meta, Text(r["publishedTimeText"]));
    return true;
}

static bool ParseLockup(const json::Value& r, Video& v)
{
    std::string type = r["contentType"].str();
    if (type != "LOCKUP_CONTENT_TYPE_VIDEO")
        return false;
    v.id = r["contentId"].str();
    if (v.id.empty())
        return false;
    const json::Value& meta = r["metadata"]["lockupMetadataViewModel"];
    v.title = Text(meta["title"]);
    const json::Value& rows = meta["metadata"]["contentMetadataViewModel"]["metadataRows"];
    for (size_t i = 0; i < rows.size(); i++)
    {
        const json::Value& parts = rows[i]["metadataParts"];
        for (size_t j = 0; j < parts.size(); j++)
        {
            std::string t = Text(parts[j]["text"]);
            if (i == 0 && j == 0)
                v.author = t;
            else
                JoinMeta(v.meta, t);
        }
    }
    if (const json::Value* id = FindKey(meta["image"], "browseId"))
        v.channelId = id->str();
    // Duration / LIVE badge on the thumbnail
    if (const json::Value* badge = FindKey(r["contentImage"], "thumbnailBadgeViewModel"))
    {
        std::string text = (*badge)["text"].str();
        if ((*badge)["badgeStyle"].str() == "THUMBNAIL_OVERLAY_BADGE_STYLE_LIVE" || text == "LIVE")
            v.live = true;
        else
            v.duration = text;
    }
    return true;
}

void CollectVideos(const json::Value& node, std::vector<Video>& out, std::string& continuation)
{
    if (node.isObject())
    {
        for (const auto& kv : node.members())
        {
            const std::string& key = kv.first;
            Video v;
            if (key == "videoRenderer" || key == "compactVideoRenderer" || key == "gridVideoRenderer")
            {
                if (ParseVideoRenderer(kv.second, v))
                    out.push_back(v);
                continue;
            }
            if (key == "lockupViewModel")
            {
                if (ParseLockup(kv.second, v))
                    out.push_back(v);
                continue;
            }
            if (key == "continuationCommand" && continuation.empty())
            {
                continuation = kv.second["token"].str();
                continue;
            }
            CollectVideos(kv.second, out, continuation);
        }
    }
    else if (node.isArray())
    {
        for (const auto& item : node.items())
            CollectVideos(item, out, continuation);
    }
}

static void Dedupe(std::vector<Video>& videos)
{
    std::set<std::string> seen;
    std::vector<Video> out;
    for (auto& v : videos)
    {
        if (seen.insert(v.id).second)
            out.push_back(std::move(v));
    }
    videos.swap(out);
}

// ---------------------------------------------------------------------------
// WEB client calls

static json::Value WebContext()
{
    json::Value client = json::Value::Object();
    client.set("hl", "en");
    client.set("gl", "US");
    client.set("clientName", "WEB");
    client.set("clientVersion", kWebClientVersion);
    client.set("userAgent", kWebUserAgent);
    json::Value ctx = json::Value::Object();
    ctx.set("client", client);
    return ctx;
}

static std::vector<std::pair<std::string, std::string>> WebHeaders()
{
    return {
        {"Accept", "*/*"},
        {"Accept-Language", "en"},
        {"User-Agent", kWebUserAgent},
        {"X-YouTube-Client-Name", kWebClientName},
        {"X-YouTube-Client-Version", kWebClientVersion},
        {"Origin", "https://www.youtube.com"},
    };
}

static bool CallWeb(const char* endpoint, const json::Value& body, json::Value& out, std::string& error)
{
    std::string url = std::string("https://www.youtube.com/youtubei/v1/") + endpoint + "?prettyPrint=false";
    HttpResponse res = HttpPostJson(url, body.dump(), WebHeaders());
    if (!res.ok())
    {
        error = "Couldn't reach YouTube (" + (res.error.empty() ? std::to_string(res.status) : res.error) + ")";
        Log("%s failed: %s", endpoint, error.c_str());
        return false;
    }
    std::string parseError;
    if (!json::Parse(res.body, out, &parseError))
    {
        error = "Unexpected answer from YouTube";
        Log("%s parse error: %s", endpoint, parseError.c_str());
        return false;
    }
    return true;
}

static Page PageFrom(const json::Value& root, const json::Value& start)
{
    Page page;
    CollectVideos(start.isNull() ? root : start, page.videos, page.continuation);
    Dedupe(page.videos);
    return page;
}

Page Search(const std::string& query, const std::string& filter)
{
    json::Value body = json::Value::Object();
    body.set("context", WebContext());
    body.set("query", query);
    if (!filter.empty())
        body.set("params", filter);
    json::Value root;
    Page page;
    if (!CallWeb("search", body, root, page.error))
        return page;
    page = PageFrom(root, json::Value());
    Log("search '%s': %d videos", query.c_str(), (int)page.videos.size());
    return page;
}

Page SearchMore(const std::string& continuation)
{
    json::Value body = json::Value::Object();
    body.set("context", WebContext());
    body.set("continuation", continuation);
    json::Value root;
    Page page;
    if (!CallWeb("search", body, root, page.error))
        return page;
    return PageFrom(root, json::Value());
}

Page Related(const std::string& videoId)
{
    json::Value body = json::Value::Object();
    body.set("context", WebContext());
    body.set("videoId", videoId);
    json::Value root;
    Page page;
    if (!CallWeb("next", body, root, page.error))
        return page;
    const json::Value& secondary = root["contents"]["twoColumnWatchNextResults"]["secondaryResults"];
    page = PageFrom(root, secondary);
    // the video itself can show up in its own list
    std::vector<Video> filtered;
    for (auto& v : page.videos)
        if (v.id != videoId)
            filtered.push_back(v);
    page.videos.swap(filtered);
    return page;
}

Page ChannelVideos(const std::string& channelId)
{
    json::Value body = json::Value::Object();
    body.set("context", WebContext());
    body.set("browseId", channelId);
    body.set("params", "EgZ2aWRlb3PyBgQKAjoA"); // "Videos" tab
    json::Value root;
    Page page;
    if (!CallWeb("browse", body, root, page.error))
        return page;
    page = PageFrom(root, json::Value());
    return page;
}

// ---------------------------------------------------------------------------
// TV client session data (visitorData + living room po token id), as in SessionData.bs

struct Session
{
    std::string visitorData;
    std::string livingRoomPoTokenId;
};

static std::mutex gSessionMutex;
static Session gSession;
static bool gSessionLoaded = false;
static std::string gSts;

static std::string ExtractEscapedJsonString(const std::string& text, const std::string& key)
{
    std::string needle = "\"" + key + "\":\"";
    size_t pos = text.find(needle);
    if (pos == std::string::npos)
        return "";
    pos += needle.size();
    size_t end = text.find('"', pos);
    if (end == std::string::npos)
        return "";
    json::Value decoded;
    if (!json::Parse("\"" + text.substr(pos, end - pos) + "\"", decoded))
        return "";
    return decoded.str();
}

// The session ID (LIVING_ROOM_PO_TOKEN_ID) is what the support server mints the
// proof-of-origin token for, so a session without it is only used until a fetch that has
// it succeeds. refresh=true throws the session away (after YouTube asked for a bot check).
static Session GetSession(bool refresh = false)
{
    std::lock_guard<std::mutex> lock(gSessionMutex);
    std::string cachePath = storage::PathFor("session.json");
    if (refresh)
    {
        gSession = Session();
        gSessionLoaded = false;
        storage::WriteFile(cachePath, "{}");
    }
    if (gSessionLoaded)
        return gSession;
    std::string cached;
    json::Value cache;
    if (!refresh && storage::ReadFile(cachePath, cached) && json::Parse(cached, cache))
    {
        int64_t age = util::UnixSeconds() - cache["timestamp"].i64();
        if (age >= 0 && age < 14 * 24 * 3600 && !cache["visitorData"].str().empty() &&
            !cache["livingRoomPoTokenId"].str().empty())
        {
            gSession.visitorData = cache["visitorData"].str();
            gSession.livingRoomPoTokenId = cache["livingRoomPoTokenId"].str();
            gSessionLoaded = true;
            return gSession;
        }
    }
    for (int attempt = 0; attempt < 3; attempt++)
    {
        HttpResponse res = HttpGet("https://www.youtube.com/tv", {
                                                                    {"Accept", "*/*"},
                                                                    {"User-Agent", kTvUserAgent},
                                                                    {"Referer", "https://www.youtube.com/tv"},
                                                                });
        if (res.ok())
        {
            std::string visitor = ExtractEscapedJsonString(res.body, "visitorData");
            std::string poId = ExtractEscapedJsonString(res.body, "LIVING_ROOM_PO_TOKEN_ID");
            if (!visitor.empty())
                gSession.visitorData = visitor;
            if (!poId.empty())
                gSession.livingRoomPoTokenId = poId;
            if (!gSession.visitorData.empty() && !gSession.livingRoomPoTokenId.empty())
                break;
        }
        Log("tv page attempt %d incomplete: %s", attempt + 1, res.error.empty() ? "values missing" : res.error.c_str());
        if (attempt < 2)
            util::SleepMs((attempt + 1) * 1000);
    }
    Log("session: visitorData %s, poTokenId %s", gSession.visitorData.empty() ? "missing" : "ok",
        gSession.livingRoomPoTokenId.empty() ? "missing" : "ok");
    if (!gSession.visitorData.empty() && !gSession.livingRoomPoTokenId.empty())
    {
        json::Value save = json::Value::Object();
        save.set("timestamp", (int64_t)util::UnixSeconds());
        save.set("visitorData", gSession.visitorData);
        save.set("livingRoomPoTokenId", gSession.livingRoomPoTokenId);
        storage::WriteFile(cachePath, save.dump());
        gSessionLoaded = true;
    }
    return gSession;
}

static std::string GetSts(bool refresh)
{
    std::lock_guard<std::mutex> lock(gSessionMutex);
    if (!gSts.empty() && !refresh)
        return gSts;
    HttpResponse res = HttpGet(std::string(kSupportServer) + "/v1/sts");
    json::Value v;
    if (res.ok() && json::Parse(res.body, v) && !v["sts"].isNull())
        gSts = v["sts"].str();
    else
        Log("sts fetch failed: %s", res.error.c_str());
    return gSts;
}

// ---------------------------------------------------------------------------
// Player (PlayerEndpoint.bs)

static json::Value TvContext(const Session& session, bool downgraded, bool signedIn = false)
{
    json::Value tvAppInfo = json::Value::Object();
    tvAppInfo.set("appQuality", "TV_APP_QUALITY_FULL_ANIMATION");
    if (!session.livingRoomPoTokenId.empty())
        tvAppInfo.set("livingRoomPoTokenId", session.livingRoomPoTokenId);
    json::Value client = json::Value::Object();
    client.set("hl", "en");
    client.set("gl", "US");
    client.set("remoteHost", "");
    client.set("deviceMake", "Samsung");
    client.set("deviceModel", "SmartTV");
    client.set("userAgent", kTvUserAgent);
    client.set("clientName", "TVHTML5");
    client.set("clientVersion", downgraded ? kTvClientVersionDowngraded : kTvClientVersion);
    client.set("osName", "Tizen");
    client.set("osVersion", "4.0.0.2");
    client.set("originalUrl", "https://www.youtube.com/tv");
    client.set("theme", "CLASSIC");
    client.set("platform", "TV");
    client.set("clientFormFactor", "UNKNOWN_FORM_FACTOR");
    client.set("webpSupport", false);
    client.set("tvAppInfo", tvAppInfo);
    client.set("browserName", "SamsungBrowser");
    client.set("browserVersion", "9.2");
    client.set("utcOffsetMinutes", 0);
    client.set("playerType", "UNIPLAYER");
    if (!session.visitorData.empty() && !signedIn)
        client.set("visitorData", session.visitorData);
    json::Value ctx = json::Value::Object();
    ctx.set("client", client);
    return ctx;
}

static std::string PlayabilityError(const json::Value& status)
{
    std::string reason = Text(status["reason"]);
    std::string sub = Text(status["errorScreen"]["playerErrorMessageRenderer"]["subreason"]);
    if (reason.empty())
        reason = Text(status["errorScreen"]["playerErrorMessageRenderer"]["reason"]);
    if (!sub.empty() && sub != reason)
        reason += reason.empty() ? sub : " " + sub;
    if (reason.empty())
        reason = "This video can't be played (" + status["status"].str() + ")";
    return reason;
}

static Format ParseFormat(const json::Value& f)
{
    Format out;
    out.itag = (int)f["itag"].i64();
    out.mimeType = f["mimeType"].str();
    out.quality = f["qualityLabel"].str();
    out.width = (int)f["width"].i64();
    out.height = (int)f["height"].i64();
    out.fps = (int)f["fps"].i64();
    out.bitrate = f["bitrate"].i64();
    out.contentLength = f["contentLength"].i64();
    out.hasVideo = util::StartsWith(out.mimeType, "video/");
    out.hasAudio = util::StartsWith(out.mimeType, "audio/") || out.mimeType.find("mp4a") != std::string::npos;
    return out;
}

static bool Decipher(const json::Value& formats, const json::Value& adaptive, const std::string& sts,
                     const Session& session, json::Value& deciphered, std::string& errorCode, std::string& error)
{
    json::Value body = json::Value::Object();
    body.set("sts", json::Value((int64_t)atoll(sts.c_str())));
    auto strip = [](const json::Value& list) {
        json::Value out = json::Value::Array();
        for (const auto& f : list.items())
        {
            json::Value item = json::Value::Object();
            item.set("url", f["url"]);
            item.set("cipher", f["cipher"]);
            item.set("signatureCipher", f["signatureCipher"]);
            out.push(item);
        }
        return out;
    };
    body.set("formats", strip(formats));
    body.set("adaptiveFormats", strip(adaptive));
    if (!session.livingRoomPoTokenId.empty())
        body.set("identity", session.livingRoomPoTokenId);
    HttpResponse res = HttpPostJson(std::string(kSupportServer) + "/v2/decipher", body.dump());
    if (!res.ok())
    {
        json::Value err;
        if (res.status == 400 && json::Parse(res.body, err))
            errorCode = err["code"].str();
        error = "Couldn't unlock the video stream (" + (res.error.empty() ? std::to_string(res.status) : res.error) + ")";
        Log("decipher failed: %d %s %s", res.status, errorCode.c_str(), res.body.substr(0, 200).c_str());
        return false;
    }
    if (!json::Parse(res.body, deciphered) || deciphered["formats"].size() != formats.size() ||
        deciphered["adaptiveFormats"].size() != adaptive.size())
    {
        error = "Unexpected answer from the stream service";
        return false;
    }
    return true;
}

static int CountPot(const json::Value& deciphered, int& links)
{
    int n = 0;
    links = 0;
    for (const char* key : {"formats", "adaptiveFormats"})
        for (const auto& f : deciphered[key].items())
        {
            const std::string& url = f["url"].str();
            if (url.empty())
                continue;
            links++;
            if (url.find("&pot=") != std::string::npos)
                n++;
        }
    return n;
}

// YouTube's "confirm you're not a bot" and "reload the page" answers.
static bool IsBotCheck(const json::Value& status)
{
    std::string signal = status["errorScreen"]["playerErrorMessageRenderer"]["proceedButton"]["buttonRenderer"]
                               ["command"]["signalAction"]["signal"].str();
    if (signal == "RELOAD_PAGE")
        return true;
    if (status["status"].str() != "LOGIN_REQUIRED")
        return false;
    std::string text = PlayabilityError(status);
    return text.find("bot") != std::string::npos || text.find("Sign in to confirm") != std::string::npos;
}

static Stream RequestStream(const std::string& videoId, bool downgraded, bool refreshSts, bool freshSession = false)
{
    Stream out;
    out.videoId = videoId;
    Session session = GetSession(freshSession);
    std::string sts = GetSts(refreshSts || freshSession);
    std::string token = auth::AccessToken();
    bool signedIn = !token.empty();

    json::Value contentPlayback = json::Value::Object();
    contentPlayback.set("vis", 0);
    contentPlayback.set("splay", false);
    contentPlayback.set("referer", "https://www.youtube.com/tv#/watch?v=" + videoId);
    contentPlayback.set("currentUrl", "/watch?v=" + videoId);
    contentPlayback.set("autonavState", "STATE_ON");
    contentPlayback.set("autoCaptionsDefaultOn", false);
    contentPlayback.set("html5Preference", "HTML5_PREF_WANTS");
    contentPlayback.set("lactMilliseconds", "-1");
    contentPlayback.set("isLivingRoomDeeplink", true);
    if (!sts.empty())
        contentPlayback.set("signatureTimestamp", json::Value((int64_t)atoll(sts.c_str())));
    json::Value playbackContext = json::Value::Object();
    playbackContext.set("contentPlaybackContext", contentPlayback);
    json::Value attestation = json::Value::Object();
    attestation.set("omitBotguardData", true);

    json::Value body = json::Value::Object();
    body.set("videoId", videoId);
    body.set("context", TvContext(session, downgraded, signedIn));
    body.set("cpn", util::RandomString(16));
    body.set("playbackContext", playbackContext);
    body.set("attestationRequest", attestation);
    body.set("racyCheckOk", true);
    body.set("contentCheckOk", true);

    std::vector<std::pair<std::string, std::string>> headers = {
        {"Accept", "*/*"},
        {"Accept-Language", "en"},
        {"User-Agent", kTvUserAgent},
        {"X-YouTube-Client-Name", kTvClientName},
        {"X-YouTube-Client-Version", downgraded ? kTvClientVersionDowngraded : kTvClientVersion},
        {"Origin", "https://www.youtube.com"},
        {"Referer", "https://www.youtube.com/tv"},
    };
    // Signed in, YouTube treats the console like its own TV app for that account, which
    // gets past most "confirm you're not a bot" checks. The anonymous visitor ID is left
    // out then, as the Roku app does, so the two identities aren't mixed.
    if (signedIn)
        headers.emplace_back("Authorization", "Bearer " + token);
    else if (!session.visitorData.empty())
        headers.emplace_back("X-Goog-Visitor-Id", session.visitorData);

    HttpResponse res = HttpPostJson("https://www.youtube.com/youtubei/v1/player?prettyPrint=false&alt=json", body.dump(), headers);
    storage::WriteFile(storage::PathFor("last_player_response.json"), res.body);
    json::Value root;
    if (!res.ok() || !json::Parse(res.body, root))
    {
        out.error = "Couldn't reach YouTube (" + (res.error.empty() ? std::to_string(res.status) : res.error) + ")";
        return out;
    }
    const json::Value& status = root["playabilityStatus"];
    if (status["status"].str() != "OK")
    {
        if (IsBotCheck(status) && !freshSession)
        {
            Log("player %s: bot check (%s), retrying with a fresh session", videoId.c_str(), status["status"].str().c_str());
            return RequestStream(videoId, downgraded, true, true);
        }
        out.error = PlayabilityError(status);
        return out;
    }
    const json::Value& details = root["videoDetails"];
    out.title = details["title"].str();
    out.author = details["author"].str();
    out.channelId = details["channelId"].str();
    out.lengthSeconds = (int)details["lengthSeconds"].i64();
    out.live = details["isLive"].boolean();
    const json::Value& sd = root["streamingData"];
    out.hlsUrl = sd["hlsManifestUrl"].str();
    const json::Value& formats = sd["formats"];
    const json::Value& adaptive = sd["adaptiveFormats"];

    json::Value deciphered;
    std::string errorCode, error;
    if (formats.size() + adaptive.size() > 0)
    {
        if (!Decipher(formats, adaptive, sts, session, deciphered, errorCode, error))
        {
            if (errorCode == "STS_MISMATCH" && !refreshSts)
                return RequestStream(videoId, downgraded, true, freshSession);
            out.error = error;
            return out;
        }
        int total = 0;
        int pot = CountPot(deciphered, total);
        Log("player %s: proof-of-origin token on %d of %d links (session id %s)", videoId.c_str(), pot, total,
            session.livingRoomPoTokenId.empty() ? "missing" : "ok");
        out.poToken = pot > 0;
        // Without the session ID the server can't mint a token; get a new session once.
        if (pot == 0 && session.livingRoomPoTokenId.empty() && !freshSession)
            return RequestStream(videoId, downgraded, refreshSts, true);
    }
    for (size_t i = 0; i < formats.size(); i++)
    {
        Format f = ParseFormat(formats[i]);
        f.url = deciphered["formats"][i]["url"].str();
        if (!f.url.empty() && f.mimeType.find("avc1") != std::string::npos)
            out.muxed.push_back(f);
    }
    for (size_t i = 0; i < adaptive.size(); i++)
    {
        Format f = ParseFormat(adaptive[i]);
        f.url = deciphered["adaptiveFormats"][i]["url"].str();
        if (f.url.empty())
            continue;
        // The PS4 decodes H.264 video and AAC audio in MP4.
        bool h264 = f.mimeType.find("video/mp4") != std::string::npos && f.mimeType.find("avc1") != std::string::npos;
        bool aac = f.mimeType.find("audio/mp4") != std::string::npos && f.mimeType.find("mp4a") != std::string::npos;
        if (h264 || aac)
            out.adaptive.push_back(f);
    }
    Log("player %s (%s): %d muxed, %d adaptive, hls %s", videoId.c_str(), downgraded ? "tv-downgraded" : "tv",
        (int)out.muxed.size(), (int)out.adaptive.size(), out.hlsUrl.empty() ? "no" : "yes");
    return out;
}

Stream GetStream(const std::string& videoId)
{
    Stream s = RequestStream(videoId, false, false);
    // The current TV client often withholds direct links for the separate HD streams
    // (they're only offered over YouTube's newer streaming protocol). The downgraded
    // client still gets them, as Playlet on Roku does.
    if (!s.error.empty() || (s.adaptive.empty() && !s.live))
    {
        Log("retrying with the downgraded TV client (%s)", s.error.empty() ? "no HD links" : s.error.c_str());
        Stream retry = RequestStream(videoId, true, false);
        if (retry.error.empty() && (retry.muxed.size() + retry.adaptive.size() >= s.muxed.size() + s.adaptive.size() || !s.error.empty()))
            s = retry;
    }
    if (s.error.empty() && s.muxed.empty() && s.adaptive.empty() && s.hlsUrl.empty())
        s.error = "No playable streams found for this video.";
    return s;
}

// ---------------------------------------------------------------------------
// Signed-in TV pages (BrowseEndpoint.bs / NodesParser.bs tileRenderer)

static bool ParseTile(const json::Value& r, Video& v)
{
    std::string type = r["contentType"].str();
    if (type != "TILE_CONTENT_TYPE_VIDEO")
        return false; // shorts, playlists, channels, promos
    v.id = r["contentId"].str();
    if (v.id.empty())
        return false;
    const json::Value& meta = r["metadata"]["tileMetadataRenderer"];
    v.title = Text(meta["title"]);
    if (v.title.empty())
        v.title = Text(r["header"]["trackTileHeaderRenderer"]["title"]);
    const json::Value& lines = meta["lines"];
    for (size_t i = 0; i < lines.size(); i++)
    {
        std::string line;
        for (const auto& item : lines[i]["lineRenderer"]["items"].items())
        {
            const json::Value& li = item["lineItemRenderer"];
            std::string t = Text(li["text"]);
            if (t.empty())
                t = li["badge"]["metadataBadgeRenderer"]["label"].str();
            if (t.empty() || t == "\xE2\x80\xA2" || t == " \xE2\x80\xA2 ")
                continue;
            JoinMeta(line, t);
        }
        if (i == 0)
            v.author = line;
        else
            JoinMeta(v.meta, line);
    }
    for (const auto& overlay : r["header"]["tileHeaderRenderer"]["thumbnailOverlays"].items())
    {
        const json::Value& ts = overlay["thumbnailOverlayTimeStatusRenderer"];
        if (ts.isNull())
            continue;
        std::string style = ts["style"].str();
        if (style == "SHORTS")
            return false;
        if (style == "LIVE")
            v.live = true;
        else if (style != "UPCOMING")
            v.duration = Text(ts["text"]);
    }
    for (const auto& item : r["onLongPressCommand"]["showMenuCommand"]["menu"]["menuRenderer"]["items"].items())
    {
        std::string id = item["menuNavigationItemRenderer"]["navigationEndpoint"]["browseEndpoint"]["browseId"].str();
        if (util::StartsWith(id, "UC"))
        {
            v.channelId = id;
            break;
        }
    }
    return true;
}

static std::string ShelfTitle(const json::Value& shelf)
{
    const json::Value& header = shelf["headerRenderer"]["shelfHeaderRenderer"];
    std::string title = Text(header["title"]);
    if (title.empty())
        title = Text(header["avatarLockup"]["avatarLockupRenderer"]["title"]);
    if (title.empty())
        title = Text(shelf["title"]);
    return title;
}

static void CollectTv(const json::Value& node, std::vector<Shelf>& shelves, int depth = 0)
{
    if (depth > 60)
        return;
    if (node.isObject())
    {
        for (const auto& kv : node.members())
        {
            const std::string& key = kv.first;
            if (key == "shelfRenderer")
            {
                // big paid-content carousels at the top of the home page
                if (!kv.second["headerRenderer"]["heroCarouselHeaderRenderer"].isNull())
                    continue;
                Shelf shelf;
                shelf.title = ShelfTitle(kv.second);
                shelves.push_back(shelf);
                CollectTv(kv.second["content"], shelves, depth + 1);
                continue;
            }
            Video v;
            bool parsed = false;
            if (key == "tileRenderer")
                parsed = ParseTile(kv.second, v);
            else if (key == "videoRenderer" || key == "gridVideoRenderer" || key == "compactVideoRenderer")
                parsed = ParseVideoRenderer(kv.second, v);
            else if (key == "lockupViewModel")
                parsed = ParseLockup(kv.second, v);
            else
            {
                CollectTv(kv.second, shelves, depth + 1);
                continue;
            }
            if (parsed)
            {
                if (shelves.empty())
                    shelves.push_back(Shelf());
                shelves.back().videos.push_back(v);
            }
        }
    }
    else if (node.isArray())
    {
        for (const auto& item : node.items())
            CollectTv(item, shelves, depth + 1);
    }
}

static bool CallTvBrowse(const std::string& browseId, json::Value& root, std::string& error)
{
    std::string token = auth::AccessToken();
    if (token.empty())
    {
        error = auth::SignedIn() ? "Couldn't refresh your sign-in. Try again in a moment." : "Sign in to see this.";
        return false;
    }
    Session session = GetSession();
    json::Value body = json::Value::Object();
    body.set("context", TvContext(session, false));
    body.set("browseId", browseId);
    std::vector<std::pair<std::string, std::string>> headers = {
        {"Accept", "*/*"},
        {"Accept-Language", "en"},
        {"User-Agent", kTvUserAgent},
        {"X-YouTube-Client-Name", kTvClientName},
        {"X-YouTube-Client-Version", kTvClientVersion},
        {"Origin", "https://www.youtube.com"},
        {"Referer", "https://www.youtube.com/tv"},
        {"Authorization", "Bearer " + token},
    };
    if (!session.visitorData.empty())
        headers.emplace_back("X-Goog-Visitor-Id", session.visitorData);
    HttpResponse res = HttpPostJson("https://www.youtube.com/youtubei/v1/browse?prettyPrint=false", body.dump(), headers);
    if (!res.ok() || !json::Parse(res.body, root))
    {
        error = "Couldn't reach YouTube (" + (res.error.empty() ? std::to_string(res.status) : res.error) + ")";
        Log("browse %s failed: %d %s", browseId.c_str(), res.status, res.body.substr(0, 200).c_str());
        return false;
    }
    return true;
}

std::vector<Shelf> Recommended(std::string& error)
{
    std::vector<Shelf> shelves;
    json::Value root;
    if (!CallTvBrowse("FEwhat_to_watch", root, error))
        return shelves;
    std::vector<Shelf> all;
    CollectTv(root, all);
    for (auto& s : all)
    {
        Dedupe(s.videos);
        if (!s.videos.empty())
            shelves.push_back(std::move(s));
    }
    Log("recommended: %d shelves", (int)shelves.size());
    if (shelves.empty())
        error = "YouTube didn't send any recommendations.";
    return shelves;
}

Page Subscriptions()
{
    Page page;
    json::Value root;
    if (!CallTvBrowse("FEsubscriptions", root, page.error))
        return page;
    std::vector<Shelf> all;
    CollectTv(root, all);
    for (auto& s : all)
        for (auto& v : s.videos)
            page.videos.push_back(std::move(v));
    Dedupe(page.videos);
    Log("subscriptions: %d videos", (int)page.videos.size());
    if (page.videos.empty())
        page.error = "No videos from your subscriptions yet.";
    return page;
}

Votes GetVotes(const std::string& videoId)
{
    Votes votes;
    HttpResponse res = HttpGet("https://returnyoutubedislikeapi.com/votes?videoId=" + util::UrlEncode(videoId));
    json::Value v;
    if (res.ok() && json::Parse(res.body, v))
    {
        votes.likes = v["likes"].i64(-1);
        votes.dislikes = v["dislikes"].i64(-1);
    }
    return votes;
}
} // namespace yt
