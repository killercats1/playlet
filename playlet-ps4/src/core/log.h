#pragma once

#include <string>

// Writes to stdout and to a log file (the PS4 build uses /data/playlet-ps4/log.txt,
// which the user can copy off the console with FTP to send back for debugging).
void LogInit(const std::string& path);
void Log(const char* fmt, ...) __attribute__((format(printf, 1, 2)));
