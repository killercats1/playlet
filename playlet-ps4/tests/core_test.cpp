// Runs the network side of the app on a PC: search, related, stream lookup,
// a byte-range read of the stream, SponsorBlock and dislikes.
#include <cassert>
#include <cstdio>

#include "../src/core/http.h"
#include "../src/core/json.h"
#include "../src/core/log.h"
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

    if (argc > 1 && std::string(argv[1]) == "--offline")
    {
        printf("%s\n", failures ? "FAILED" : "OK");
        return failures ? 1 : 0;
    }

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

    yt::Page related = yt::Related("dQw4w9WgXcQ");
    printf("related: %d videos\n", (int)related.videos.size());
    CHECK(related.videos.size() >= 5);
    if (!related.videos.empty())
        printf("  %s | %s | %s | %s | %s\n", related.videos[0].id.c_str(), related.videos[0].title.c_str(), related.videos[0].author.c_str(), related.videos[0].duration.c_str(), related.videos[0].meta.c_str());

    yt::Page channel = yt::ChannelVideos("UCuAXFkgsw1L7xaCfnd5JJOw");
    printf("channel uploads: %d videos\n", (int)channel.videos.size());
    CHECK(channel.videos.size() >= 5);

    std::string id = argc > 1 ? argv[1] : "dQw4w9WgXcQ";
    yt::Stream stream = yt::GetStream(id);
    printf("stream: error '%s' title '%s' length %d muxed %d adaptive %d\n", stream.error.c_str(), stream.title.c_str(), stream.lengthSeconds, (int)stream.muxed.size(), (int)stream.adaptive.size());
    CHECK(stream.error.empty());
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
