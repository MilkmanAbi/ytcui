#include "youtube.h"
#include "log.h"
#include "core/proc.h"
#include "core/text.h"
#include "ytcui-dl/ytfast.h"
#include <nlohmann/json.hpp>
#include <algorithm>
#include <climits>
#include <cstdio>
#include <unordered_set>

namespace ytui {

struct YouTube::Search {
    SearchRequest request;
    ytfast::SearchCursor cursor;             // built-in client
    bool use_ytdlp = false;
    int  ytdlp_offset = 0;                   // results already asked of yt-dlp
    bool ytdlp_done = false;
    std::unordered_set<std::string> seen;    // ids handed out, either way
};

YouTube::YouTube() = default;
YouTube::~YouTube() = default;

bool YouTube::is_available() { return true; }  // built in

bool YouTube::configure_cookies(const std::string& path) {
    auto& client = ytfast::InnertubeClient::get_instance();
    client.clear_cookies();
    return path.empty() || client.set_cookies_file(path);
}

void YouTube::shutdown() {
    // Stop and join the background prefetch worker so it cannot run during
    // curl/global teardown (the macOS "pointer being freed" abort).
    ytfast::shutdown();
}

// Titles end up in JSON files and on the terminal, so only valid UTF-8 and no
// control characters get through.
static std::string clean(const std::string& s) {
    std::string out;
    out.reserve(s.size());
    for (uint32_t cp : ytcui::txt::decode_utf8(s)) {
        if (cp == '\t' || cp == '\n') out += (char)cp;
        else if (cp >= 32 && cp != 0x7f && cp != 0xfffd) out += ytcui::txt::encode_utf8(cp);
    }
    return out;
}

static std::string format_views(long long views) {
    char buf[32];
    if (views >= 1000000000)   snprintf(buf, sizeof(buf), "%.2fB", views / 1e9);
    else if (views >= 1000000) snprintf(buf, sizeof(buf), "%.2fM", views / 1e6);
    else if (views >= 1000)    snprintf(buf, sizeof(buf), "%.2fK", views / 1e3);
    else return std::to_string(views);
    return buf;
}

static std::string format_duration(int secs) {
    if (secs <= 0) return "0:00";
    int h = secs / 3600, m = (secs % 3600) / 60, s = secs % 60;
    char buf[32];
    if (h > 0) snprintf(buf, sizeof(buf), "%d:%02d:%02d", h, m, s);
    else       snprintf(buf, sizeof(buf), "%d:%02d", m, s);
    return buf;
}

long long age_seconds(const std::string& text) {
    size_t i = text.find_first_of("0123456789");
    if (i == std::string::npos || text.find("ago") == std::string::npos) return -1;
    long long n = 0;
    while (i < text.size() && text[i] >= '0' && text[i] <= '9' && n < 1000000)
        n = n * 10 + (text[i++] - '0');
    while (i < text.size() && text[i] == ' ') ++i;
    static const struct { const char* name; long long secs; } units[] = {
        {"second", 1}, {"minute", 60}, {"hour", 3600}, {"day", 86400},
        {"week", 604800}, {"month", 2629800}, {"year", 31557600},
    };
    for (const auto& u : units)
        if (text.compare(i, std::string(u.name).size(), u.name) == 0) return n * u.secs;
    return -1;
}

static Video from_builtin(const ytfast::VideoInfo& r) {
    Video v;
    v.id               = r.id;
    v.title            = clean(r.title);
    v.channel          = clean(r.channel);
    v.channel_id       = r.channel_id;
    v.thumbnail_url    = r.thumbnail_url;
    v.description      = clean(r.description);
    v.duration_seconds = r.duration_secs;
    v.duration         = r.duration_str.empty() ? format_duration(r.duration_secs) : r.duration_str;
    v.url              = "https://www.youtube.com/watch?v=" + r.id;
    v.is_live          = r.is_live;
    v.view_count       = r.view_count > 0 ? format_views(r.view_count) : "N/A";
    v.view_count_raw   = r.view_count;
    v.upload_date      = r.upload_date;
    return v;
}

// ── Search ────────────────────────────────────────────────────────────────────

std::vector<Video> YouTube::search(const SearchRequest& request) {
    search_ = std::make_unique<Search>();
    search_->request = request;
    search_->cursor.query = request.query;
    search_->cursor.params = ytfast::search_params(
        request.sort_by == "view_count",
        request.filter_dur == "short" ? ytfast::SearchFilter::Short
        : request.filter_dur == "long" ? ytfast::SearchFilter::Long
        : ytfast::SearchFilter::None);
    // yt-dlp's search listing has no dates to sort by.
    search_->use_ytdlp = request.backend == BackendKind::YtDlp && request.sort_by != "date";
    Log::write("search: '%s' (max %d, sort=%s, length=%s, via %s)", request.query.c_str(),
               request.count, request.sort_by.empty() ? "relevance" : request.sort_by.c_str(),
               request.filter_dur.empty() ? "any" : request.filter_dur.c_str(),
               search_->use_ytdlp ? "yt-dlp" : "ytcui-dl");
    auto videos = search_more(request.count);
    if (!videos.empty() && !search_->use_ytdlp) ytfast::yt_prefetch(videos.front().id);
    return videos;
}

std::vector<Video> YouTube::search_more(int count) {
    error_.clear();
    if (!search_ || count <= 0) return {};

    std::vector<Video> page;
    if (search_->use_ytdlp) {
        page = ytdlp_page(count);
        if (page.empty() && !error_.empty() && search_->request.failover) {
            Log::write("yt-dlp search failed (%s); using ytcui-dl", error_.c_str());
            search_->use_ytdlp = false;
            error_.clear();
        }
    }
    if (!search_->use_ytdlp) page = builtin_page(count);

    if (search_->request.sort_by == "date") {
        // The server ignores its date sort these days, so order what we have.
        auto age = [](const Video& v) {
            if (v.is_live) return 0LL;
            long long a = age_seconds(v.upload_date);
            return a < 0 ? LLONG_MAX : a;
        };
        std::stable_sort(page.begin(), page.end(),
                         [&](const Video& a, const Video& b) { return age(a) < age(b); });
    }
    Log::write("search returned %zu results%s%s", page.size(),
               error_.empty() ? "" : ": ", error_.c_str());
    return page;
}

bool YouTube::has_more() const {
    if (!search_) return false;
    if (search_->use_ytdlp) return !search_->ytdlp_done;
    return !search_->cursor.done || !search_->cursor.spare.empty();
}

std::vector<Video> YouTube::builtin_page(int count) {
    auto& client = ytfast::InnertubeClient::get_instance();
    std::vector<Video> out;
    // Loop because results already shown by yt-dlp are dropped here.
    while ((int)out.size() < count) {
        auto batch = client.search_more(search_->cursor, count - (int)out.size());
        for (const auto& r : batch)
            if (search_->seen.insert(r.id).second) out.push_back(from_builtin(r));
        if (batch.empty() || !search_->cursor.error.empty()) break;
    }
    error_ = search_->cursor.error;
    return out;
}

std::vector<Video> YouTube::ytdlp_page(int count) {
    const auto& q = search_->request;
    const std::string url = "https://www.youtube.com/results?search_query=" +
        ytfast::HttpClient::url_encode(q.query) + "&sp=" +
        ytfast::HttpClient::url_encode(search_->cursor.params);
    const int first = search_->ytdlp_offset + 1, last = search_->ytdlp_offset + count;

    std::vector<std::string> args{q.ytdlp_path, "--dump-single-json", "--flat-playlist",
                                  "--no-warnings", "--playlist-items",
                                  std::to_string(first) + ":" + std::to_string(last)};
    if (!q.cookies_file.empty())  args.insert(args.end(), {"--cookies", q.cookies_file});
    else if (!q.browser.empty())  args.insert(args.end(), {"--cookies-from-browser", q.browser});
    args.insert(args.end(), {"--", url});

    auto result = ytcui::proc::run(args, 45000);
    if (!result.ran)           { error_ = "yt-dlp not found"; return {}; }
    if (result.timed_out)      { error_ = "yt-dlp timed out"; return {}; }

    std::vector<Video> out;
    try {
        const auto root = nlohmann::json::parse(result.out);
        const auto entries = root.value("entries", nlohmann::json::array());
        for (const auto& e : entries) {
            auto text = [&](const char* key) {
                return e.contains(key) && e[key].is_string() ? e[key].get<std::string>() : std::string();
            };
            auto number = [&](const char* key) {
                return e.contains(key) && e[key].is_number() ? (long long)e[key].get<double>() : 0LL;
            };
            Video v;
            v.id = text("id");
            if (v.id.empty() || !search_->seen.insert(v.id).second) continue;
            v.title      = clean(text("title"));
            v.channel    = clean(text("channel"));
            if (v.channel.empty()) v.channel = clean(text("uploader"));
            v.channel_id = text("channel_id");
            v.url        = "https://www.youtube.com/watch?v=" + v.id;
            v.thumbnail_url    = "https://i.ytimg.com/vi/" + v.id + "/maxresdefault.jpg";
            v.duration_seconds = (int)number("duration");
            v.duration         = format_duration(v.duration_seconds);
            v.is_live          = text("live_status") == "is_live";
            v.view_count_raw   = number("view_count");
            v.view_count       = v.view_count_raw > 0 ? format_views(v.view_count_raw) : "N/A";
            out.push_back(std::move(v));
        }
        search_->ytdlp_offset = last;
        search_->ytdlp_done = (int)entries.size() < count;
    } catch (const std::exception&) {
        // No usable JSON; yt-dlp's own message is the useful part.
        std::string why = result.err.substr(0, result.err.find('\n'));
        error_ = why.empty() ? "yt-dlp gave no results" : clean(why.substr(0, 200));
    }
    return out;
}

// ── Single video ──────────────────────────────────────────────────────────────

std::optional<Video> YouTube::get_video_info(const std::string& video_id) {
    try {
        auto info = ytfast::yt_get_formats(video_id);
        if (info.id.empty() || info.title.empty()) return std::nullopt;
        Video v = from_builtin(info);
        v.is_live = info.is_live_now;   // is_live stays set on finished streams
        return v;
    } catch (const std::exception& e) {
        Log::write("[ytcui-dl] get_video_info error: %s", e.what());
        return std::nullopt;
    }
}

// ── Download ──────────────────────────────────────────────────────────────────

DownloadOutcome YouTube::download_both(const std::string& video_id,
                                        const std::string& out_dir) {
    DownloadOutcome res;
    try {
        auto info = ytfast::yt_get_formats(video_id);
        if (info.formats.empty()) { res.error = "no formats available"; return res; }

        const auto* vf = ytfast::InnertubeClient::pick_video(info.formats, 1080);
        const auto* af = ytfast::InnertubeClient::pick_audio(info.formats);
        if (!vf && !af) { res.error = "no playable formats"; return res; }

        std::string ua = info.client_ua ? info.client_ua : "";

        // Filename base from suggest_filename(), extension swapped to the
        // one we actually want (the source format's own container/codec is
        // irrelevant — StreamDownloader always produces MP4/MP3 output).
        std::string named = ytfast::Downloader::suggest_filename(info, vf ? *vf : *af);
        size_t dot = named.rfind('.');
        std::string stem = (dot == std::string::npos) ? named : named.substr(0, dot);
        std::string mp4_path = out_dir + "/" + stem + ".mp4";
        std::string mp3_path = out_dir + "/" + stem + ".mp3";

        std::string video_url = vf ? vf->url : "";
        // A video-only pick has no sound; if there's no separate audio-only
        // track either, fall back to the video URL itself only when it's
        // muxed (carries its own audio).
        std::string audio_url = af ? af->url : ((vf && vf->has_audio) ? vf->url : "");

        Log::write("[ytcui-dl] download_both: video='%s' audio='%s' -> %s / %s",
                   video_url.empty() ? "(none)" : "ok",
                   audio_url.empty() ? "(none)" : "ok",
                   mp4_path.c_str(), mp3_path.c_str());

        auto rv = ytfast::StreamDownloader::fetch(video_url, audio_url, mp4_path, ua,
                                                   /*audio_only=*/false, /*quiet=*/true);
        if (rv.ok) res.mp4_path = mp4_path;
        else Log::write("[ytcui-dl] mp4 download failed: %s", rv.error.c_str());

        ytfast::StreamDlResult ra;
        if (!audio_url.empty()) {
            ra = ytfast::StreamDownloader::fetch("", audio_url, mp3_path, ua,
                                                  /*audio_only=*/true, /*quiet=*/true);
            if (ra.ok) res.mp3_path = mp3_path;
            else Log::write("[ytcui-dl] mp3 download failed: %s", ra.error.c_str());
        }

        res.ok = rv.ok || ra.ok;
        if (!res.ok) {
            res.error = "video: " + (rv.error.empty() ? "failed" : rv.error) +
                        "; audio: " + (ra.error.empty() ? "failed" : ra.error);
        }
    } catch (const std::exception& e) {
        res.error = e.what();
        Log::write("[ytcui-dl] download_both error: %s", e.what());
    }
    return res;
}

} // namespace ytui
