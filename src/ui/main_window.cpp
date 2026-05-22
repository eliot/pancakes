#include "main_window.h"

#include "../db/connection_manager.h"
#include "../db/sql_lexer.h"
#include "../util/log.h"
#include "connection_dialog.h"
#include "results_grid.h"
#include "text_edit.h"

#include <cstdio>

namespace pancakes::ui {

// =============================================================================
// QueryTab
// =============================================================================

QueryTab::QueryTab(db::ConnectionManager* mgr)
    : Splitter(SplitterOrientation::Vertical, 280),
      mgr_(mgr) {

    auto edit = std::make_unique<TextEdit>();
    editor_ = edit.get();
    editor_->set_text("-- Welcome to Pancakes\n"
                      "-- Open or create a connection on the toolbar above,\n"
                      "-- then write SQL here and press Cmd/Ctrl+Enter to run.\n\n"
                      "SELECT 'pancakes' AS app, 1 AS version;\n");
    editor_->set_on_run([this]() { run_current_statement(); });
    set_first(std::move(edit));

    auto grid = std::make_unique<ResultsGrid>();
    grid_ = grid.get();
    grid_->set_status("Ready");
    set_second(std::move(grid));
}

void QueryTab::set_active_connection(const std::string& id) {
    active_id_ = id;
}

void QueryTab::run_current_statement() {
    if (active_id_.empty() || !mgr_) {
        grid_->set_status("No active connection — pick one in the toolbar");
        return;
    }
    db::Connection* conn = mgr_->connection_for(active_id_);
    if (!conn) {
        std::string err;
        conn = mgr_->open(active_id_, err);
        if (!conn) {
            db::ResultSet rs;
            rs.error = err;
            grid_->set_result(rs);
            return;
        }
    }
    std::string sql = editor_->current_statement_or_selection();
    if (sql.empty()) {
        grid_->set_status("Nothing to run");
        return;
    }
    db::ResultSet rs = conn->execute(sql);
    grid_->set_result(rs);
}

// =============================================================================
// MainWindow
// =============================================================================

MainWindow::MainWindow(std::unique_ptr<Window> win,
                       db::ConnectionManager* manager)
    : window_(std::move(win)), manager_(manager) {}

MainWindow::~MainWindow() = default;

void MainWindow::initialize() {
    window_->set_delegate(this);

    // Root container.
    class RootWidget : public Widget {
    public:
        void draw(DrawContext& ctx, const Rect& clip) override {
            ctx.fill_rect(bounds(), theme().bg);
        }
    };
    auto root = std::make_unique<RootWidget>();
    root_ = std::move(root);
    root_->set_host(this);

    auto mb = std::make_unique<MenuBar>();
    menu_bar_ = mb.get();
    root_->add_child(std::move(mb));

    auto main_split = std::make_unique<Splitter>(SplitterOrientation::Horizontal, 260);
    main_split_ = main_split.get();
    root_->add_child(std::move(main_split));

    auto tree = std::make_unique<TreeView>();
    schema_tree_ = tree.get();
    schema_tree_->set_on_expand_lazy([this](int id) {
        if (active_id_.empty()) return;
        db::Connection* c = manager_->connection_for(active_id_);
        if (!c) return;
        const auto& items = schema_tree_->items();
        if (id < 0 || id >= (int)items.size()) return;
        db::SchemaNode hint;
        hint.kind = items[id].kind;
        hint.name = items[id].label;
        auto kids = c->expand_schema_node(hint);
        for (const auto& k : kids) {
            ui::TreeItem ti;
            ti.label = k.name;
            ti.detail = k.detail;
            ti.kind = k.kind;
            ti.has_children = !k.children.empty();
            schema_tree_->add_item(id, ti);
        }
        schema_tree_->invalidate_visible();
    });
    schema_tree_->set_on_activate([this](int id) {
        const auto& items = schema_tree_->items();
        if (id < 0 || id >= (int)items.size()) return;
        if (items[id].kind == "table" || items[id].kind == "view") {
            // Insert a SELECT * FROM <name> LIMIT 100 in the active editor.
            if (tabs_ && tabs_->active() >= 0) {
                auto* tab = static_cast<QueryTab*>(tabs_->tab_content(tabs_->active()));
                std::string sql = "SELECT * FROM \"" + items[id].label + "\" LIMIT 100;";
                tab->editor()->set_text(sql);
                tab->run_current_statement();
            }
        }
    });
    main_split_->set_first(std::move(tree));

    auto tabs = std::make_unique<TabView>();
    tabs_ = tabs.get();
    main_split_->set_second(std::move(tabs));

    // Toolbar callbacks.
    menu_bar_->set_on_new_connection([this]() {
        db::ConnectionProfile p;
        p.driver = db::DriverKind::SQLite;
        show_connection_dialog(p);
    });
    menu_bar_->set_on_change_connection([this](const std::string& id) {
        on_active_connection_changed(id);
    });
    menu_bar_->set_on_run([this]() { run_current(); });
    menu_bar_->set_on_new_tab([this]() { open_new_query_tab(); });

    refresh_menu();
    open_new_query_tab();

    Size sz = window_->content_size();
    on_resize((int)sz.w, (int)sz.h);
    window_->show();
}

void MainWindow::refresh_menu() {
    std::vector<std::pair<std::string, std::string>> entries;
    for (const auto& p : manager_->profiles()) {
        entries.emplace_back(p.name, p.id);
    }
    menu_bar_->set_connections(entries);
    if (!active_id_.empty()) menu_bar_->set_active_connection(active_id_);
}

void MainWindow::open_new_query_tab() {
    auto tab = std::make_unique<QueryTab>(manager_);
    tab->set_active_connection(active_id_);
    char title[32];
    std::snprintf(title, sizeof(title), "Query %d", tabs_->tab_count() + 1);
    int idx = tabs_->add_tab(title, std::move(tab));
    tabs_->set_active(idx);
    invalidate(root_.get());
}

void MainWindow::run_current() {
    if (!tabs_ || tabs_->active() < 0) return;
    auto* tab = static_cast<QueryTab*>(tabs_->tab_content(tabs_->active()));
    tab->run_current_statement();
    invalidate(root_.get());
}

void MainWindow::on_active_connection_changed(const std::string& id) {
    active_id_ = id;
    if (id.empty()) {
        schema_tree_->clear();
        return;
    }
    std::string err;
    db::Connection* c = manager_->open(id, err);
    if (!c) {
        PLOG_ERROR("Failed to open connection: ", err);
        schema_tree_->clear();
        ui::TreeItem ti;
        ti.label = std::string("Error: ") + err;
        ti.kind = "error";
        schema_tree_->add_root(ti);
        return;
    }
    rebuild_schema_tree();
    if (tabs_) {
        for (int i = 0; i < tabs_->tab_count(); ++i) {
            auto* t = static_cast<QueryTab*>(tabs_->tab_content(i));
            t->set_active_connection(id);
        }
    }
}

void MainWindow::rebuild_schema_tree() {
    schema_tree_->clear();
    if (active_id_.empty()) return;
    db::Connection* c = manager_->connection_for(active_id_);
    if (!c) return;
    db::SchemaNode root = c->load_schema(/*lazy=*/true);

    // Convert recursively into TreeView items.
    std::function<void(int, const db::SchemaNode&)> add =
        [&](int parent, const db::SchemaNode& node) {
            ui::TreeItem ti;
            ti.label = node.name;
            ti.detail = node.detail;
            ti.kind = node.kind;
            ti.has_children = !node.children.empty() || node.is_lazy;
            ti.lazy = node.is_lazy;
            ti.expanded = (parent < 0);  // expand root
            int id = parent < 0 ? schema_tree_->add_root(ti)
                                : schema_tree_->add_item(parent, ti);
            for (const auto& c2 : node.children) add(id, c2);
        };
    add(-1, root);
    schema_tree_->invalidate_visible();
}

void MainWindow::show_connection_dialog(const db::ConnectionProfile& seed) {
    auto dlg = std::make_unique<ConnectionDialog>(seed,
        [this](const db::ConnectionProfile& p, bool test_only) {
            // Try to open it.
            db::ConnectionProfile copy = p;
            std::string id = manager_->upsert(copy);
            std::string err;
            db::Connection* c = manager_->open(id, err);
            if (!c) {
                if (auto* d = dynamic_cast<ConnectionDialog*>(dialog_.get()))
                    d->set_status(err, true);
                return;
            }
            if (test_only) {
                if (auto* d = dynamic_cast<ConnectionDialog*>(dialog_.get()))
                    d->set_status("Connection OK", false);
                return;
            }
            active_id_ = id;
            close_dialog();
            refresh_menu();
            on_active_connection_changed(id);
        },
        [this]() { close_dialog(); });
    dialog_ = std::move(dlg);
    dialog_->set_host(this);
    Size s = window_->content_size();
    dialog_->set_frame({0, 0, s.w, s.h});
    invalidate(root_.get());
}

void MainWindow::close_dialog() {
    dialog_.reset();
    invalidate(root_.get());
}

// ----- Event dispatch ----------------------------------------------------------

Widget* MainWindow::hit_test_at(Point root_p) {
    if (mouse_capture_) return mouse_capture_;
    Widget* root = dialog_ ? dialog_.get() : root_.get();
    if (!root) return nullptr;

    // Walk down the tree.
    Widget* cur = root;
    Point p = root_p;
    for (;;) {
        Widget* hit = nullptr;
        // Search children in reverse (top-most first).
        const auto& kids = cur->children();
        for (auto it = kids.rbegin(); it != kids.rend(); ++it) {
            Widget* k = it->get();
            if (!k->visible()) continue;
            Rect f = k->frame();
            if (f.contains(p.x, p.y)) {
                Point local{p.x - f.x, p.y - f.y};
                if (k->hit_test(local)) {
                    hit = k;
                    p = local;
                    break;
                }
            }
        }
        if (!hit) return cur;
        cur = hit;
    }
}

Point MainWindow::translate_to_widget(Widget* w, Point root_p) {
    return w->from_root(root_p);
}

void MainWindow::on_paint(DrawContext& ctx, const Rect& dirty) {
    if (!root_) return;
    root_->draw_tree(ctx, dirty);
    if (dialog_) dialog_->draw_tree(ctx, dialog_->bounds());
}

void MainWindow::on_resize(int w, int h) {
    if (root_) root_->set_frame({0, 0, (float)w, (float)h});
    if (root_) {
        Rect b = root_->bounds();
        float mh = MenuBar::height();
        if (menu_bar_) menu_bar_->set_frame({0, 0, b.w, mh});
        if (main_split_)
            main_split_->set_frame({0, mh, b.w, b.h - mh});
    }
    if (dialog_) dialog_->set_frame({0, 0, (float)w, (float)h});
    window_->invalidate();
}

void MainWindow::on_mouse_down(const MouseEvent& e) {
    mouse_down_ = true;
    Widget* hit = hit_test_at({e.x, e.y});
    if (!hit) return;
    if (hit->wants_focus()) set_focus(hit);
    Point local = hit->from_root({e.x, e.y});
    MouseEvent m = e;
    m.x = local.x;
    m.y = local.y;
    hit->on_mouse_down(m);
}

void MainWindow::on_mouse_up(const MouseEvent& e) {
    mouse_down_ = false;
    Widget* target = mouse_capture_ ? mouse_capture_ : hit_test_at({e.x, e.y});
    if (!target) return;
    Point local = target->from_root({e.x, e.y});
    MouseEvent m = e;
    m.x = local.x;
    m.y = local.y;
    target->on_mouse_up(m);
}

void MainWindow::on_mouse_move(const MouseEvent& e) {
    Widget* target = mouse_capture_ ? mouse_capture_ : hit_test_at({e.x, e.y});

    if (target != hover_ && !mouse_capture_) {
        if (hover_) hover_->on_mouse_leave();
        hover_ = target;
        if (hover_) hover_->on_mouse_enter();
    }

    if (!target) return;
    Point local = target->from_root({e.x, e.y});
    MouseEvent m = e;
    m.x = local.x;
    m.y = local.y;
    if (mouse_down_) {
        target->on_mouse_drag(m);
    } else {
        target->on_mouse_move(m);
        CursorType cur = target->cursor_at({m.x, m.y});
        window_->set_cursor(cur);
    }
}

void MainWindow::on_mouse_leave() {
    if (hover_) {
        hover_->on_mouse_leave();
        hover_ = nullptr;
    }
}

void MainWindow::on_mouse_scroll(const MouseEvent& e) {
    Widget* target = hit_test_at({e.x, e.y});
    if (!target) return;
    Point local = target->from_root({e.x, e.y});
    MouseEvent m = e;
    m.x = local.x;
    m.y = local.y;
    // Bubble up if widget doesn't handle scroll.
    Widget* w = target;
    while (w) {
        w->on_mouse_scroll(m);
        // Heuristic: tree, edit, grid all handle scroll; we don't have a
        // "handled" return so just call once on the deepest widget.
        break;
    }
}

void MainWindow::on_key_down(const KeyEvent& e) {
    if (dialog_) {
        Widget* f = focused_;
        if (!f) f = dialog_.get();
        f->on_key_down(e);
        return;
    }
    // Global shortcuts.
    if (e.mods.primary() && e.code == KeyCode::Return) {
        run_current();
        return;
    }
    if (e.mods.primary() && e.code == KeyCode::T) {
        open_new_query_tab();
        return;
    }
    if (e.mods.primary() && e.code == KeyCode::N) {
        db::ConnectionProfile p;
        p.driver = db::DriverKind::SQLite;
        show_connection_dialog(p);
        return;
    }
    if (focused_) focused_->on_key_down(e);
}

void MainWindow::on_text_input(const std::string& utf8) {
    if (focused_) focused_->on_text_input(utf8);
}

void MainWindow::on_focus_changed(bool focused) {
    if (focused_) focused_->on_focus_changed(focused);
}

bool MainWindow::on_close() {
    return true;
}

void MainWindow::invalidate(Widget* w) {
    window_->invalidate();
}

void MainWindow::set_focus(Widget* w) {
    if (focused_ == w) return;
    if (focused_) focused_->on_focus_changed(false);
    focused_ = w;
    if (focused_) focused_->on_focus_changed(true);
    window_->invalidate();
}

void MainWindow::set_cursor(CursorType c) {
    window_->set_cursor(c);
}

}  // namespace pancakes::ui
