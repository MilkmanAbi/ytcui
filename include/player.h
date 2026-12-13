#pragma once

#include "types.h"
#include <string>
#include <optional>
#include <vector>
#include <utility>
#include <sys/types.h>
#include "mpv_ipc.h"

namespace ytui {

// Options passed from CLI flags into the Player for a single session.
// All fields default to "off" — only explicitly passed flags change behaviour.
struct PlayerOptions {
    bool no_hardware_accel = false;  // --no-ha: disables mpv hwdec
    bool no_cache          = false;  // --no-cache: disables mpv demuxer cache (debug)
    bool verbose_mpv       = false;  // --mpv-verbose: don't silence mpv terminal output
    int  volume            = 80;     // default volume (--volume)
    int  preferred_height  = 0;      // 0 = best available; set from config_.preferred_height
    BackendKind backend    = BackendKind::YtcuiDl;  // runtime backend for every playback mode
    bool backend_auto_failover = true;
    std::string ytdlp_path = "yt-dlp";
    std::string mpv_path = "mpv";
    std::string browser;
    std::string cookies_file;        // path to cookies file for ytcui-we backend
};

class Player {
public:
    Player();
    ~Player();

    // Apply session options (call before first play())
    void set_options(const PlayerOptions& opts) {
        if (opts.volume != opts_.volume) current_volume_ = opts.volume;
        opts_ = opts;
    }
    const PlayerOptions& get_options() const { return opts_; }

    // Resolve and start a video, optionally part way in. On false, error()
    // has the reason.
    bool play(const std::string& url, const std::string& title, PlayMode mode,
              int start_seconds = 0);
    void stop();
    const std::string& error() const { return error_; }
    BackendKind backend_used() const { return backend_used_; }

    // Set once when mpv exits by itself, not after stop() or play().
    struct End {
        bool   finished = false;   // reached the end
        bool   failed   = false;   // could not play the stream
        double position = -1, duration = -1;
    };
    std::optional<End> take_end() { auto e = end_; end_.reset(); return e; }

    bool toggle_pause();
    bool is_paused() const { return paused_; }
    bool is_playing();

    // Volume control via IPC (instant, no restart)
    bool volume_up(int step = 5);
    bool volume_down(int step = 5);
    bool set_volume(int vol);
    int  get_volume() const;

    // Seeking via IPC
    bool seek_forward(double secs = 10.0);
    bool seek_backward(double secs = 10.0);
    bool seek_to(double secs);   // absolute, clamped to [0, duration]

    std::string now_playing();

    // Progress info (cached from mpv IPC; never blocks). Call tick() once per
    // UI frame to refresh the cache and keep the IPC connection alive.
    void   tick();                  // pump IPC + retry connect; per-frame
    double get_position() const;    // seconds elapsed, -1 if unknown
    double get_duration() const;    // total seconds, -1 if unknown
    bool   have_progress() const;

    static bool is_available();

    // Returns {height, label} pairs sorted high→low for the most recently
    // resolved video. Empty if resolution failed or the current video has no video formats.
    std::vector<std::pair<int, std::string>> resolution_rungs() const;

private:
    pid_t mpv_pid_ = -1;
    std::string current_title_;
    bool playing_ = false;
    bool paused_  = false;
    bool stopped_by_signal_ = false;   // paused before the IPC was up
    std::string error_;
    BackendKind backend_used_ = BackendKind::YtcuiDl;
    std::optional<End> end_;

    PlayerOptions opts_;
    MpvIPC ipc_;
    std::vector<std::pair<int, std::string>> rungs_;
    int current_volume_ = 80;

    void kill_mpv();
    void mpv_exited(int status);
};

} // namespace ytui
