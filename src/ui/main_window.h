// Top-level UI controller. Owns the platform Window, the widget tree, and
// dispatches input/paint events.
#pragma once

#include "../db/database.h"
#include "../platform/platform.h"
#include "menu_bar.h"
#include "splitter.h"
#include "tab_view.h"
#include "tree_view.h"
#include "widget.h"

#include <memory>

namespace pancakes::db { class ConnectionManager; }

namespace pancakes::ui {

class TextEdit;
class ResultsGrid;

// A single query tab: a vertical splitter containing the SQL editor on top and
// a results grid on the bottom. Multiple of these live in the right-side
// TabView.
class QueryTab : public Splitter {
public:
    explicit QueryTab(db::ConnectionManager* mgr);
    void set_active_connection(const std::string& id);
    const std::string& active_connection_id() const { return active_id_; }
    TextEdit* editor() const { return editor_; }
    ResultsGrid* results() const { return grid_; }
    void run_current_statement();

private:
    db::ConnectionManager* mgr_;
    TextEdit* editor_ = nullptr;
    ResultsGrid* grid_ = nullptr;
    std::string active_id_;
};

class MainWindow final : public WindowDelegate, public Widget::Host {
public:
    MainWindow(std::unique_ptr<Window> win,
               db::ConnectionManager* manager);
    ~MainWindow() override;

    void initialize();

    // WindowDelegate.
    void on_paint(DrawContext& ctx, const Rect& dirty) override;
    void on_resize(int w, int h) override;
    void on_mouse_down(const MouseEvent& e) override;
    void on_mouse_up(const MouseEvent& e) override;
    void on_mouse_move(const MouseEvent& e) override;
    void on_mouse_scroll(const MouseEvent& e) override;
    void on_mouse_leave() override;
    void on_key_down(const KeyEvent& e) override;
    void on_text_input(const std::string& utf8) override;
    void on_focus_changed(bool focused) override;
    bool on_close() override;

    // Widget::Host.
    void invalidate(Widget* w) override;
    void set_focus(Widget* w) override;
    Widget* focus() const override { return focused_; }
    void set_cursor(CursorType c) override;
    Window* window() override { return window_.get(); }
    void capture_mouse(Widget* w) override { mouse_capture_ = w; }
    void release_mouse(Widget* w) override { if (mouse_capture_ == w) mouse_capture_ = nullptr; }

private:
    Widget* hit_test_at(Point root_p);
    Point translate_to_widget(Widget* w, Point root_p);
    void rebuild_schema_tree();
    void show_connection_dialog(const db::ConnectionProfile& seed);
    void close_dialog();
    void on_active_connection_changed(const std::string& id);
    void open_new_query_tab();
    void run_current();
    void refresh_menu();

    std::unique_ptr<Window> window_;
    db::ConnectionManager* manager_;

    // Root widget for the main UI (menubar + horizontal splitter).
    std::unique_ptr<Widget> root_;
    MenuBar* menu_bar_ = nullptr;
    Splitter* main_split_ = nullptr;
    TreeView* schema_tree_ = nullptr;
    TabView* tabs_ = nullptr;

    // Optional dialog overlay.
    std::unique_ptr<Widget> dialog_;

    Widget* focused_ = nullptr;
    Widget* mouse_capture_ = nullptr;
    Widget* hover_ = nullptr;
    bool    mouse_down_ = false;

    std::string active_id_;
};

}  // namespace pancakes::ui
