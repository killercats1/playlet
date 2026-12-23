#pragma once

#include <string>

// Updates without reinstalling, like the Roku app's playlet-lib: newer app code is downloaded to
// <data>/app/playlet.prx, and the installed app (the .pkg) runs it at the next start instead of
// its own copy. A copy that doesn't get as far as the Home screen is set aside and the
// installed version runs again. See platform/ps4/main_ps4.cpp for the loading side.
namespace selfupdate
{
std::string Folder();                        // <data>/app
std::string InstalledVersion();              // version of the downloaded code, "" if none
bool IsBad(const std::string& version);      // a version that failed to start here
void MarkBad(const std::string& version);
void RemoveDownloaded();
// Writes the downloaded module (checked against sha256 when given). Returns "" or an error.
std::string Save(const std::string& version, const std::string& data, const std::string& sha256);
} // namespace selfupdate
