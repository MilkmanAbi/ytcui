#include "check.h"
#include "youtube.h"
#include "ytcui-dl/ytfast.h"
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <set>
#include <string>
#include <sys/stat.h>

using ytfast::InnertubeClient;
using ytfast::SearchCursor;

// One search response: ids first..first+n-1, and the token for the next page.
static std::string page(int first, int n, const std::string& token, bool continued) {
    std::string items;
    for (int i = first; i < first + n; ++i) {
        const std::string id = "video" + std::to_string(100000 + i);
        items += (items.empty() ? "" : ",") + std::string(R"({"compactVideoRenderer":{"videoId":")") + id +
            R"(","title":{"runs":[{"text":"Title )" + std::to_string(i) + R"("}]},)"
            R"("longBylineText":{"runs":[{"text":"Chan","navigationEndpoint":{"browseEndpoint":{"browseId":"UCchannel"}}}]},)"
            R"("publishedTimeText":{"simpleText":"3 days ago"},"lengthText":{"simpleText":"4:05"},)"
            R"("viewCountText":{"simpleText":"1,234 views"}}})";
    }
    // The reload token comes first here on purpose: following it would restart
    // the search from page one.
    std::string cont = R"("continuations":[{"reloadContinuationData":{"continuation":"RELOAD"}})";
    if (!token.empty()) cont += R"(,{"nextContinuationData":{"continuation":")" + token + R"("}})";
    cont += "]";
    const std::string list = R"({"contents":[{"itemSectionRenderer":{"contents":[)" + items + "]}}]," + cont + "}";
    return continued ? R"({"continuationContents":{"sectionListContinuation":)" + list + "}}"
                     : R"({"contents":{"sectionListRenderer":)" + list + "}}";
}

static void paging() {
    SearchCursor c;
    CHECK(InnertubeClient::absorb_search_page(c, page(0, 20, "T1", false)));
    CHECK_EQ((int)c.spare.size(), 20);
    CHECK_EQ(c.token, std::string("T1"));
    CHECK(!c.done);
    const auto& first = c.spare.front();
    CHECK_EQ(first.id, std::string("video100000"));
    CHECK_EQ(first.channel, std::string("Chan"));
    CHECK_EQ(first.channel_id, std::string("UCchannel"));
    CHECK_EQ(first.duration_secs, 245);
    CHECK_EQ((int)first.view_count, 1234);

    // Page two repeats five videos.
    CHECK(InnertubeClient::absorb_search_page(c, page(15, 20, "T2", true)));
    CHECK_EQ((int)c.spare.size(), 35);
    CHECK_EQ(c.token, std::string("T2"));
    std::set<std::string> unique;
    for (const auto& r : c.spare) unique.insert(r.id);
    CHECK_EQ((int)unique.size(), 35);

    // Handing results out needs no request while enough are spare, and leaves
    // the rest for next time.
    auto& client = InnertubeClient::get_instance();
    auto got = client.search_more(c, 15);
    CHECK_EQ((int)got.size(), 15);
    CHECK_EQ(got.back().id, std::string("video100014"));
    CHECK_EQ((int)c.spare.size(), 20);

    // Last page: no token.
    CHECK(InnertubeClient::absorb_search_page(c, page(35, 10, "", true)));
    CHECK(c.done);
    got = client.search_more(c, 100);
    CHECK_EQ((int)got.size(), 30);
    CHECK_EQ(got.front().id, std::string("video100015"));
    CHECK(client.search_more(c, 5).empty());
    CHECK(c.error.empty());
}

static void paging_ends() {
    SearchCursor repeat;   // a page of nothing new
    InnertubeClient::absorb_search_page(repeat, page(0, 20, "A", false));
    InnertubeClient::absorb_search_page(repeat, page(0, 20, "B", true));
    CHECK(repeat.done);

    SearchCursor stuck;    // the same token again
    InnertubeClient::absorb_search_page(stuck, page(0, 20, "A", false));
    InnertubeClient::absorb_search_page(stuck, page(20, 20, "A", true));
    CHECK(stuck.done);

    SearchCursor empty;    // no matches at all
    CHECK(InnertubeClient::absorb_search_page(empty, page(0, 0, "", false)));
    CHECK(empty.done && empty.spare.empty());

    SearchCursor broken;   // not a search response: the cursor is untouched
    broken.token = "keep";
    for (const char* body : {"", "[]", "null", "<html>", "{\"error\":{}}", "{\"contents\":"})
        CHECK(!InnertubeClient::absorb_search_page(broken, body));
    CHECK(!broken.done && !broken.started && broken.token == "keep");
}

