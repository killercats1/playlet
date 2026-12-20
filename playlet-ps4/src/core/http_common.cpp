#include "http.h"

#include <cstdlib>

HttpResponse HttpGet(const std::string& url, const std::vector<std::pair<std::string, std::string>>& headers)
{
    HttpRequest req;
    req.url = url;
    req.headers = headers;
    return HttpFetch(req);
}

HttpResponse HttpPostJson(const std::string& url, const std::string& json, const std::vector<std::pair<std::string, std::string>>& headers)
{
    HttpRequest req;
    req.method = "POST";
    req.url = url;
    req.headers = headers;
    req.headers.emplace_back("Content-Type", "application/json");
    req.body = json;
    return HttpFetch(req);
}

int64_t ContentRangeTotal(const std::string& contentRange)
{
    size_t slash = contentRange.rfind('/');
    if (slash == std::string::npos || slash + 1 >= contentRange.size() || contentRange[slash + 1] == '*')
        return -1;
    return strtoll(contentRange.c_str() + slash + 1, nullptr, 10);
}
