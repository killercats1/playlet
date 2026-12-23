// Runs the network side of the app on a PC: search, related, stream lookup,
// a byte-range read of the stream, SponsorBlock and dislikes.
#include <cassert>
#include <cstdio>

#include "../src/core/auth.h"
#include "../src/core/dearrow.h"
#include "../src/core/http.h"
#include "../src/core/json.h"
#include "../src/core/log.h"
#include "../src/core/selfupdate.h"
#include "../src/core/sponsorblock.h"
#include "../src/core/storage.h"
#include "../src/core/util.h"
#include "../src/core/youtube.h"

static int failures = 0;
#define CHECK(cond)                                                    \
    do                                                                 \
    {                                                                  \
        if (!(cond))                                                   \
        {                                                              \
            printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond);     \
            failures++;                                                \
        }                                                              \
    } while (0)

int main(int argc, char** argv)
{
    storage::SetDataDir("./test-data");
    LogInit("./test-data/log.txt");
    HttpInit();

    // Offline checks
    CHECK(util::Sha256Hex("abc") == "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad");
    CHECK(util::Sha256Hex("") == "e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855");
    CHECK(util::FormatTime(75) == "1:15");
    CHECK(util::FormatTime(3700) == "1:01:40");
    json::Value v;
    CHECK(json::Parse("{\"a\":[1,2,{\"b\":\"x\\u00e9\\ud83d\\ude00\"}],\"c\":true,\"d\":null,\"e\":-1.5e2}", v));
    CHECK(v["a"][2]["b"].str() == "x\xC3\xA9\xF0\x9F\x98\x80");
    CHECK(v["c"].boolean());
    CHECK(v["e"].num() == -150);
    CHECK(v["missing"]["deeper"][3].isNull());
    CHECK(json::Parse(v.dump(), v));
    CHECK(util::DecodeUtf8("a\xC3\xA9").size() == 2);

    // chapters from a description
    auto chapters = yt::ChaptersFromDescription("Intro text\n0:00 Intro\n1:30 - The middle\n(12:05) End part\nnot 9:99x\n");
    CHECK(chapters.size() == 3);
    if (chapters.size() == 3)
    {
        CHECK(chapters[1].title == "The middle" && chapters[1].startMs == 90000);
        CHECK(chapters[2].title == "End part" && chapters[2].startMs == 725000);
    }
    CHECK(yt::ChaptersFromDescription("1:00 a\n2:00 b\n3:00 c").empty()); // must start at 0:00
    CHECK(yt::ChaptersFromDescription("0:00 a\n2:00 b").empty());         // at least 3

    // captions (json3)
    auto cues = yt::ParseJson3Captions("{\"events\":[{\"tStartMs\":2000,\"dDurationMs\":1500,\"segs\":[{\"utf8\":\"world\"}]},"
                                       "{\"tStartMs\":0,\"dDurationMs\":1000,\"segs\":[{\"utf8\":\"hello \"},{\"utf8\":\"there\"}]},"
                                       "{\"tStartMs\":500,\"dDurationMs\":0,\"segs\":[{\"utf8\":\"x\"}]},{\"tStartMs\":900}]}");
    CHECK(cues.size() == 2);
    if (cues.size() == 2)
    {
        CHECK(cues[0].text == "hello there" && cues[0].endMs == 1000);
        CHECK(cues[1].startMs == 2000 && cues[1].endMs == 3500);
    }

    // DeArrow
    CHECK(dearrow::TitleFromBranding("{\"titles\":[{\"title\":\"> Real title\",\"original\":false,\"votes\":0,\"locked\":false}]}") == "Real title");
    CHECK(dearrow::TitleFromBranding("{\"titles\":[{\"title\":\"Bad\",\"original\":false,\"votes\":-1,\"locked\":false},{\"title\":\"Orig\",\"original\":true,\"votes\":3}]}") == "");
    CHECK(dearrow::TitleFromBranding("{\"titles\":[]}") == "");

    // downloaded updates
    {
        std::string fake = std::string("\x4F\x15\x3D\x1D", 4) + std::string(200 * 1024, 'x');
        CHECK(selfupdate::Save("9.9.9", "not code", "") != "");
        CHECK(selfupdate::Save("9.9.9", fake, "00") == "the download was damaged");
        CHECK(selfupdate::InstalledVersion() == "");
        CHECK(selfupdate::Save("9.9.9", fake, util::Sha256Hex(fake)) == "");
        CHECK(selfupdate::InstalledVersion() == "9.9.9");
        CHECK(!selfupdate::IsBad("9.9.9"));
        selfupdate::MarkBad("9.9.9");
        CHECK(selfupdate::IsBad("9.9.9") && !selfupdate::IsBad("9.9"));
        selfupdate::RemoveDownloaded();
        CHECK(selfupdate::InstalledVersion() == "");
        remove((selfupdate::Folder() + "/bad.txt").c_str());
    }

    if (argc > 1 && std::string(argv[1]) == "--offline")
    {
        printf("%s\n", failures ? "FAILED" : "OK");
        return failures ? 1 : 0;
    }

    // sign-in: getting a code (nothing is entered, so no account is touched)
    auth::DeviceCode code = auth::StartSignIn();
    printf("sign-in code: '%s' at %s, error '%s'\n", code.userCode.empty() ? "" : "(got one)", code.verificationUrl.c_str(), code.error.c_str());
    CHECK(!code.userCode.empty() && code.error.empty());

    yt::Page search = yt::Search("never gonna give you up");
    printf("search: %d videos, error '%s', continuation %s\n", (int)search.videos.size(), search.error.c_str(), search.continuation.empty() ? "no" : "yes");
    CHECK(search.videos.size() >= 5);
    for (size_t i = 0; i < search.videos.size() && i < 3; i++)
    {
        const auto& s = search.videos[i];
        printf("  %s | %s | %s | %s | %s\n", s.id.c_str(), s.title.c_str(), s.author.c_str(), s.duration.c_str(), s.meta.c_str());
    }
    if (!search.continuation.empty())
    {
        yt::Page more = yt::SearchMore(search.continuation);
        printf("search page 2: %d videos\n", (int)more.videos.size());
        CHECK(more.videos.size() >= 5);
    }
    yt::Page popular = yt::Search("music", yt::kFilterPopularThisWeek);
    printf("popular music this week: %d\n", (int)popular.videos.size());
    CHECK(popular.videos.size() >= 5);

    yt::WatchInfo watch = yt::Watch("dQw4w9WgXcQ");
    printf("watch: '%s' by %s (%s), %s, %s, %s likes, %d chapters, heatmap %d best %lld, comments %s, %d related\n", watch.title.c_str(),
           watch.author.c_str(), watch.channelId.c_str(), watch.views.c_str(), watch.date.c_str(), watch.likes.c_str(), (int)watch.chapters.size(),
           (int)watch.heat.size(), (long long)watch.bestMs, watch.commentsToken.empty() ? "no" : "yes", (int)watch.related.size());
    CHECK(watch.related.size() >= 5);
    CHECK(!watch.description.empty());
    CHECK(watch.heat.size() >= 10 && watch.bestMs > 0);
    CHECK(!watch.commentsToken.empty());
    CHECK(watch.channelId == "UCuAXFkgsw1L7xaCfnd5JJOw");
    if (!watch.related.empty())
        printf("  %s | %s | %s | %s | %s\n", watch.related[0].id.c_str(), watch.related[0].title.c_str(), watch.related[0].author.c_str(), watch.related[0].duration.c_str(), watch.related[0].meta.c_str());
    yt::CommentPage comments = yt::Comments(watch.commentsToken);
    printf("comments: %s, %d on page 1, more %s\n", comments.count.c_str(), (int)comments.comments.size(), comments.continuation.empty() ? "no" : "yes");
    CHECK(comments.comments.size() >= 5 && !comments.continuation.empty());
    if (!comments.comments.empty())
        printf("  %s (%s, %s likes, %s replies): %.80s\n", comments.comments[0].author.c_str(), comments.comments[0].published.c_str(), comments.comments[0].likes.c_str(), comments.comments[0].replies.c_str(), comments.comments[0].text.c_str());
    if (!comments.continuation.empty())
    {
        yt::CommentPage more = yt::Comments(comments.continuation);
        printf("comments page 2: %d\n", (int)more.comments.size());
        CHECK(more.comments.size() >= 5);
    }
    yt::WatchInfo chaptered = yt::Watch("jNQXAC9IVRw");
    printf("chapters on jNQXAC9IVRw: %d\n", (int)chaptered.chapters.size());
    for (const auto& c : chaptered.chapters)
        printf("  %lld %s\n", (long long)c.startMs, c.title.c_str());

    yt::Page playlist = yt::PlaylistVideos("PLFgquLnL59alCl_2TQvOiD5Vgm1hCaGSI");
    printf("public playlist: %d videos, error '%s', more %s\n", (int)playlist.videos.size(), playlist.error.c_str(), playlist.continuation.empty() ? "no" : "yes");
    CHECK(playlist.videos.size() >= 10);
    if (!playlist.continuation.empty())
    {
        yt::Page more = yt::PlaylistMore(playlist.continuation);
        printf("playlist page 2: %d videos\n", (int)more.videos.size());
        CHECK(more.videos.size() >= 10);
    }
    std::vector<yt::Video> branded = search.videos;
    dearrow::Apply(branded);
    int retitled = 0;
    for (size_t i = 0; i < branded.size(); i++)
        if (branded[i].title != search.videos[i].title)
        {
            if (retitled++ < 3)
                printf("  dearrow: '%s' -> '%s'\n", search.videos[i].title.c_str(), branded[i].title.c_str());
        }
    printf("dearrow: %d of %d titles changed\n", retitled, (int)branded.size());

    yt::Page channel = yt::ChannelVideos("UCuAXFkgsw1L7xaCfnd5JJOw");
    printf("channel uploads: %d videos\n", (int)channel.videos.size());
    CHECK(channel.videos.size() >= 5);

    std::string id = argc > 1 ? argv[1] : "dQw4w9WgXcQ";
    yt::Stream stream = yt::GetStream(id);
    printf("stream: error '%s' title '%s' length %d muxed %d adaptive %d\n", stream.error.c_str(), stream.title.c_str(), stream.lengthSeconds, (int)stream.muxed.size(), (int)stream.adaptive.size());
    CHECK(stream.error.empty());
    printf("captions: %d tracks, %d translation languages\n", (int)stream.captions.size(), (int)stream.translations.size());
    for (const auto& t : stream.captions)
        printf("  %s %s%s\n", t.languageCode.c_str(), t.name.c_str(), t.autoGenerated ? " (auto)" : "");
    if (!stream.captions.empty())
    {
        std::string error;
        auto cueList = yt::Captions(stream.captions[0], "", error);
        printf("caption download: %d cues %s\n", (int)cueList.size(), error.c_str());
        CHECK(!cueList.empty());
        if (!cueList.empty())
            printf("  first: %lld-%lld %s\n", (long long)cueList[0].startMs, (long long)cueList[0].endMs, cueList[0].text.c_str());
        auto translated = yt::Captions(stream.captions[0], "es", error);
        // YouTube answers 429 to translations from data-centre addresses; reported, not checked
        printf("translated to es: %d cues %s\n", (int)translated.size(), error.c_str());
        if (translated.size() > 5)
            printf("  %s\n", translated[5].text.c_str());
    }
    for (const auto& f : stream.adaptive)
        printf("  itag %d %s %s %dx%d len %lld\n", f.itag, f.mimeType.c_str(), f.quality.c_str(), f.width, f.height, (long long)f.contentLength);
    CHECK(!stream.muxed.empty());
    CHECK(!stream.adaptive.empty());
    std::vector<const yt::Format*> picks;
    if (!stream.muxed.empty())
        picks.push_back(&stream.muxed[0]);
    for (const auto& f : stream.adaptive)
        if (f.itag == 136 || f.itag == 140)
            picks.push_back(&f);
    for (const yt::Format* pick : picks)
    {
        HttpRequest req;
        req.url = pick->url;
        req.headers.emplace_back("Range", "bytes=0-65535");
        HttpResponse res = HttpFetch(req);
        printf("range read itag %d: status %d, %d bytes, content-range '%s'\n", pick->itag, res.status, (int)res.body.size(), res.contentRange.c_str());
        CHECK(res.status == 206 && res.body.size() == 65536);
        CHECK(ContentRangeTotal(res.contentRange) > 0);
    }

    auto segments = sponsorblock::Fetch("dQw4w9WgXcQ");
    printf("sponsorblock rickroll: %d\n", (int)segments.size());
    auto segments2 = sponsorblock::Fetch("ZCFkWDdmXG8"); // well-known sponsor-heavy video in SponsorBlock tests
    printf("sponsorblock second: %d\n", (int)segments2.size());
    for (const auto& s : segments2)
        printf("  %s %s %.1f-%.1f\n", s.category.c_str(), s.actionType.c_str(), s.start, s.end);

    yt::Votes votes = yt::GetVotes("dQw4w9WgXcQ");
    printf("votes: %lld likes, %lld dislikes\n", (long long)votes.likes, (long long)votes.dislikes);
    CHECK(votes.likes > 0);

    printf("%s\n", failures ? "FAILED" : "OK");
    return failures ? 1 : 0;
}
