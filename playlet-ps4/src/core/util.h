#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace util
{
std::string UrlEncode(const std::string& s);
std::string Sha256Hex(const std::string& data);
std::string RandomString(size_t length);
std::string FormatTime(int64_t seconds); // 75 -> "1:15", 3700 -> "1:01:40"
std::string Trim(const std::string& s);
bool StartsWith(const std::string& s, const std::string& prefix);
int64_t NowMs();                          // monotonic
int64_t UnixSeconds();                    // wall clock
void SleepMs(int ms);
std::string QueryParam(const std::string& url, const std::string& name);
// Splits UTF-8 into code points (invalid bytes become U+FFFD).
std::vector<uint32_t> DecodeUtf8(const std::string& s);
} // namespace util
