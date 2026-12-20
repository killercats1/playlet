// Linux test build only: lets the same app code run on a PC so it can be tested
// before it goes on the console.
#include "../../core/http.h"

#include <curl/curl.h>
#include <strings.h>

#include "../../core/util.h"

static size_t WriteBody(char* ptr, size_t size, size_t nmemb, void* user)
{
    ((std::string*)user)->append(ptr, size * nmemb);
    return size * nmemb;
}

static size_t WriteHeader(char* ptr, size_t size, size_t nmemb, void* user)
{
    HttpResponse* res = (HttpResponse*)user;
    std::string line(ptr, size * nmemb);
    size_t colon = line.find(':');
    if (colon != std::string::npos)
    {
        std::string name = line.substr(0, colon);
        std::string value = util::Trim(line.substr(colon + 1));
        if (strcasecmp(name.c_str(), "content-range") == 0)
            res->contentRange = value;
        else if (strcasecmp(name.c_str(), "content-type") == 0)
            res->contentType = value;
    }
    return size * nmemb;
}

bool HttpInit()
{
    return curl_global_init(CURL_GLOBAL_DEFAULT) == 0;
}

HttpResponse HttpFetch(const HttpRequest& request)
{
    HttpResponse res;
    CURL* curl = curl_easy_init();
    if (!curl)
    {
        res.error = "curl init failed";
        return res;
    }
    struct curl_slist* headers = nullptr;
    bool hasUa = false;
    for (const auto& h : request.headers)
    {
        if (strcasecmp(h.first.c_str(), "user-agent") == 0)
            hasUa = true;
        headers = curl_slist_append(headers, (h.first + ": " + h.second).c_str());
    }
    if (!hasUa)
        headers = curl_slist_append(headers, "User-Agent: Mozilla/5.0 (PlayStation 4) Playlet");
    curl_easy_setopt(curl, CURLOPT_URL, request.url.c_str());
    curl_easy_setopt(curl, CURLOPT_HTTPHEADER, headers);
    curl_easy_setopt(curl, CURLOPT_FOLLOWLOCATION, 1L);
    curl_easy_setopt(curl, CURLOPT_TIMEOUT, (long)request.timeoutSeconds);
    curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION, WriteBody);
    curl_easy_setopt(curl, CURLOPT_WRITEDATA, &res.body);
    curl_easy_setopt(curl, CURLOPT_HEADERFUNCTION, WriteHeader);
    curl_easy_setopt(curl, CURLOPT_HEADERDATA, &res);
    if (request.method == "POST")
    {
        curl_easy_setopt(curl, CURLOPT_POST, 1L);
        curl_easy_setopt(curl, CURLOPT_POSTFIELDS, request.body.c_str());
        curl_easy_setopt(curl, CURLOPT_POSTFIELDSIZE, (long)request.body.size());
    }
    else if (request.method != "GET")
    {
        curl_easy_setopt(curl, CURLOPT_CUSTOMREQUEST, request.method.c_str());
    }
    CURLcode rc = curl_easy_perform(curl);
    if (rc != CURLE_OK)
    {
        res.error = curl_easy_strerror(rc);
    }
    else
    {
        long code = 0;
        curl_easy_getinfo(curl, CURLINFO_RESPONSE_CODE, &code);
        res.status = (int)code;
        if (!res.ok())
            res.error = "HTTP " + std::to_string(code);
    }
    curl_slist_free_all(headers);
    curl_easy_cleanup(curl);
    return res;
}
