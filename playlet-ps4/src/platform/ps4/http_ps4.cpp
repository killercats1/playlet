// HTTPS for the PS4 using the system's sceHttp library.
//
// Certificate checks are turned off: the console's certificate store is old and may not
// know the roots some of these servers use. No passwords or account tokens are sent by
// this app, but this does mean a hostile network could read or change its traffic.
#include "../../core/http.h"

#include <cstring>
#include <strings.h>
#include <vector>

#include "../../core/log.h"
#include "../../core/util.h"
#include "sce.h"

static int g_httpCtx = -1;
static const char* kDefaultUserAgent = "Mozilla/5.0 (PlayStation 4) Playlet";

static int32_t AcceptAnyCertificate(int32_t, uint32_t, void* const*, int32_t, void*)
{
    return 0; // 0 = carry on
}

bool HttpInit()
{
    if (g_httpCtx >= 0)
        return true;
    int rc;
    if ((rc = sceSysmoduleLoadModuleInternal(SCE_SYSMODULE_INTERNAL_NET)) < 0)
        Log("http: load NET module failed 0x%08X", rc);
    if ((rc = sceSysmoduleLoadModuleInternal(SCE_SYSMODULE_INTERNAL_NETCTL)) < 0)
        Log("http: load NETCTL module failed 0x%08X", rc); // only the phone remote's address needs it
    if ((rc = sceSysmoduleLoadModuleInternal(SCE_SYSMODULE_INTERNAL_HTTP)) < 0)
        Log("http: load HTTP module failed 0x%08X", rc);
    if ((rc = sceSysmoduleLoadModuleInternal(SCE_SYSMODULE_INTERNAL_SSL)) < 0)
        Log("http: load SSL module failed 0x%08X", rc);

    sceNetInit();
    int net = -1;
    for (int size : {1024 * 1024, 256 * 1024, 16 * 1024})
    {
        net = sceNetPoolCreate("playlet-net", size, 0);
        if (net >= 0)
        {
            Log("http: net pool %d KB", size / 1024);
            break;
        }
        Log("http: sceNetPoolCreate(%d) failed 0x%08X", size, net);
    }
    if (net < 0)
        return false;

    int ssl = -1;
    for (size_t size : {(size_t)4 * 1024 * 1024, (size_t)1024 * 1024, (size_t)256 * 1024})
    {
        ssl = sceSslInit(size);
        if (ssl >= 0)
        {
            Log("http: ssl pool %d KB", (int)(size / 1024));
            break;
        }
        Log("http: sceSslInit(%d) failed 0x%08X", (int)size, ssl);
    }
    if (ssl < 0)
        return false;

    for (size_t size : {(size_t)4 * 1024 * 1024, (size_t)1024 * 1024, (size_t)256 * 1024})
    {
        g_httpCtx = sceHttpInit(net, ssl, size);
        if (g_httpCtx >= 0)
        {
            Log("http: http pool %d KB", (int)(size / 1024));
            break;
        }
        Log("http: sceHttpInit(%d) failed 0x%08X", (int)size, g_httpCtx);
    }
    return g_httpCtx >= 0;
}

static void ParseHeaders(const char* data, size_t size, HttpResponse& res)
{
    std::string all(data, size);
    size_t pos = 0;
    while (pos < all.size())
    {
        size_t end = all.find('\n', pos);
        if (end == std::string::npos)
            end = all.size();
        std::string line = all.substr(pos, end - pos);
        pos = end + 1;
        size_t colon = line.find(':');
        if (colon == std::string::npos)
            continue;
        std::string name = util::Trim(line.substr(0, colon));
        std::string value = util::Trim(line.substr(colon + 1));
        if (strcasecmp(name.c_str(), "content-range") == 0)
            res.contentRange = value;
        else if (strcasecmp(name.c_str(), "content-type") == 0)
            res.contentType = value;
    }
}

HttpResponse HttpFetch(const HttpRequest& request)
{
    HttpResponse res;
    if (g_httpCtx < 0 && !HttpInit())
    {
        res.error = "network library did not start";
        return res;
    }

    std::string userAgent = kDefaultUserAgent;
    for (const auto& h : request.headers)
        if (strcasecmp(h.first.c_str(), "user-agent") == 0)
            userAgent = h.second;

    int tpl = sceHttpCreateTemplate(g_httpCtx, userAgent.c_str(), SCE_HTTP_VERSION_1_1, 1);
    if (tpl < 0)
    {
        res.error = "create template failed " + std::to_string(tpl);
        return res;
    }
    sceHttpsDisableOption(tpl, SCE_HTTPS_FLAG_SERVER_VERIFY);
    sceHttpsSetSslCallback(tpl, AcceptAnyCertificate, nullptr);
    uint32_t timeoutUs = (uint32_t)request.timeoutSeconds * 1000000u;
    sceHttpSetResolveTimeOut(tpl, 10 * 1000000u);
    sceHttpSetConnectTimeOut(tpl, 15 * 1000000u);
    sceHttpSetSendTimeOut(tpl, timeoutUs);
    sceHttpSetRecvTimeOut(tpl, timeoutUs);
    sceHttpSetAutoRedirect(tpl, 1);

    int conn = -1, req = -1;
    int rc = 0;
    do
    {
        conn = sceHttpCreateConnectionWithURL(tpl, request.url.c_str(), true);
        if (conn < 0)
        {
            res.error = "connect failed " + std::to_string(conn);
            break;
        }
        const char* method = request.method.c_str();
        uint64_t contentLength = request.method == "GET" ? 0 : request.body.size();
        req = sceHttpCreateRequestWithURL2(conn, method, request.url.c_str(), contentLength);
        if (req < 0)
        {
            res.error = "request failed " + std::to_string(req);
            break;
        }
        for (const auto& h : request.headers)
        {
            if (strcasecmp(h.first.c_str(), "user-agent") == 0)
                continue;
            sceHttpAddRequestHeader(req, h.first.c_str(), h.second.c_str(), SCE_HTTP_HEADER_OVERWRITE);
        }
        rc = sceHttpSendRequest(req, request.body.empty() ? nullptr : request.body.data(), request.body.size());
        if (rc < 0)
        {
            char hex[16];
            snprintf(hex, sizeof(hex), "0x%08X", (unsigned)rc);
            res.error = std::string("send failed ") + hex;
            break;
        }
        int32_t status = 0;
        sceHttpGetStatusCode(req, &status);
        char* headers = nullptr;
        size_t headersSize = 0;
        if (sceHttpGetAllResponseHeaders(req, &headers, &headersSize) >= 0 && headers)
            ParseHeaders(headers, headersSize, res);

        std::vector<char> buf(64 * 1024);
        while (true)
        {
            int n = sceHttpReadData(req, buf.data(), (uint32_t)buf.size());
            if (n < 0)
            {
                char hex[16];
                snprintf(hex, sizeof(hex), "0x%08X", (unsigned)n);
                res.error = std::string("read failed ") + hex;
                break;
            }
            if (n == 0)
                break;
            res.body.append(buf.data(), n);
        }
        if (res.error.empty())
            res.status = status;
    } while (false);

    if (req >= 0)
        sceHttpDeleteRequest(req);
    if (conn >= 0)
        sceHttpDeleteConnection(conn);
    sceHttpDeleteTemplate(tpl);
    if (!res.error.empty())
        Log("http: %s %s -> %s", request.method.c_str(), request.url.substr(0, 80).c_str(), res.error.c_str());
    return res;
}
