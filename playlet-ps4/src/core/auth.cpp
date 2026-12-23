// YouTube TV sign-in (OAuth device flow), ported from Playlet's Innertube/OAuth.bs.
#include "auth.h"

#include <cstring>
#include <mutex>

#include "http.h"
#include "json.h"
#include "log.h"
#include "storage.h"
#include "util.h"

namespace auth
{
namespace
{
const char* kTvUserAgent = "Mozilla/5.0(SMART-TV; Linux; Tizen 4.0.0.2) AppleWebkit/605.1.15 (KHTML, like Gecko) SamsungBrowser/9.2 TV Safari/605.1.15";
const char* kScope = "http://gdata.youtube.com https://www.googleapis.com/auth/youtube-paid-content";

struct Tokens
{
    std::string clientId;
    std::string clientSecret;
    std::string accessToken;
    std::string refreshToken;
    int64_t expiresAt = 0;
    std::string accountName;
};

std::mutex gMutex;        // guards gTokens
std::mutex gRefreshMutex; // one refresh at a time
Tokens gTokens;
bool gLoaded = false;

// client id/secret found while a sign-in is in progress
std::string gPendingClientId, gPendingClientSecret;

std::string FilePath()
{
    return storage::PathFor("auth.json");
}

void SaveLocked()
{
    if (gTokens.refreshToken.empty())
    {
        storage::WriteFile(FilePath(), "{}");
        return;
    }
    json::Value v = json::Value::Object();
    v.set("clientId", gTokens.clientId);
    v.set("clientSecret", gTokens.clientSecret);
    v.set("accessToken", gTokens.accessToken);
    v.set("refreshToken", gTokens.refreshToken);
    v.set("expiresAt", gTokens.expiresAt);
    v.set("accountName", gTokens.accountName);
    storage::WriteFile(FilePath(), v.dump());
}

// The YouTube TV app's own OAuth client, as published in its script. Used when the page or
// script can't be read or has a different shape on this network.
static const char* kFallbackClientId = "861556708454-d6dlm3lh05idd8npek18k6be8ba3oc68.apps.googleusercontent.com";
static const char* kFallbackClientSecret = "SboVhoG9s0rNafixCSGGKXAT";

// The src of the TV page's base script, whatever order the tag's attributes are in.
static std::string FindBaseScript(const std::string& html)
{
    size_t pos = 0;
    std::string fallback;
    while ((pos = html.find("<script", pos)) != std::string::npos)
    {
        size_t close = html.find('>', pos);
        if (close == std::string::npos)
            break;
        std::string tag = html.substr(pos, close - pos);
        pos = close;
        size_t src = tag.find("src=\"");
        if (src == std::string::npos)
            continue;
        src += 5;
        size_t end = tag.find('"', src);
        if (end == std::string::npos)
            continue;
        std::string url = tag.substr(src, end - src);
        if (tag.find("id=\"base-js\"") != std::string::npos)
            return url;
        if (fallback.empty() && url.find("kabuki") != std::string::npos && url.find("m=base") != std::string::npos)
            fallback = url;
    }
    return fallback;
}

// clientId:"<id>",<name>:"<secret>"
static bool FindClientIdentity(const std::string& js, std::string& id, std::string& secret)
{
    size_t pos = 0;
    while ((pos = js.find("clientId:\"", pos)) != std::string::npos)
    {
        pos += 10;
        size_t idEnd = js.find('"', pos);
        if (idEnd == std::string::npos)
            break;
        std::string candidateId = js.substr(pos, idEnd - pos);
        if (idEnd + 1 < js.size() && js[idEnd + 1] == ',')
        {
            size_t q = js.find('"', idEnd + 2);
            if (q != std::string::npos && q - idEnd < 40 && js.compare(q - 1, 2, ":\"") == 0)
            {
                size_t secretEnd = js.find('"', q + 1);
                if (secretEnd != std::string::npos)
                {
                    id = candidateId;
                    secret = js.substr(q + 1, secretEnd - q - 1);
                    return true;
                }
            }
        }
        pos = idEnd;
    }
    return false;
}

// Finds the TV client's OAuth id and secret in the YouTube TV page's script, as YouTube's
// own TV app does, and falls back to the known one.
bool GetClientIdentity(std::string& id, std::string& secret, std::string& error)
{
    (void)error;
    std::string why;
    HttpResponse page = HttpGet("https://www.youtube.com/tv", {{"User-Agent", kTvUserAgent}, {"Referer", "https://www.youtube.com/tv"}, {"Accept-Language", "en-US"}});
    if (!page.ok())
        why = "page " + (page.error.empty() ? std::to_string(page.status) : page.error);
    else
    {
        std::string src = FindBaseScript(page.body);
        if (src.empty())
            why = "no base script in " + std::to_string(page.body.size()) + " bytes: " + page.body.substr(0, 160);
        else
        {
            if (src.compare(0, 4, "http") != 0)
                src = "https://www.youtube.com" + src;
            HttpResponse js = HttpGet(src, {{"User-Agent", kTvUserAgent}});
            if (!js.ok())
                why = "script " + (js.error.empty() ? std::to_string(js.status) : js.error);
            else if (FindClientIdentity(js.body, id, secret))
                return true;
            else
                why = "no client id in the script";
        }
    }
    Log("auth: using the known TV client (%s)", why.c_str());
    id = kFallbackClientId;
    secret = kFallbackClientSecret;
    return true;
}

std::string FetchAccountName(const std::string& accessToken)
{
    json::Value client = json::Value::Object();
    client.set("hl", "en");
    client.set("gl", "US");
    client.set("clientName", "TVHTML5");
    client.set("clientVersion", "7.20260611.00.00");
    client.set("userAgent", kTvUserAgent);
    json::Value context = json::Value::Object();
    context.set("client", client);
    json::Value mask = json::Value::Object();
    mask.set("returnOwner", true);
    json::Value body = json::Value::Object();
    body.set("context", context);
    body.set("accountReadMask", mask);
    HttpResponse res = HttpPostJson("https://www.youtube.com/youtubei/v1/account/accounts_list?prettyPrint=false", body.dump(),
                                    {{"Authorization", "Bearer " + accessToken}, {"User-Agent", kTvUserAgent}, {"X-YouTube-Client-Name", "2"}, {"X-YouTube-Client-Version", "7.20260611.00.00"}});
    json::Value root;
    if (!res.ok() || !json::Parse(res.body, root))
        return "";
    const json::Value& items = root["contents"][0]["accountSectionListRenderer"]["contents"][0]["accountItemSectionRenderer"]["contents"];
    for (const auto& item : items.items())
    {
        const json::Value& a = item["accountItem"];
        if (a.isNull())
            continue;
        std::string name;
        const json::Value& n = a["accountName"];
        if (n["simpleText"].isString())
            name = n["simpleText"].str();
        else
            for (const auto& run : n["runs"].items())
                name += run["text"].str();
        if (a["isSelected"].boolean() || !name.empty())
            return name;
    }
    return "";
}
} // namespace

void Load()
{
    std::lock_guard<std::mutex> lock(gMutex);
    if (gLoaded)
        return;
    gLoaded = true;
    std::string text;
    json::Value v;
    if (storage::ReadFile(FilePath(), text) && json::Parse(text, v))
    {
        gTokens.clientId = v["clientId"].str();
        gTokens.clientSecret = v["clientSecret"].str();
        gTokens.accessToken = v["accessToken"].str();
        gTokens.refreshToken = v["refreshToken"].str();
        gTokens.expiresAt = v["expiresAt"].i64();
        gTokens.accountName = v["accountName"].str();
    }
    Log("auth: %s", gTokens.refreshToken.empty() ? "signed out" : "signed in");
}

bool SignedIn()
{
    Load();
    std::lock_guard<std::mutex> lock(gMutex);
    return !gTokens.refreshToken.empty();
}

std::string AccountName()
{
    Load();
    std::lock_guard<std::mutex> lock(gMutex);
    return gTokens.accountName;
}

DeviceCode StartSignIn()
{
    DeviceCode out;
    std::string id, secret;
    if (!GetClientIdentity(id, secret, out.error))
    {
        Log("auth: %s", out.error.c_str());
        return out;
    }
    {
        std::lock_guard<std::mutex> lock(gMutex);
        gPendingClientId = id;
        gPendingClientSecret = secret;
    }
    json::Value body = json::Value::Object();
    body.set("client_id", id);
    body.set("scope", kScope);
    body.set("device_id", util::RandomString(8) + "-" + util::RandomString(4) + "-" + util::RandomString(4) + "-" + util::RandomString(4) + "-" + util::RandomString(12));
    body.set("device_model", "ytlr::");
    HttpResponse res = HttpPostJson("https://www.youtube.com/o/oauth2/device/code", body.dump());
    json::Value v;
    if (!res.ok() || !json::Parse(res.body, v) || v["user_code"].str().empty())
    {
        out.error = "Couldn't get a sign-in code (" + (res.error.empty() ? std::to_string(res.status) : res.error) + ")";
        Log("auth: device code failed %d %s", res.status, res.body.substr(0, 200).c_str());
        return out;
    }
    out.deviceCode = v["device_code"].str();
    out.userCode = v["user_code"].str();
    out.verificationUrl = v["verification_url"].str();
    if (out.verificationUrl.empty())
        out.verificationUrl = "https://www.google.com/device";
    out.intervalSeconds = (int)v["interval"].i64(5);
    if (out.intervalSeconds < 2)
        out.intervalSeconds = 5;
    out.expiresAt = util::UnixSeconds() + v["expires_in"].i64(1800);
    Log("auth: code issued, verify at %s", out.verificationUrl.c_str());
    return out;
}

PollResult PollSignIn(const DeviceCode& code, std::string& error)
{
    std::string id, secret;
    {
        std::lock_guard<std::mutex> lock(gMutex);
        id = gPendingClientId;
        secret = gPendingClientSecret;
    }
    json::Value body = json::Value::Object();
    body.set("client_id", id);
    body.set("client_secret", secret);
    body.set("code", code.deviceCode);
    body.set("grant_type", "http://oauth.net/grant_type/device/1.0");
    HttpResponse res = HttpPostJson("https://www.youtube.com/o/oauth2/token", body.dump());
    json::Value v;
    if (!json::Parse(res.body, v))
    {
        error = "Couldn't reach YouTube (" + (res.error.empty() ? std::to_string(res.status) : res.error) + ")";
        return res.status == 0 ? PollResult::Pending : PollResult::Error; // keep trying through network blips
    }
    std::string err = v["error"].str();
    if (err == "authorization_pending")
        return PollResult::Pending;
    if (err == "slow_down")
        return PollResult::SlowDown;
    if (err == "access_denied")
        return PollResult::Denied;
    if (err == "expired_token")
        return PollResult::Expired;
    if (!err.empty() || v["access_token"].str().empty())
    {
        error = err.empty() ? "Unexpected answer from YouTube" : err;
        return PollResult::Error;
    }
    Tokens t;
    t.clientId = id;
    t.clientSecret = secret;
    t.accessToken = v["access_token"].str();
    t.refreshToken = v["refresh_token"].str();
    t.expiresAt = util::UnixSeconds() + v["expires_in"].i64(3600);
    t.accountName = FetchAccountName(t.accessToken);
    {
        std::lock_guard<std::mutex> lock(gMutex);
        gTokens = t;
        SaveLocked();
    }
    Log("auth: signed in");
    return PollResult::Done;
}

std::string AccessToken()
{
    Load();
    {
        std::lock_guard<std::mutex> lock(gMutex);
        if (gTokens.refreshToken.empty())
            return "";
        if (!gTokens.accessToken.empty() && util::UnixSeconds() < gTokens.expiresAt - 120)
            return gTokens.accessToken;
    }
    std::lock_guard<std::mutex> refreshLock(gRefreshMutex);
    Tokens t;
    {
        std::lock_guard<std::mutex> lock(gMutex);
        // another thread may have refreshed while we waited
        if (gTokens.refreshToken.empty())
            return "";
        if (!gTokens.accessToken.empty() && util::UnixSeconds() < gTokens.expiresAt - 120)
            return gTokens.accessToken;
        t = gTokens;
    }
    json::Value body = json::Value::Object();
    body.set("client_id", t.clientId);
    body.set("client_secret", t.clientSecret);
    body.set("refresh_token", t.refreshToken);
    body.set("grant_type", "refresh_token");
    for (int attempt = 0; attempt < 3; attempt++)
    {
        HttpResponse res = HttpPostJson("https://www.youtube.com/o/oauth2/token", body.dump());
        json::Value v;
        bool parsed = json::Parse(res.body, v);
        if (res.ok() && parsed && !v["access_token"].str().empty())
        {
            std::lock_guard<std::mutex> lock(gMutex);
            gTokens.accessToken = v["access_token"].str();
            gTokens.expiresAt = util::UnixSeconds() + v["expires_in"].i64(3600);
            SaveLocked();
            Log("auth: token refreshed");
            return gTokens.accessToken;
        }
        std::string err = parsed ? v["error"].str() : "";
        Log("auth: refresh failed %d %s", res.status, err.c_str());
        if (err == "invalid_grant")
        {
            // the person removed this device from their account
            std::lock_guard<std::mutex> lock(gMutex);
            gTokens = Tokens();
            SaveLocked();
            return "";
        }
        if (err == "invalid_client" || err == "unauthorized_client")
            return "";
    }
    return "";
}

void SignOut()
{
    Tokens t;
    {
        std::lock_guard<std::mutex> lock(gMutex);
        t = gTokens;
        gTokens = Tokens();
        SaveLocked();
    }
    if (!t.refreshToken.empty())
    {
        json::Value body = json::Value::Object();
        body.set("token", t.refreshToken);
        HttpPostJson("https://www.youtube.com/o/oauth2/revoke", body.dump());
    }
    Log("auth: signed out");
}
} // namespace auth
