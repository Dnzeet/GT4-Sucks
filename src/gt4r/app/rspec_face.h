#pragma once

// The R-Spec Menu and its pages on the game's own menus (menu/rspec_page.h, docs/specs/rspec-menu-pages.md): one menu runtime for
// all of them, with the disc's pictures, fonts and sounds, its painter, keys and pointer. The screens stay what they are: each gives
// its rows (app/page.h) or its tiles, and is told what the player did with them.

#include "gt4r/app/app.h"
#include "gt4r/app/car_icon.h"
#include "gt4r/app/menu_painter.h"
#include "gt4r/app/page.h"
#include "gt4r/menu/lobby_page.h"

#include <array>
#include <deque>
#include <functional>
#include <memory>
#include <string>
#include <vector>

namespace gt4r {

// A text of the app's with its prompts ("{Select}") as words, for the disc's fonts.
std::string plain_prompts(std::string text);

// The runtime, kept while any screen that shows itself on it is open.
class RspecFace {
public:
    struct Act {
        std::string list;
        int index = -1;
        std::string verb;
        int arg = 0;
    };
    // Whether this disc's pages may be tried: Spec II's pictures, and it has not failed before ($GT4R_RSPEC_PAGES=0: never).
    static bool wanted(App& app);
    // The one that runs, or a new one that starts at `view` (its error() may be set).
    static std::shared_ptr<RspecFace> open(App& app, const menu::LobbyView& view);
    static std::shared_ptr<RspecFace> running();

    explicit RspecFace(App& app, const menu::LobbyView& view);

    // `keys`: the page has the pad, the pointer and the keyboard (false while a text is typed or a question is open).
    void update(App& app, double dt, menu::LobbyView view, bool keys);
    void render(App& app, Ui& ui);
    // Why the pages cannot go on ("" while they can): the app's own drawing takes over.
    const std::string& error() const { return error_; }
    std::vector<Act> take_acts() { return std::exchange(acts_, {}); }
    // What a screen draws in its page's places ("aside", "graph"), in the app's units; set while it draws.
    using Paint = std::function<void(App& app, Ui& ui, const std::string& place, const gt3r::UiRect& at)>;
    void render(App& app, Ui& ui, const Paint& paint) { paint_ = &paint, render(app, ui), paint_ = nullptr; }

private:
    struct Track { // a slider of the rows, or a hint, where it was last drawn
        gt3r::UiRect r;
        int row = -1;
    };
    void check(App& app);
    void steps(App& app, int count, bool keys);
    bool own_pointer(App& app); // what the pointer did on the sliders and the hints: true when it was theirs
    void picture(const menu::LiveWidget& face, const SDL_FRect& at);

    menu::LobbyPage page_; // (outlives the menus)
    std::unique_ptr<menu::Runtime> menus_;
    std::unique_ptr<MenuPainter> painter_;
    const Disc* disc_ = nullptr;
    std::vector<Act> acts_;
    std::vector<Track> tracks_, hints_;
    int dragging_ = -1;
    Ui* ui_ = nullptr; // while drawn
    App* app_ = nullptr;
    const Paint* paint_ = nullptr;
    CarIcon icon_;
    double time_ = 0;
    u64 updated_ = 0; // SDL_GetTicks() of the last update
    std::string error_;
};

// One screen's page of it.
class NativePage {
public:
    // What is shown round the rows.
    struct Look {
        std::string place;   // which page it is: another one comes with the game's page change
        std::string title, side, window; // over the page, its right, the window's bar
        std::string empty;   // when there are no rows
        std::string help;    // the line of help, for a selected row that has none
        std::string back = "Back";
        std::vector<std::string> tabs;
        int tab = 0;
        std::string message;
        bool bad = false;
        std::string typing, typed;            // a text being typed: what, and so far
        std::string work, work_title = "Please wait", work_hint; // work the player waits for
        float work_part = 0;
        std::string car;     // a car's icon at the top (its label)
        // A window beside the rows, for `paint` with place "aside": a car's (its name, lines and bars, 0 .. 1, -1 none) or, `over`, one
        // only while a row is on. `graph`: a place under the first three rows, for `paint` with "graph".
        struct Aside {
            bool shown = false, over = false;
            std::string name;
            std::vector<std::string> lines;
            std::array<float, 4> bars{-1, -1, -1, -1};
        } aside;
        bool graph = false;
        RspecFace::Paint paint;
        std::vector<std::pair<std::string, std::string>> hints; // more of them: "{Select|Delete}", what it does
    };
    struct Did {
        bool changed = false, back = false;
        int tab = -1;                 // the tab asked for
        bool select = false, start = false; // on the selected row
    };

    // Whether the pages are the game's now (as last found by ready()).
    static bool on();
    static bool ready(App& app);
    // Whether this frame has no page to show yet (it loads in the screen's first update): the picture before it stays. Taken once.
    static bool take_blank();

    // The rows drawn and used; `keys` as RspecFace's. Only while ready().
    Did update(App& app, double dt, const Look& look, PageRows& rows, bool keys = true);
    // A view of the screen's own (the menu's tiles).
    std::vector<RspecFace::Act> update(App& app, double dt, menu::LobbyView view, bool keys = true);
    void render(App& app, Ui& ui);

private:
    std::shared_ptr<RspecFace> face_;
    std::string key_;                      // the page and tab last shown
    int page_ = 0, focus_ = -1, moved_ = 0; // their numbers; the row the page's cursor is on
    std::string message_; // the last one, and when it was first shown
    u64 message_at_ = 0;
    RspecFace::Paint paint_;
    std::deque<RspecFace::Act> left_;      // what the player did that is still to be done
};

} // namespace gt4r
