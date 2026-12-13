#pragma once
// Where the rows of the Library, Feed, History and Playlists tabs are. Shared
// so that drawing, scrolling and mouse clicks cannot disagree.
#include "types.h"
#include <algorithm>

namespace ytui {

struct HomeLayout {
    int split;        // first column of the right-hand panel
    int first_row;    // screen row of the first item
    int rows;         // items that fit
    int row_height;   // screen rows per item
};

inline HomeLayout home_layout(const AppState& s) {
    const int top = 6, bottom = s.term_h - (s.show_status_bar ? 4 : 1);
    HomeLayout l;
    l.split = std::min(std::max(10, s.term_w / 2), s.term_w - 4);
    const bool has_header = s.active_tab == Tab::History || s.active_tab == Tab::Playlists;
    l.first_row  = top + (has_header ? 3 : 2);
    l.row_height = s.active_tab == Tab::Feed ? 2 : 1;
    l.rows       = std::max(1, (bottom - 1 - l.first_row) / l.row_height);   // last row is the hint
    return l;
}

// The scroll offset that keeps `selected` in view, moving as little as possible.
inline int scroll_to(int scroll, int selected, int rows, int count) {
    if (selected >= scroll + rows) scroll = selected - rows + 1;
    if (selected < scroll)         scroll = selected;
    return std::clamp(scroll, 0, std::max(0, count - rows));
}

// First visible entry of an action menu, and how many fit.
inline int action_rows(const AppState& s) {
    return std::max(1, s.term_h - (s.show_status_bar ? 4 : 1) - 6 - 1);
}
inline int first_action(const AppState& s) {
    return scroll_to(0, s.selected_action, action_rows(s), (int)s.actions.size());
}

} // namespace ytui
