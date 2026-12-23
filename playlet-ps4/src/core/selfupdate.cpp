#include "selfupdate.h"

#include <cstdio>

#include "storage.h"
#include "util.h"

namespace selfupdate
{
std::string Folder()
{
    return storage::DataDir() + "/app";
}

std::string InstalledVersion()
{
    std::string v;
    if (!storage::ReadFile(Folder() + "/version.txt", v))
        return "";
    while (!v.empty() && (v.back() == '\n' || v.back() == '\r' || v.back() == ' '))
        v.pop_back();
    FILE* f = fopen((Folder() + "/playlet.prx").c_str(), "rb");
    if (!f)
        return "";
    fclose(f);
    return v;
}

bool IsBad(const std::string& version)
{
    std::string bad;
    return !version.empty() && storage::ReadFile(Folder() + "/bad.txt", bad) && bad.find("\n" + version + "\n") != std::string::npos;
}

void MarkBad(const std::string& version)
{
    std::string bad;
    storage::ReadFile(Folder() + "/bad.txt", bad);
    if (bad.empty())
        bad = "\n";
    storage::WriteFile(Folder() + "/bad.txt", bad + version + "\n");
}

void RemoveDownloaded()
{
    remove((Folder() + "/playlet.prx").c_str());
    remove((Folder() + "/version.txt").c_str());
    remove((Folder() + "/starting").c_str());
}

std::string Save(const std::string& version, const std::string& data, const std::string& sha256)
{
    if (data.size() < 100 * 1024 || data.compare(0, 4, "\x4F\x15\x3D\x1D") != 0)
        return "the download wasn't app code";
    if (!sha256.empty() && util::Sha256Hex(data) != sha256)
        return "the download was damaged";
    storage::MakeDirs(Folder());
    remove((Folder() + "/version.txt").c_str()); // never a version without its file
    if (!storage::WriteFile(Folder() + "/playlet.prx", data))
        return "couldn't save it";
    remove((Folder() + "/starting").c_str());
    if (!storage::WriteFile(Folder() + "/version.txt", version + "\n"))
        return "couldn't save it";
    return "";
}
} // namespace selfupdate
