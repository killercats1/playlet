#include "remote.h"

#include <cstring>
#include <mutex>

#include "../core/dearrow.h"
#include "../core/json.h"
#include "../core/library.h"
#include "../core/log.h"
#include "../core/net.h"
#include "../core/thread.h"
#include "../core/util.h"
#include "app.h"
#include "tasks.h"

namespace remote
{
namespace
{
const int kFirstPort = 8090;

std::mutex gMutex;
App* gApp = nullptr;
bool gRunning = false;
std::string gUrl, gError, gKey;
struct NowPlaying
{
    bool active = false;
    yt::Video video;
    int64_t positionMs = 0, lengthMs = 0;
    bool playing = false;
} gNow;
std::vector<yt::Video> gQueue;

const char* kPage = R"HTML(<!doctype html>
<html><head><meta charset="utf-8"><meta name="viewport" content="width=device-width,initial-scale=1">
<title>Playlet remote</title>
<style>
body{margin:0;font-family:system-ui,sans-serif;background:#0f0f13;color:#fff}
header{padding:14px 16px;font-weight:700;font-size:20px;display:flex;align-items:center;gap:10px}
.dot{width:26px;height:26px;border-radius:50%;background:#3ea6ff;display:inline-block;position:relative}
.dot:after{content:"";position:absolute;left:10px;top:7px;border-left:10px solid #fff;border-top:6px solid transparent;border-bottom:6px solid transparent}
section{padding:0 16px 16px}
.card{background:#1d1d24;border-radius:14px;padding:14px;margin-bottom:14px}
.muted{color:#a8a8b3;font-size:14px}
.bar{height:6px;background:#444;border-radius:3px;margin:10px 0;overflow:hidden}.bar div{height:100%;background:#e5322d;width:0}
.row{display:flex;gap:8px;flex-wrap:wrap}
button{background:#2a2a33;color:#fff;border:0;border-radius:10px;padding:12px 14px;font-size:16px;flex:1;min-width:56px}
button.blue{background:#3ea6ff;color:#000}
.pad{display:grid;grid-template-columns:repeat(3,1fr);gap:8px;margin-top:8px}
input{width:100%;box-sizing:border-box;padding:12px;border-radius:10px;border:0;background:#2a2a33;color:#fff;font-size:16px}
.item{display:flex;gap:10px;align-items:center;padding:8px 0;border-top:1px solid #2a2a33}
.item img{width:112px;height:63px;border-radius:8px;object-fit:cover;background:#26262e}
.item .t{flex:1;font-size:15px}.item button{flex:0;padding:10px}
</style></head><body>
<header><span class="dot"></span>Playlet remote</header>
<section>
<div class="card" id="now"><div class="muted">Nothing playing</div></div>
<div class="card">
<div class="row"><button onclick="key('l1')">-1 min</button><button onclick="key('left')">-10 s</button><button class="blue" onclick="key('cross')">Play / pause</button><button onclick="key('right')">+10 s</button><button onclick="key('r1')">+1 min</button></div>
<div class="pad"><span></span><button onclick="key('up')">&#9650;</button><span></span>
<button onclick="key('left')">&#9664;</button><button class="blue" onclick="key('cross')">OK</button><button onclick="key('right')">&#9654;</button>
<span></span><button onclick="key('down')">&#9660;</button><span></span></div>
<div class="row" style="margin-top:8px"><button onclick="key('circle')">Back</button><button onclick="key('square')">Menu</button><button onclick="key('triangle')">&#9651;</button><button onclick="key('options')">Settings</button></div>
</div>
<div class="card"><input id="q" placeholder="Search, or paste a YouTube link" onkeydown="if(event.key==='Enter')go()">
<div class="row" style="margin-top:8px"><button class="blue" onclick="go()">Search</button></div><div id="results"></div></div>
<div class="card"><b>Queue</b><div id="queue" class="muted">Empty</div></div>
</section>
<script>
const k=new URLSearchParams(location.search).get('k')||'';
const esc=s=>String(s||'').replace(/[&<>"]/g,c=>({'&':'&amp;','<':'&lt;','>':'&gt;','"':'&quot;'}[c]));
const api=(p,q)=>fetch('/api/'+p+'?k='+encodeURIComponent(k)+(q||'')).then(r=>{if(r.status==403)throw 'key';return r.json()});
function key(b){api('key','&b='+b).catch(()=>{})}
function fmt(ms){const s=Math.floor(ms/1000),h=Math.floor(s/3600),m=Math.floor(s%3600/60),x=s%60;return (h?h+':'+String(m).padStart(2,'0'):m)+':'+String(x).padStart(2,'0')}
function item(v,acts){return '<div class="item"><img src="https://i.ytimg.com/vi/'+esc(v.id)+'/mqdefault.jpg"><div class="t">'+esc(v.title)+'<div class="muted">'+esc(v.author)+(v.duration?' &middot; '+esc(v.duration):'')+'</div></div>'+acts+'</div>'}
function acts(id){return '<button onclick="play(\''+id+'\')">&#9654;</button><button onclick="queue(\''+id+'\')">+</button>'}
function play(id){api('play','&id='+id).then(state)}
function queue(id){api('queue','&id='+id).then(state)}
function go(){const q=document.getElementById('q').value.trim();if(!q)return;
 const r=document.getElementById('results');r.innerHTML='<div class="muted">Searching&hellip;</div>';
 api('search','&q='+encodeURIComponent(q)).then(d=>{r.innerHTML=d.videos.length?d.videos.map(v=>item(v,acts(v.id))).join(''):'<div class="muted">'+esc(d.error||'Nothing found')+'</div>'})
 .catch(e=>{r.innerHTML='<div class="muted">'+(e==='key'?'Scan the QR code on the console again.':'The console didn\'t answer.')+'</div>'})}
function state(){api('state').then(s=>{
 const n=document.getElementById('now');
 n.innerHTML=s.now?'<b>'+esc(s.now.title)+'</b><div class="muted">'+esc(s.now.author)+(s.now.playing?'':' &middot; paused')+'</div><div class="bar"><div style="width:'+(s.now.length?100*s.now.position/s.now.length:0)+'%"></div></div><div class="muted">'+fmt(s.now.position)+(s.now.length?' / '+fmt(s.now.length):'')+'</div>':'<div class="muted">Nothing playing</div>';
 document.getElementById('queue').innerHTML=s.queue.length?s.queue.map(v=>item(v,'')).join(''):'Empty';
}).catch(()=>{})}
state();setInterval(state,2000);
</script></body></html>)HTML";

std::string Response(int status, const std::string& type, const std::string& body)
{
    const char* text = status == 200 ? "OK" : status == 403 ? "Forbidden" : status == 404 ? "Not Found" : "Bad Request";
    return "HTTP/1.1 " + std::to_string(status) + " " + text + "\r\nContent-Type: " + type +
           "\r\nContent-Length: " + std::to_string(body.size()) + "\r\nCache-Control: no-store\r\nConnection: close\r\n\r\n" + body;
}

std::string Json(const json::Value& v)
{
    return Response(200, "application/json", v.dump());
}

std::string UrlDecode(const std::string& s)
{
    std::string out;
    for (size_t i = 0; i < s.size(); i++)
    {
        if (s[i] == '+')
            out += ' ';
        else if (s[i] == '%' && i + 2 < s.size() && isxdigit((unsigned char)s[i + 1]) && isxdigit((unsigned char)s[i + 2]))
        {
            out += (char)strtol(s.substr(i + 1, 2).c_str(), nullptr, 16);
            i += 2;
        }
        else
            out += s[i];
    }
    return out;
}

std::string Param(const std::string& query, const std::string& name)
{
    size_t pos = 0;
    while (pos < query.size())
    {
        size_t end = query.find('&', pos);
        if (end == std::string::npos)
            end = query.size();
        std::string part = query.substr(pos, end - pos);
        size_t eq = part.find('=');
        if (eq != std::string::npos && part.substr(0, eq) == name)
            return UrlDecode(part.substr(eq + 1));
        pos = end + 1;
    }
    return "";
}

json::Value VideoJson(const yt::Video& v)
{
    json::Value o = json::Value::Object();
    o.set("id", v.id);
    o.set("title", v.title);
    o.set("author", v.author);
    o.set("duration", v.duration);
    return o;
}

bool ValidId(const std::string& id)
{
    if (id.size() != 11)
        return false;
    for (char c : id)
        if (!isalnum((unsigned char)c) && c != '-' && c != '_')
            return false;
    return true;
}

Button ButtonFrom(const std::string& name, bool& ok)
{
    static const std::pair<const char*, Button> names[] = {
        {"up", Button::Up}, {"down", Button::Down}, {"left", Button::Left}, {"right", Button::Right},
        {"cross", Button::Cross}, {"circle", Button::Circle}, {"square", Button::Square}, {"triangle", Button::Triangle},
        {"l1", Button::L1}, {"r1", Button::R1}, {"l2", Button::L2}, {"r2", Button::R2}, {"options", Button::Options},
    };
    for (const auto& n : names)
        if (name == n.first)
        {
            ok = true;
            return n.second;
        }
    ok = false;
    return Button::Cross;
}

void Serve(int client)
{
    std::string request;
    char buf[2048];
    while (request.find("\r\n\r\n") == std::string::npos && request.size() < 16384)
    {
        int n = net::Recv(client, buf, sizeof(buf), 5000);
        if (n <= 0)
            break;
        request.append(buf, (size_t)n);
    }
    size_t sp1 = request.find(' ');
    size_t sp2 = sp1 == std::string::npos ? std::string::npos : request.find(' ', sp1 + 1);
    std::string reply;
    if (sp2 == std::string::npos)
        reply = Response(400, "text/plain", "bad request");
    else
        reply = Handle(request.substr(0, sp1), request.substr(sp1 + 1, sp2 - sp1 - 1));
    net::SendAll(client, reply);
    net::Close(client);
}

void ServerLoop(int listener)
{
    while (true)
    {
        int client = net::Accept(listener);
        if (client < 0)
        {
            util::SleepMs(200);
            continue;
        }
        // searches take a moment; don't hold up the next button press
        sys::Spawn([client] { Serve(client); }, 512 * 1024);
    }
}
} // namespace

std::string VideoIdFrom(const std::string& raw)
{
    std::string text = util::Trim(raw);
    if (ValidId(text))
        return text;
    const char* markers[] = {"v=", "youtu.be/", "/shorts/", "/embed/", "/live/"};
    for (const char* m : markers)
    {
        size_t pos = text.find(m);
        if (pos != std::string::npos)
        {
            std::string id = text.substr(pos + strlen(m), 11);
            if (ValidId(id))
                return id;
        }
    }
    return "";
}

std::string Handle(const std::string& method, const std::string& target)
{
    size_t q = target.find('?');
    std::string path = target.substr(0, q);
    std::string query = q == std::string::npos ? "" : target.substr(q + 1);
    if (path == "/" || path == "/index.html")
        return Response(200, "text/html; charset=utf-8", kPage);
    if (path.compare(0, 5, "/api/") != 0)
        return Response(404, "text/plain", "not found");
    std::string key;
    App* app;
    {
        std::lock_guard<std::mutex> lock(gMutex);
        key = gKey;
        app = gApp;
    }
    if (!library::GetSettings().phoneRemote)
        return Response(403, "application/json", "{\"error\":\"The phone remote is turned off in Settings\"}");
    if (key.empty() || Param(query, "k") != key)
        return Response(403, "application/json", "{\"error\":\"wrong key\"}");
    std::string what = path.substr(5);
    json::Value out = json::Value::Object();
    if (what == "state")
    {
        std::lock_guard<std::mutex> lock(gMutex);
        if (gNow.active)
        {
            json::Value now = VideoJson(gNow.video);
            now.set("position", gNow.positionMs);
            now.set("length", gNow.lengthMs);
            now.set("playing", gNow.playing);
            out.set("now", now);
        }
        json::Value queue = json::Value::Array();
        for (const auto& v : gQueue)
            queue.push(VideoJson(v));
        out.set("queue", queue);
        return Json(out);
    }
    if (what == "key")
    {
        bool ok;
        Button b = ButtonFrom(Param(query, "b"), ok);
        if (!ok)
            return Response(400, "application/json", "{\"error\":\"unknown button\"}");
        if (app)
            tasks::Post([app, b] { app->OnButton(b); });
        out.set("ok", true);
        return Json(out);
    }
    if (what == "search")
    {
        std::string text = Param(query, "q");
        std::string id = VideoIdFrom(text);
        json::Value videos = json::Value::Array();
        if (!id.empty())
        {
            yt::Video v;
            v.id = id;
            v.title = "Video from your link";
            videos.push(VideoJson(v));
        }
        else
        {
            yt::Page page = yt::Search(text);
            if (library::GetSettings().dearrow)
                dearrow::Apply(page.videos);
            for (size_t i = 0; i < page.videos.size() && i < 20; i++)
                videos.push(VideoJson(page.videos[i]));
            if (!page.error.empty())
                out.set("error", page.error);
        }
        out.set("videos", videos);
        return Json(out);
    }
    if (what == "play" || what == "queue")
    {
        std::string id = VideoIdFrom(Param(query, "id"));
        if (id.empty())
            return Response(400, "application/json", "{\"error\":\"no video\"}");
        yt::Video v;
        v.id = id;
        bool play = what == "play";
        if (!play)
        {
            // a queued video needs its name for the lists (playing fills it in itself)
            yt::WatchInfo info = yt::Watch(id);
            v.title = info.title;
            v.author = info.author;
            v.channelId = info.channelId;
            if (v.title.empty())
                v.title = "Video " + id;
        }
        if (app)
            tasks::Post([app, v, play] {
                if (play)
                    app->PlayVideo(v);
                else
                    app->AddToQueue(v);
            });
        out.set("ok", true);
        return Json(out);
    }
    return Response(404, "application/json", "{\"error\":\"unknown\"}");
}

void Start(App* app)
{
    library::Settings& s = library::GetSettings();
    if (s.remoteKey.empty())
    {
        s.remoteKey = util::RandomString(10);
        library::SaveSettings();
    }
    {
        std::lock_guard<std::mutex> lock(gMutex);
        gApp = app;
        gKey = s.remoteKey;
        if (gRunning)
            return;
    }
    int listener = -1, port = 0;
    for (int p = kFirstPort; p < kFirstPort + 6 && listener < 0; p++)
    {
        listener = net::Listen(p);
        port = p;
    }
    std::lock_guard<std::mutex> lock(gMutex);
    if (listener < 0)
    {
        gError = "Couldn't open a network port for the phone remote.";
        Log("remote: %s", gError.c_str());
        return;
    }
    std::string ip = net::LocalIp();
    if (ip.empty())
        ip = "this-console";
    gUrl = "http://" + ip + ":" + std::to_string(port) + "/?k=" + gKey;
    gRunning = true;
    Log("remote: listening on port %d (%s)", port, ip.c_str());
    sys::Spawn([listener] { ServerLoop(listener); }, 256 * 1024);
}

bool Running()
{
    std::lock_guard<std::mutex> lock(gMutex);
    return gRunning;
}

std::string Url()
{
    std::lock_guard<std::mutex> lock(gMutex);
    return gRunning ? gUrl : "";
}

std::string Error()
{
    std::lock_guard<std::mutex> lock(gMutex);
    return gError;
}

void SetNowPlaying(const yt::Video& v, int64_t positionMs, int64_t lengthMs, bool playing)
{
    std::lock_guard<std::mutex> lock(gMutex);
    gNow.active = true;
    gNow.video = v;
    gNow.positionMs = positionMs;
    gNow.lengthMs = lengthMs;
    gNow.playing = playing;
}

void ClearNowPlaying()
{
    std::lock_guard<std::mutex> lock(gMutex);
    gNow.active = false;
}

void SetQueue(const std::vector<yt::Video>& queue)
{
    std::lock_guard<std::mutex> lock(gMutex);
    gQueue = queue;
}
} // namespace remote
