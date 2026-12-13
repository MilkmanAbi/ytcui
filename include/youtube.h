#pragma once

#include "types.h"
#include <memory>
#include <string>
#include <vector>
#include <optional>

namespace ytui {

// Result of a combined MP4+MP3 download (see YouTube::download_both).
struct DownloadOutcome {
    bool        ok = false;         // true if at least one file was produced
    std::string mp4_path;           // set iff the MP4 was produced
    std::string mp3_path;           // set iff the MP3 was produced
    std::string error;
};

struct SearchRequest {
    std::string query;
    int         count = 15;
    std::string sort_by;        // "" / "relevance", "date", "view_count"
    std::string filter_dur;     // "" (any), "short" (<4 min), "long" (>20 min)

    // yt-dlp searches with yt-dlp; the other two use the built-in client.
    BackendKind backend = BackendKind::YtcuiDl;
    bool        failover = true;        // use the built-in client if yt-dlp fails
    std::string ytdlp_path = "yt-dlp";
    std::string browser;                // for --cookies-from-browser
    std::string cookies_file;
};

class YouTube {
public:
    YouTube();
    ~YouTube();

    // Run a search. Blocks on the network. Fewer results than asked for means
    // YouTube had no more, or error() says what went wrong.
    std::vector<Video> search(const SearchRequest& request);

    // The next `count` results of the last search, never repeating one.
    std::vector<Video> search_more(int count);
    bool has_more() const;
    const std::string& error() const { return error_; }

    // Metadata for one video, for links that skip the search.
    std::optional<Video> get_video_info(const std::string& video_id);

    static bool is_available();

    // Stop any background work (prefetch worker) before process teardown.
    static void shutdown();
    static bool configure_cookies(const std::string& path);

    // Download both an MP4 (best available video+audio, muxed) and an MP3
    // (audio only) for a video into out_dir. BLOCKING — this does real
    // network I/O and shells out to ffmpeg to mux/transcode; call it from a
    // separate process (see main.cpp's --internal-download), never from the
    // UI thread.
    static DownloadOutcome download_both(const std::string& video_id,
                                          const std::string& out_dir);

private:
    struct Search;
    std::unique_ptr<Search> search_;
    std::string error_;

    std::vector<Video> builtin_page(int count);
    std::vector<Video> ytdlp_page(int count);
};

// "3 days ago", "Streamed 2 weeks ago" -> seconds. -1 if it isn't an age.
long long age_seconds(const std::string& text);

} // namespace ytui
