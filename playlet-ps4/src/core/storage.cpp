#include "storage.h"

#include <cstdio>
#include <sys/stat.h>

namespace storage
{
static std::string gDataDir = "./data";

void SetDataDir(const std::string& dir)
{
    gDataDir = dir;
    MakeDirs(dir);
}

const std::string& DataDir()
{
    return gDataDir;
}

std::string PathFor(const std::string& name)
{
    return gDataDir + "/" + name;
}

void MakeDirs(const std::string& path)
{
    for (size_t i = 1; i <= path.size(); i++)
    {
        if (i == path.size() || path[i] == '/')
        {
            std::string part = path.substr(0, i);
            mkdir(part.c_str(), 0777);
        }
    }
}

bool ReadFile(const std::string& path, std::string& out)
{
    FILE* f = fopen(path.c_str(), "rb");
    if (!f)
        return false;
    out.clear();
    char buf[16384];
    size_t n;
    while ((n = fread(buf, 1, sizeof(buf), f)) > 0)
        out.append(buf, n);
    fclose(f);
    return true;
}

bool WriteFile(const std::string& path, const std::string& data)
{
    std::string tmp = path + ".tmp";
    FILE* f = fopen(tmp.c_str(), "wb");
    if (!f)
        return false;
    bool ok = fwrite(data.data(), 1, data.size(), f) == data.size();
    ok = (fclose(f) == 0) && ok;
    if (!ok)
    {
        remove(tmp.c_str());
        return false;
    }
    remove(path.c_str());
    return rename(tmp.c_str(), path.c_str()) == 0;
}
} // namespace storage
