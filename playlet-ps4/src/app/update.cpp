#include "update.h"

#include "../core/http.h"
#include "../core/json.h"
#include "../core/log.h"
#include "../core/selfupdate.h"
#include "../core/storage.h"
#include "app.h"
#include "tasks.h"

namespace update
{
namespace
{
const char* kBase = "https://raw.githubusercontent.com/killercats1/playlet/tv-updates/ps4/";

std::string PkgFolder()
{
#ifdef PLAYLET_PS4
    return "/data/pkg";
#else
    return storage::DataDir() + "/pkg";
#endif
}

void Download(App* app, std::string version, std::string file)
{
    app->Toast("Downloading Playlet " + version + "\xE2\x80\xA6");
    tasks::Run([app, version, file] {
        HttpRequest req;
        req.url = std::string(kBase) + file;
        req.timeoutSeconds = 300;
        HttpResponse res = HttpFetch(req);
        std::string path = PkgFolder() + "/Playlet-PS4-" + version + ".pkg";
        bool ok = res.ok() && res.body.size() > 1024 * 1024;
        if (ok)
        {
            storage::MakeDirs(PkgFolder());
            ok = storage::WriteFile(path, res.body);
        }
        Log("update: download %s: %s (%d bytes)", req.url.c_str(), ok ? "saved" : "failed", (int)res.body.size());
        tasks::Post([app, ok, path, version] {
            if (ok)
                app->ShowMessage("Playlet " + version + " downloaded",
                                 "It's saved as " + path + ".\n\nInstall it with your package installer (Debug Settings > Game > "
                                 "Package Installer, or GoldHEN's), then start Playlet again. Your settings and sign-in stay.");
            else
                app->ShowMessage("Download didn't work", "Try again later, or send the new .pkg over FTP like the first time.");
        });
    });
}
// Downloads the new app code; it runs the next time Playlet starts. No reinstall.
void DownloadModule(App* app, std::string version, std::string file, std::string sha256, std::string pkg)
{
    app->Toast("Downloading Playlet " + version + "\xE2\x80\xA6");
    tasks::Run([app, version, file, sha256, pkg] {
        HttpRequest req;
        req.url = std::string(kBase) + file;
        req.timeoutSeconds = 120;
        HttpResponse res = HttpFetch(req);
        std::string error = res.ok() ? selfupdate::Save(version, res.body, sha256) : "couldn't reach the server";
        Log("update: module %s: %s (%d bytes)", req.url.c_str(), error.empty() ? "saved" : error.c_str(), (int)res.body.size());
        tasks::Post([app, version, error, pkg] {
            if (error.empty())
                app->ShowMessage("Playlet " + version + " is ready",
                                 "Close Playlet (hold the PS button, then Close Application) and open it again to use it. "
                                 "No reinstall needed.");
            else
                app->ShowMenu("The update didn't download (" + error + ")",
                              {{"Download the full package instead", [app, version, pkg] { Download(app, version, pkg); }}, {"Later", nullptr}});
        });
    });
}
} // namespace

int Compare(const std::string& a, const std::string& b)
{
    size_t i = 0, j = 0;
    while (i < a.size() || j < b.size())
    {
        long x = 0, y = 0;
        while (i < a.size() && a[i] != '.')
            x = x * 10 + (a[i++] - '0');
        while (j < b.size() && b[j] != '.')
            y = y * 10 + (b[j++] - '0');
        if (x != y)
            return x > y ? 1 : -1;
        i++;
        j++;
    }
    return 0;
}

void Check(App* app, bool manual)
{
    tasks::Run([app, manual] {
        HttpResponse res = HttpGet(std::string(kBase) + "version.json");
        json::Value v;
        bool ok = res.ok() && json::Parse(res.body, v) && !v["version"].str().empty();
        std::string version = v["version"].str(), notes = v["notes"].str(), file = v["pkg"].str("Playlet-PS4.pkg");
        std::string module = v["module"].str(), moduleSha = v["moduleSha256"].str();
        // the newest code this console has: what's running, or an update already downloaded
        std::string have = PLAYLET_PS4_VERSION;
        std::string downloaded = selfupdate::InstalledVersion();
        if (!downloaded.empty() && Compare(downloaded, have) > 0)
            have = downloaded;
        bool waiting = have != PLAYLET_PS4_VERSION && Compare(version, have) <= 0;
        if (selfupdate::IsBad(version))
            module.clear(); // it didn't start on this console before: offer the package
        Log("update: latest %s, running %s", ok ? version.c_str() : "unknown", PLAYLET_PS4_VERSION);
        tasks::Post([app, manual, ok, version, notes, file, module, moduleSha, have, waiting] {
            if (!ok)
            {
                if (manual)
                    app->ShowMessage("Couldn't check for updates", "Check the console's internet connection and try again.");
                return;
            }
            if (waiting)
            {
                if (manual)
                    app->ShowMessage("Playlet " + have + " is ready", "Close Playlet and open it again to use it.");
                return;
            }
            if (Compare(version, PLAYLET_PS4_VERSION) <= 0)
            {
                if (manual)
                    app->Toast("Playlet " PLAYLET_PS4_VERSION " is the latest version");
                return;
            }
            std::string title = "Playlet " + version + " is out (you have " PLAYLET_PS4_VERSION ")";
            std::vector<MenuItem> items;
            if (!module.empty())
            {
                items.push_back({"Update now (no reinstall)", [app, version, module, moduleSha, file] { DownloadModule(app, version, module, moduleSha, file); }});
                items.push_back({"Download the full package to /data/pkg instead", [app, version, file] { Download(app, version, file); }});
            }
            else
                items.push_back({"Download it to /data/pkg", [app, version, file] { Download(app, version, file); }});
            if (!notes.empty())
                items.push_back({"What's new", [app, version, notes] { app->ShowMessage("New in " + version, notes); }});
            items.push_back({"Later", nullptr});
            app->ShowMenu(title, items);
        });
    });
}
} // namespace update
