#pragma once

#include <string>

namespace storage
{
// Set once at startup: "/data/playlet-ps4" on the console, "./data" on Linux.
void SetDataDir(const std::string& dir);
const std::string& DataDir();
std::string PathFor(const std::string& name);
bool ReadFile(const std::string& path, std::string& out);
bool WriteFile(const std::string& path, const std::string& data); // atomic via temp file
void MakeDirs(const std::string& path);
} // namespace storage
