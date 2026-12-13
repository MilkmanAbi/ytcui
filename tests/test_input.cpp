// Where keys go. Mouse events need a terminal, so only the geometry they share
// with the renderer is checked here.
#include "check.h"
#include "config.h"
#include "home_layout.h"
#include "input.h"
#include <curses.h>

using namespace ytui;

int main() {
    Config::KeyBindings keys;
    InputHandler input;
    input.set_keybindings(&keys);
    auto state = [] {
        AppState s;
        s.term_w = 80; s.term_h = 24;
        s.playlist_names = {"+ Create new playlist", "a", "b", "c"};
        s.playlist_video_count = 3;
        s.active_tab = Tab::Playlists;
        return s;
    };

    // Global keys reach the playlist panels, and Escape always goes one out.
    for (Panel p : {Panel::PlaylistList, Panel::PlaylistView, Panel::PlaylistActions}) {
        AppState s = state();
        s.focus = p; s.is_playing = true;
        input.handle(' ', s);  CHECK_EQ(s.status_message, std::string("__PAUSE_TOGGLE__"));
        input.handle('+', s);  CHECK_EQ(s.status_message, std::string("__VOLUME_UP__"));
        input.handle('?', s);  CHECK(s.focus == Panel::Shortcuts);
        input.handle('x', s);  CHECK(s.focus == p && !s.show_shortcuts);
        input.handle(0x11, s); CHECK(s.focus == Panel::QueueView);
        input.handle(27, s);   CHECK(s.focus == p && !s.show_queue);
        input.handle(27, s);
        CHECK(s.focus == (p == Panel::PlaylistActions ? Panel::PlaylistView
                        : p == Panel::PlaylistView    ? Panel::PlaylistList : Panel::Tabs));
        s.focus = p;
        input.handle('q', s);  CHECK(!s.running);
    }

    // An empty playlist has no action menu to open.
    AppState s = state();
    s.focus = Panel::PlaylistView; s.playlist_video_count = 0;
    input.handle('\n', s);
    CHECK(s.focus == Panel::PlaylistView);

    // "New playlist" from the list is not "add this video to a new playlist".
    s = state();
    s.focus = Panel::PlaylistList; s.new_playlist_for_video = true;
    keys.new_playlist = 'N'; keys.scroll_down = 'x';
    input.handle('n', s); CHECK(s.focus == Panel::PlaylistList);
    input.handle('x', s); CHECK_EQ(s.selected_playlist, 1);
    input.handle('N', s); CHECK(s.focus == Panel::NewPlaylist && !s.new_playlist_for_video);
    for (char c : std::string("qNx?")) input.handle(c, s);
    CHECK_EQ(s.new_playlist_name, std::string("qNx?"));
    input.handle(27, s);  CHECK(s.focus == Panel::PlaylistList);

    // Typing a query is never a shortcut.
    s = state(); s.focus = Panel::Search;
    for (char c : std::string("mqsr /?")) input.handle(c, s);
    CHECK_EQ(s.search_query, std::string("mqsr /?"));
    CHECK(s.running && s.status_message.empty());

    // 'm' asks for more, in both layouts.
    s = state(); s.active_tab = Tab::Results; s.focus = Panel::Results; s.results.resize(3);
    input.handle('m', s); CHECK_EQ(s.status_message, std::string("__MORE_RESULTS__"));
    s.status_message.clear(); s.ui_mode = 1; s.stream_screen = (int)StreamScreen::Browse;
    input.handle('m', s); CHECK_EQ(s.status_message, std::string("__MORE_RESULTS__"));

    // Scrolling keeps the selection on screen and never runs past the end.
    CHECK_EQ(scroll_to(0, 5, 10, 40), 0);
    CHECK_EQ(scroll_to(0, 10, 10, 40), 1);
    CHECK_EQ(scroll_to(20, 5, 10, 40), 5);
    CHECK_EQ(scroll_to(39, 39, 10, 40), 30);
    CHECK_EQ(scroll_to(7, 0, 10, 3), 0);
    CHECK_EQ(scroll_to(0, 0, 10, 0), 0);
    s = state();
    s.actions.resize(17);
    for (int i = 0; i < 17; ++i) {
        s.selected_action = i;
        CHECK(i >= first_action(s) && i < first_action(s) + action_rows(s));
    }
    for (Tab tab : {Tab::Library, Tab::Playlists, Tab::Feed, Tab::History})
        for (int h = 12; h < 60; ++h) {
            s.active_tab = tab; s.term_h = h;
            const auto l = home_layout(s);
            CHECK(l.rows >= 1 && l.split > 0 && l.split < s.term_w);
            if (h >= 16) CHECK(l.first_row + l.rows * l.row_height <= h - 4 - 1);
        }
    return tst::finish("input");
}
