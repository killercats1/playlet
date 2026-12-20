#pragma once

#include <cstdint>
#include <string>
#include <utility>
#include <vector>

struct HttpRequest
{
    std::string method = "GET";
    std::string url;
    std::vector<std::pair<std::string, std::string>> headers;
    std::string body;
    int timeoutSeconds = 20;
};

struct HttpResponse
{
    int status = 0;          // 0 = the request never got an answer (see error)
    std::string body;
    std::string error;
    std::string contentRange; // "bytes 0-1023/11829048" for range requests
    std::string contentType;
    bool ok() const { return status >= 200 && status < 300; }
};

// Implemented per platform: http_curl.cpp (Linux test build), http_ps4.cpp (PS4).
bool HttpInit();
HttpResponse HttpFetch(const HttpRequest& request);

// Convenience wrappers
HttpResponse HttpGet(const std::string& url, const std::vector<std::pair<std::string, std::string>>& headers = {});
HttpResponse HttpPostJson(const std::string& url, const std::string& json, const std::vector<std::pair<std::string, std::string>>& headers = {});
// Total size from a Content-Range header, or -1.
int64_t ContentRangeTotal(const std::string& contentRange);
