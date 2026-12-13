#include "check.h"
#include "config.h"
#include "library.h"
#include "thumbs.h"
#include "core/proc.h"
#include <filesystem>
#include <fstream>
#include <chrono>
#include <csignal>
#include <sys/resource.h>
#include <sys/wait.h>

int main() {
    char temporary[] = "/tmp/ytcui-runtime-XXXXXX";
    auto directory = ::mkdtemp(temporary);
    if (!directory) return 1;
    std::string dir = std::string(directory) + "/quote ' and spaces";
    std::filesystem::create_directories(dir);
    for (const char* key : {"XDG_CONFIG_HOME", "XDG_DATA_HOME", "XDG_CACHE_HOME"}) setenv(key, dir.c_str(), 1);
    auto start = std::chrono::steady_clock::now();
    auto result = ytcui::proc::run({"/bin/sh", "-c", "exec 1>&- 2>&-; sleep 2"}, 100);
    CHECK(result.ran && result.timed_out);
    CHECK(std::chrono::steady_clock::now() - start < std::chrono::seconds(1));
    auto normal = ytcui::proc::run({"/bin/sh", "-c", "printf out; printf err >&2; exit 4"}, 1000);
    CHECK(normal.exit_code == 4 && normal.out == "out" && normal.err == "err");
    ytui::Config a;
    a.backend = ytui::BackendKind::YtcuiWe; a.cookies_file = "/fixture/cookies";
    a.sponsorblock = false; a.resume_playback = false; a.preferred_height = 720;
    a.backend_auto_failover = false; a.loop_video = true; a.streamlined_loop = false;
    a.loop_playlist = false; a.autoplay = "off"; a.sleep_seconds = 34;
    a.keys.timer = 0x15; a.keys.more_results = 'M'; a.set_max_results(50); a.save();
    ytui::Config b; b.load();
    CHECK(b.backend == a.backend && b.cookies_file == a.cookies_file);
    CHECK(!b.sponsorblock && !b.resume_playback && b.preferred_height == 720);
    CHECK(!b.backend_auto_failover && b.loop_video && !b.streamlined_loop);
    CHECK(!b.loop_playlist && b.autoplay == "off" && b.sleep_seconds == 34 && b.keys.timer == 0x15);
    CHECK(b.keys.more_results == 'M' && b.max_results == 50);
    for (int bad : {0, -5}) { b.set_max_results(bad); CHECK(b.max_results == 15); }
    b.set_max_results(100000); CHECK(b.max_results == 200);
    ytui::Library library; library.load(); library.toggle_bookmark("old", "keep", "fixture", "fixture");
    const std::string path = ytui::Library::data_dir() + "/library.json";
    std::ifstream before_file(path); std::string before((std::istreambuf_iterator<char>(before_file)), {});
    pid_t child = fork();
    if (child == 0) {
        signal(SIGXFSZ, SIG_IGN);
        rlimit limit{256,256}; setrlimit(RLIMIT_FSIZE, &limit);
        library.toggle_bookmark("new", std::string(4000, 'X'), "fixture", "fixture");
        _exit(library.take_save_error().empty() ? 1 : 0);
    }
    int status = 0; waitpid(child, &status, 0);
    CHECK(WIFEXITED(status) && WEXITSTATUS(status) == 0);
    std::ifstream after_file(path); std::string after((std::istreambuf_iterator<char>(after_file)), {});
    CHECK(before == after); CHECK(nlohmann::json::parse(after).size() == 1);

    // A damaged file is copied before anything can overwrite it.
    auto slurp = [](const std::string& p) { std::ifstream f(p); return std::string((std::istreambuf_iterator<char>(f)), {}); };
    auto spit = [](const std::string& p, const std::string& text) { std::ofstream(p) << text; };
    const std::string cut = after.substr(0, after.size() - 20);
    spit(path, cut);
    ytui::Library damaged; damaged.load();
    CHECK(damaged.take_load_error().find("library.json is damaged") == 0);
    damaged.toggle_bookmark("new", "title", "c", "c");
    CHECK(slurp(path + ".broken") == cut);
    // One bad entry does not take the good ones with it.
    const std::string mixed = R"([{"id":"a","title":"A"},{"id":7},"junk",{"id":"b","title":"B"}])";
    spit(path, mixed);
    ytui::Library partial; partial.load();
    CHECK_EQ((int)partial.saved_videos().size(), 2);
    CHECK(!partial.take_load_error().empty() && slurp(path + ".broken") == mixed);
    spit(path, "[]");
    ytui::Library fine; fine.load();
    CHECK(fine.take_load_error().empty());
    // Invalid UTF-8 must not throw out of a save.
    fine.toggle_bookmark("bad", "caf\xe9 \xed\xa0\x80", "c", "c");
    CHECK(fine.take_save_error().empty() && nlohmann::json::accept(slurp(path)));

    const std::string conf = ytui::Config::config_dir() + "/config.json", dots = dir + "/dots.json";
    std::filesystem::remove(conf);
    spit(dots, "{ \"theme\": \"nord\", // comment\n \"max_results\": 33 }");
    std::filesystem::create_symlink(dots, conf);
    ytui::Config linked; linked.load();
    CHECK(linked.load_error.empty() && linked.theme_name == "nord" && linked.max_results == 33);
    linked.max_results = 34; linked.save();
    CHECK(std::filesystem::is_symlink(conf));
    CHECK(slurp(dots).find("\"max_results\": 34") != std::string::npos);
    // One typo must not cost the rest of the file.
    const std::string typed = "{\n \"theme\": \"nord\",\n}\n";
    spit(dots, typed);
    ytui::Config typo; typo.load();
    CHECK(typo.load_error.find("mistake near line 3,") != std::string::npos);
    typo.max_results = 99; typo.save();
    CHECK(slurp(dots) == typed);
    spit(dots, "");
    ytui::Config blank; blank.load(); blank.save();
    CHECK(blank.load_error.empty() && nlohmann::json::accept(slurp(dots)));
    std::string bin = dir + "/bin"; std::filesystem::create_directories(bin);
    std::string marker = std::string(directory) + "/injection-marker";
    // A curl that fails for "maxres" urls, stalls for "slow" ones, and otherwise
    // writes 2000 bytes. Every start is logged.
    const std::string starts = dir + "/starts";
    {
        std::ofstream f(bin + "/curl");
        f << "#!/bin/sh\nwhile [ $# -gt 0 ]; do [ \"$1\" = -o ] && out=$2; url=$1; shift; done\n"
             "echo \"$url\" >> \"" << starts << "\"\n"
             "case $url in *maxres*) exit 22 ;; *slow*) printf x > \"$out\"; exec sleep 30 ;; esac\n"
             "/bin/dd if=/dev/zero of=\"$out\" bs=1000 count=2 2>/dev/null || /usr/bin/dd if=/dev/zero of=\"$out\" bs=1000 count=2 2>/dev/null\n";
    }
    chmod((bin + "/curl").c_str(), 0755);
    const std::string old_path = getenv("PATH");
    setenv("PATH", (bin + ":" + old_path).c_str(), 1);
    using ytui::Thumbnails;
    auto settle = [] { for (int i = 0; i < 400 && !Thumbnails::idle(); ++i) { Thumbnails::pump(); usleep(10000); } };
    auto count_starts = [&] { std::ifstream f(starts); int n = 0; for (std::string l; std::getline(f, l);) ++n; return n; };
    // Another child that has already exited must still be there for its owner.
    const pid_t other = fork();
    if (other == 0) _exit(7);
    Thumbnails::want({{"fixture", "https://fixture.invalid/x'; touch " + marker + "; #"},
                      {"smallonly", ""}, {"../../escape", ""}});
    settle();
    CHECK(Thumbnails::idle());
    CHECK(!std::filesystem::exists(marker));
    CHECK(Thumbnails::is_cached("fixture"));
    CHECK(Thumbnails::is_cached("smallonly"));    // through the smaller size
    CHECK_EQ(count_starts(), 3);
    CHECK(waitpid(other, &status, 0) == other && WIFEXITED(status) && WEXITSTATUS(status) == 7);
    // Never more than four at once, and nothing half written left behind.
    std::vector<std::pair<std::string, std::string>> many;
    for (int i = 0; i < 50; ++i) many.push_back({"many" + std::to_string(i), "https://slow.invalid/"});
    Thumbnails::want(many);
    const int full = 3 + (int)Thumbnails::kMaxDownloads;
    for (int i = 0; i < 1000 && count_starts() < full; ++i) { Thumbnails::pump(); usleep(10000); }
    for (int i = 0; i < 20; ++i) { Thumbnails::pump(); usleep(10000); }
    CHECK_EQ(count_starts(), full);
    CHECK(!Thumbnails::is_cached("many0"));
    Thumbnails::cancel();
    CHECK(Thumbnails::idle());
    int files = 0;
    for (const auto& e : std::filesystem::directory_iterator(Thumbnails::cache_dir())) { (void)e; ++files; }
    CHECK_EQ(files, 2);
    CHECK(ytui::Thumbnails::thumb_path("../../escape").empty());
    CHECK(ytui::Thumbnails::thumb_path("fixture").find(dir) == 0);
    std::filesystem::remove_all(directory);
    return tst::finish("runtime regressions");
}
