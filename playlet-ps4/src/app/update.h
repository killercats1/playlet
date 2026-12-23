#pragma once

#include <string>

class App;

// Update notice: at start-up, looks at the version published with the Roku TV updates
// (tv-updates branch, ps4/version.json). When it's newer, offers to download the new app code
// (runs at the next start, no reinstall; see core/selfupdate.h), or the .pkg to /data/pkg.
namespace update
{
void Check(App* app, bool manual = false); // manual: also say when it's up to date
// "0.3.0" vs "0.2.1": >0 when a is newer (exposed for tests)
int Compare(const std::string& a, const std::string& b);
} // namespace update
