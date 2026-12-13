// What plays, what plays next, and what the user is told. yt-dlp and mpv are
// shell scripts here: no network, no sound.
#include "app.h"
#include "check.h"
#include <filesystem>
#include <fstream>
#include <string>
#include <sys/stat.h>
#include <unistd.h>

using namespace ytui;
static std::string dir;

static std::string slurp(const std::string& name) {
    std::ifstream f(dir + "/" + name);
    return std::string((std::istreambuf_iterator<char>(f)), {});
}
static void script(const std::string& name, const std::string& body) {
    std::ofstream(dir + "/" + name) << "#!/bin/sh\n" << body;
    ::chmod((dir + "/" + name).c_str(), 0755);
}
static Video video(const std::string& id) {
    Video v; v.id = id; v.title = "T" + id; v.channel = "C"; v.duration_seconds = 200;
    return v;
}

namespace ytui {
struct AppTestAccess {
    App app{Theme::Default, [](const std::string&, const std::string&) { return ytcui::sb::Segments{}; }};
    AppState& s = app.state_;
    Library&  lib = app.library_;
    Config&   config = app.config_;
    Player&   player = app.player_;

    void results(std::vector<Video> v) { s.results = std::move(v); s.selected_result = 0; s.results_list_id.clear(); }
    void act(Action a) { app.execute_action(a); }
    void list_act(const std::string& id, int i, Action a) {
        s.current_playlist_id = id; s.playlist_video_idx = i; app.execute_playlist_action(a);
    }
    void end(bool finished, bool failed = false, double pos = 200, double dur = 200) {
        player.stop();
        Player::End e; e.finished = finished; e.failed = failed; e.position = pos; e.duration = dur;
        app.on_video_end(e);
    }
    std::string now() { return player.is_playing() ? s.now_playing_id : ""; }
    double resume(const std::string& id) { return app.watch_state_.resume_position(id); }
    void queue(const Video& v) { app.queue_.add(v); }
};
}
// The arguments of the mpv started by `start`. It logs them a moment after
// play() returns.
template <class F>
static std::string mpv_args(F&& start) {
    std::filesystem::remove(dir + "/mpv-args");
    start();
    for (int i = 0; i < 1000; ++i) {
        auto args = slurp("mpv-args");
        if (!args.empty() && args.back() == '\n') return args;
        ::usleep(10000);
    }
    return "";
}
static bool has(const std::string& text, const std::string& part) { return text.find(part) != std::string::npos; }

int main() {
    char temporary[] = "/tmp/ytcui-playback-XXXXXX";
    if (!::mkdtemp(temporary)) return 1;
    dir = temporary;
    for (const char* key : {"XDG_CONFIG_HOME", "XDG_DATA_HOME", "XDG_CACHE_HOME", "XDG_RUNTIME_DIR"})
        ::setenv(key, dir.c_str(), 1);
    // Ids starting with "gone" cannot be resolved.
    script("dlp", "for u; do :; done\ncase $u in *v=gone*) echo 'ERROR: Video unavailable' >&2; exit 1;; esac\n"
                  "printf '{\"url\":\"%s\"}' \"$u\"\n");
    script("mpv", "echo \"$*\" > '" + dir + "/mpv-args'\nexec sleep 60\n");

    AppTestAccess t;
    t.config.backend = BackendKind::YtDlp;
    t.config.backend_auto_failover = false;
    t.config.ytdlp_path = dir + "/dlp";
    t.config.mpv_path = dir + "/mpv";

    // A failure is reported, and does not go into the history.
    t.results({video("gone1"), video("a"), video("b")});
    t.act(Action::PlayVideo);
    CHECK(t.now().empty());
    CHECK(t.s.status_message.find("Couldn't play:") == 0);
    CHECK(t.s.status_message.find("Video unavailable") != std::string::npos);
    CHECK(t.lib.history().empty());

    t.s.selected_result = 1;
    t.act(Action::PlayVideo);
    CHECK_EQ(t.now(), std::string("a"));
    CHECK_EQ(t.s.status_message, std::string("Playing: Ta"));
    CHECK_EQ((int)t.lib.history().size(), 1);
    CHECK_EQ(t.lib.history()[0].duration_seconds, 200);

    // Closing the player stops, even with looping on, and remembers the spot.
    t.s.loop_enabled = true;
    t.end(false, false, 90);
    CHECK(t.now().empty());
    CHECK_EQ((int)t.resume("a"), 90);

    // Looping repeats what was playing, as it was playing, from the start.
    CHECK(has(mpv_args([&] { t.act(Action::PlayVideo); }), "--start=90"));
    CHECK(t.s.status_message.find("(from 1:30)") != std::string::npos);
    t.s.selected_result = 2;
    const std::string again = mpv_args([&] { t.end(true); });
    CHECK_EQ(t.now(), std::string("a"));
    CHECK(t.s.play_mode == PlayMode::Video);
    CHECK(has(again, "v=a") && !has(again, "--start"));
    t.s.loop_enabled = false;

    // The queue goes first, and carries on after a failed item.
    t.queue(video("gone2"));
    t.queue(video("q"));
    t.end(true);
    CHECK_EQ(t.now(), std::string("q"));
    t.end(true);
    CHECK(t.now().empty());

    // A playlist moves on, skips what is gone, and wraps around.
    const std::string list = t.lib.create_playlist("list");
    for (const char* id : {"p1", "gone3", "p2"}) t.lib.add_to_playlist(list, id, id, "c", "c");
    t.list_act(list, 0, Action::PlayAudio);
    CHECK_EQ(t.now(), std::string("p1"));
    t.end(true);
    CHECK_EQ(t.now(), std::string("p2"));
    CHECK(t.s.play_mode == PlayMode::Audio);
    t.queue(video("q2"));            // a queued video in between
    t.end(true);
    CHECK_EQ(t.now(), std::string("q2"));
    t.end(true);
    CHECK_EQ(t.now(), std::string("p1"));
    t.config.loop_playlist = false;
    t.end(true);
    CHECK(t.now().empty());
    t.config.loop_playlist = true;

    // Nothing in it plays: stop trying instead of going round forever.
    const std::string dead = t.lib.create_playlist("dead");
    for (const char* id : {"gone4", "gone5"}) t.lib.add_to_playlist(dead, id, id, "c", "c");
    t.list_act(dead, 0, Action::PlayAudio);
    t.end(false, true, -1, -1);
    CHECK(t.now().empty());

    // Playing a search result leaves the playlist.
    t.list_act(list, 0, Action::PlayAudio);
    t.results({video("b")});
    t.act(Action::PlayAudio);
    t.end(true);
    CHECK(t.now().empty());

    // Volume carries over to the next video.
    t.player.volume_down(50);
    CHECK(has(mpv_args([&] { t.act(Action::PlayAudio); }), "--volume=30"));

    t.player.stop();
    YouTube::shutdown();
    std::filesystem::remove_all(dir);
    return tst::finish("playback");
}