static void ages() {
    using ytui::age_seconds;
    CHECK_EQ((int)age_seconds("3 days ago"), 3 * 86400);
    CHECK_EQ((int)age_seconds("1 hour ago"), 3600);
    CHECK_EQ((int)age_seconds("Streamed 2 weeks ago"), 2 * 604800);
    CHECK(age_seconds("9 months ago") < age_seconds("1 year ago"));
    CHECK(age_seconds("2 years ago") < age_seconds("10 years ago"));
    CHECK_EQ((int)age_seconds(""), -1);
    CHECK_EQ((int)age_seconds("yesterday"), -1);
    CHECK_EQ((int)age_seconds("Premieres 5 May"), -1);
}

// A yt-dlp stand-in that logs its arguments and serves the requested range of
// a 60 entry list.
static void ytdlp(const std::string& dir) {
    const std::string fake = dir + "/yt-dlp", log = dir + "/args";
    {
        std::ofstream f(fake);
        f << "#!/bin/sh\n"
             "printf '%s\\n' \"$@\" > '" << log << "'\n"
             "[ -e '" << dir << "/fail' ] && { echo 'ERROR: no network' >&2; exit 1; }\n"
             "while [ $# -gt 0 ]; do [ \"$1\" = --playlist-items ] && r=$2; shift; done\n"
             "i=${r%:*}; last=${r#*:}; [ $last -gt 60 ] && last=60; sep=\n"
             "printf '{\"entries\":['\n"
             "while [ $i -le $last ]; do\n"
             "printf '%s{\"id\":\"dlp%08d\",\"title\":\"T\",\"channel\":\"C\",\"channel_id\":\"UC1\",\"duration\":61.0,\"view_count\":null}' \"$sep\" $i\n"
             "sep=,; i=$((i+1)); done\n"
             "printf ']}'\n";
    }
    ::chmod(fake.c_str(), 0755);

    ytui::YouTube yt;
    ytui::SearchRequest q;
    q.query = "it's $(touch " + dir + "/pwned) \"x\" & y";
    q.count = 50;
    q.filter_dur = "long";
    q.backend = ytui::BackendKind::YtDlp;
    q.failover = false;
    q.ytdlp_path = fake;
    auto r = yt.search(q);
    CHECK_EQ((int)r.size(), 50);
    CHECK(yt.error().empty() && yt.has_more());
    CHECK_EQ(r[0].duration, std::string("1:01"));
    CHECK_EQ(r[0].channel_id, std::string("UC1"));
    CHECK(!std::filesystem::exists(dir + "/pwned"));
    std::ifstream f(log);
    std::string all((std::istreambuf_iterator<char>(f)), {});
    CHECK(all.find("\n1:50\n") != std::string::npos);
    CHECK(all.find("search_query=it%27s%20%24%28touch") != std::string::npos);
    CHECK(all.find("sp=EgQQARgC8AEB") != std::string::npos);

    r = yt.search_more(50);               // only ten left
    CHECK_EQ((int)r.size(), 10);
    CHECK_EQ(r[0].id, std::string("dlp00000051"));
    CHECK(!yt.has_more());

    std::ofstream(dir + "/fail").put('x');
    CHECK(yt.search(q).empty());
    CHECK_EQ(yt.error(), std::string("ERROR: no network"));
    q.ytdlp_path = dir + "/missing";
    CHECK(yt.search(q).empty());
    CHECK_EQ(yt.error(), std::string("yt-dlp not found"));
}

int main() {
    char temporary[] = "/tmp/ytcui-search-XXXXXX";
    const char* dir = ::mkdtemp(temporary);
    if (!dir) return 1;
    ::setenv("XDG_CACHE_HOME", dir, 1);
    paging();
    paging_ends();
    ages();
    ytdlp(dir);
    ytui::YouTube::shutdown();
    std::filesystem::remove_all(dir);
    return tst::finish("search");
}
