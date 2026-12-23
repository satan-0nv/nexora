#include "terminal/window.hpp"

#include <algorithm>

namespace nexora::terminal {

namespace {

const char *const style =
    ".nx-terminal { padding: 8px 10px; }"
    "notebook.nx-book > header { padding: 0; }"
    "notebook.nx-book > header tab { padding: 4px 10px; min-width: 110px; }"
    "notebook.nx-book, notebook.nx-book > stack { background: transparent; }"
    ".nx-finder { padding: 6px; background-color: @theme_bg_color; }";

GtkWidget *icon_button(const char *icon, const char *tip)
{
    GtkWidget *button = gtk_button_new_from_icon_name(icon, GTK_ICON_SIZE_BUTTON);
    gtk_widget_set_tooltip_text(button, tip);
    gtk_widget_set_focus_on_click(button, FALSE);
    return button;
}

// GTK wants a C function and a pointer. This lets us give it a lambda, and frees
// it together with the button.
void on(GtkWidget *widget, const char *signal, std::function<void()> action)
{
    g_signal_connect_data(widget, signal, G_CALLBACK(+[](GtkWidget *, gpointer data) { (*static_cast<std::function<void()> *>(data))(); }),
        new std::function<void()>(std::move(action)), [](gpointer data, GClosure *) { delete static_cast<std::function<void()> *>(data); }, G_CONNECT_DEFAULT);
}

void item(GtkWidget *menu, const char *text, bool enabled, std::function<void()> action)
{
    GtkWidget *entry = gtk_menu_item_new_with_label(text);
    gtk_widget_set_sensitive(entry, enabled);
    on(entry, "activate", std::move(action));
    gtk_menu_shell_append(GTK_MENU_SHELL(menu), entry);
}

void line(GtkWidget *menu) { gtk_menu_shell_append(GTK_MENU_SHELL(menu), gtk_separator_menu_item_new()); }

}

Window::Window(GtkApplication *application, Settings settings, const Launch &launch, const std::string &title)
    : application_(application), settings_(std::move(settings)), title_(title)
{
    static bool styled = false;
    if (!styled) {
        GtkCssProvider *provider = gtk_css_provider_new();
        gtk_css_provider_load_from_data(provider, style, -1, nullptr);
        gtk_style_context_add_provider_for_screen(gdk_screen_get_default(), GTK_STYLE_PROVIDER(provider), GTK_STYLE_PROVIDER_PRIORITY_APPLICATION + 1);
        g_object_unref(provider);
        styled = true;
    }
    window_ = gtk_application_window_new(application);
    gtk_window_set_default_size(GTK_WINDOW(window_), 940, 580);
    gtk_window_set_icon_name(GTK_WINDOW(window_), "org.nexora.terminal");
    // Needed for the see-through background. Without a compositor there is none, and
    // the terminal is simply opaque.
    GdkVisual *visual = gdk_screen_get_rgba_visual(gtk_widget_get_screen(window_));
    if (visual) gtk_widget_set_visual(window_, visual);
    gtk_widget_set_app_paintable(window_, TRUE);

    header_ = gtk_header_bar_new();
    gtk_header_bar_set_show_close_button(GTK_HEADER_BAR(header_), TRUE);
    GtkWidget *add = icon_button("tab-new-symbolic", "Nouvel onglet (Ctrl+Maj+T)");
    GtkWidget *right = icon_button("view-dual-symbolic", "Partager l'écran à droite (Ctrl+Maj+D)");
    GtkWidget *find = icon_button("edit-find-symbolic", "Chercher (Ctrl+Maj+F)");
    GtkWidget *more = gtk_menu_button_new();
    gtk_button_set_image(GTK_BUTTON(more), gtk_image_new_from_icon_name("open-menu-symbolic", GTK_ICON_SIZE_BUTTON));
    gtk_widget_set_tooltip_text(more, "Apparence");
    gtk_widget_set_focus_on_click(more, FALSE);
    gtk_menu_button_set_popover(GTK_MENU_BUTTON(more), preferences());
    on(add, "clicked", [this] { add_tab({{}, current_ ? current_->folder() : ""}); });
    on(right, "clicked", [this] { split(GTK_ORIENTATION_HORIZONTAL); });
    on(find, "clicked", [this] { show_search(!gtk_widget_get_visible(finder_)); });
    gtk_header_bar_pack_start(GTK_HEADER_BAR(header_), add);
    gtk_header_bar_pack_start(GTK_HEADER_BAR(header_), right);
    gtk_header_bar_pack_end(GTK_HEADER_BAR(header_), more);
    gtk_header_bar_pack_end(GTK_HEADER_BAR(header_), find);
    gtk_window_set_titlebar(GTK_WINDOW(window_), header_);

    GtkWidget *page = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
    finder_ = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);
    gtk_style_context_add_class(gtk_widget_get_style_context(finder_), "nx-finder");
    entry_ = gtk_search_entry_new();
    GtkWidget *before = icon_button("go-up-symbolic", "Précédent"), *after = icon_button("go-down-symbolic", "Suivant");
    gtk_box_pack_start(GTK_BOX(finder_), entry_, TRUE, TRUE, 0);
    gtk_box_pack_start(GTK_BOX(finder_), before, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(finder_), after, FALSE, FALSE, 0);
    on(entry_, "search-changed", [this] {
        GtkStyleContext *context = gtk_widget_get_style_context(entry_);
        const bool found = !current_ || current_->search(gtk_entry_get_text(GTK_ENTRY(entry_)));
        found ? gtk_style_context_remove_class(context, "error") : gtk_style_context_add_class(context, "error");
    });
    on(entry_, "activate", [this] { if (current_) current_->next(false); });
    on(entry_, "stop-search", [this] { show_search(false); });
    on(before, "clicked", [this] { if (current_) current_->next(false); });
    on(after, "clicked", [this] { if (current_) current_->next(true); });

    book_ = gtk_notebook_new();
    gtk_style_context_add_class(gtk_widget_get_style_context(book_), "nx-book");
    gtk_notebook_set_show_border(GTK_NOTEBOOK(book_), FALSE);
    gtk_notebook_set_show_tabs(GTK_NOTEBOOK(book_), FALSE);
    gtk_notebook_set_scrollable(GTK_NOTEBOOK(book_), TRUE);
    g_signal_connect_after(book_, "switch-page", G_CALLBACK(+[](GtkNotebook *, GtkWidget *shown, guint, gpointer data) {
        auto *self = static_cast<Window *>(data);
        if (self->leaving_) return;
        const auto found = self->panes_of(shown);
        if (!found.empty() && std::find(found.begin(), found.end(), self->current_) == found.end()) self->current_ = found.front();
        if (self->current_) self->current_->focus();
        self->refresh_titles();
    }), this);
    gtk_box_pack_start(GTK_BOX(page), finder_, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(page), book_, TRUE, TRUE, 0);
    gtk_container_add(GTK_CONTAINER(window_), page);

    g_signal_connect(window_, "key-press-event", G_CALLBACK(+[](GtkWidget *, GdkEventKey *event, gpointer data) -> gboolean { return static_cast<Window *>(data)->key(event); }), this);
    g_signal_connect(window_, "delete-event", G_CALLBACK(+[](GtkWidget *, GdkEvent *, gpointer data) -> gboolean {
        auto *self = static_cast<Window *>(data);
        std::vector<Pane *> all;
        for (const auto &found : self->panes_) all.push_back(found.second.get());
        if (!self->may_close(all)) return TRUE;
        self->leaving_ = true;
        return FALSE;
    }), this);
    g_signal_connect(window_, "destroy", G_CALLBACK(+[](GtkWidget *, gpointer data) {
        auto *self = static_cast<Window *>(data);
        self->leaving_ = true;
        self->current_ = nullptr;
        for (const auto &found : self->panes_) {
            g_signal_handlers_disconnect_by_data(found.second->terminal(), found.second.get());
            g_object_unref(found.first);
        }
        // GTK is still busy with this window: delete it on the next turn.
        g_idle_add([](gpointer window) -> gboolean {
            delete static_cast<Window *>(window);
            return G_SOURCE_REMOVE;
        }, self);
    }), this);

    gtk_widget_show_all(window_);
    gtk_widget_hide(finder_);
    add_tab(launch);
}

Pane *Window::make(const Launch &launch)
{
    auto pane = std::make_unique<Pane>(settings_, launch, Pane::Events {
        [this](Pane *closed) { if (!leaving_) close(closed); },
        [this](Pane *focused) { if (!leaving_) current_ = focused, refresh_titles(); },
        [this](Pane *) { if (!leaving_) refresh_titles(); },
        [this](Pane *clicked, GdkEventButton *event) { menu(clicked, event); }});
    Pane *made = pane.get();
    g_object_ref_sink(made->widget());
    panes_[made->widget()] = std::move(pane);
    gtk_widget_show_all(made->widget());
    return made;
}

void Window::add_tab(const Launch &launch)
{
    Pane *pane = make(launch);
    GtkWidget *page = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0), *tab = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6), *name = gtk_label_new("Terminal"), *quit = icon_button("window-close-symbolic", "Fermer l'onglet");
    gtk_box_pack_start(GTK_BOX(page), pane->widget(), TRUE, TRUE, 0);
    gtk_label_set_ellipsize(GTK_LABEL(name), PANGO_ELLIPSIZE_MIDDLE);
    gtk_label_set_width_chars(GTK_LABEL(name), 18);
    gtk_label_set_max_width_chars(GTK_LABEL(name), 26);
    gtk_button_set_relief(GTK_BUTTON(quit), GTK_RELIEF_NONE);
    gtk_box_pack_start(GTK_BOX(tab), name, TRUE, TRUE, 0);
    gtk_box_pack_end(GTK_BOX(tab), quit, FALSE, FALSE, 0);
    g_object_set_data(G_OBJECT(page), "name", name);
    on(quit, "clicked", [this, page] { close_tab(page); });
    gtk_widget_show_all(tab);
    gtk_widget_show_all(page);
    current_ = pane;
    const int index = gtk_notebook_append_page(GTK_NOTEBOOK(book_), page, tab);
    gtk_notebook_set_tab_reorderable(GTK_NOTEBOOK(book_), page, TRUE);
    gtk_notebook_set_show_tabs(GTK_NOTEBOOK(book_), index > 0);
    gtk_notebook_set_current_page(GTK_NOTEBOOK(book_), index);
    pane->focus();
    refresh_titles();
}

// The part to cut may already be half of something. The new divider takes its
// exact place, and holds the old part and the new one.
void Window::split(GtkOrientation orientation)
{
    if (!current_) return;
    GtkWidget *old = current_->widget(), *parent = gtk_widget_get_parent(old), *divided = gtk_paned_new(orientation);
    const int size = orientation == GTK_ORIENTATION_HORIZONTAL ? gtk_widget_get_allocated_width(old) : gtk_widget_get_allocated_height(old);
    Pane *added = make({{}, current_->folder()});
    if (GTK_IS_PANED(parent)) {
        const bool first = gtk_paned_get_child1(GTK_PANED(parent)) == old;
        gtk_container_remove(GTK_CONTAINER(parent), old);
        first ? gtk_paned_pack1(GTK_PANED(parent), divided, TRUE, FALSE) : gtk_paned_pack2(GTK_PANED(parent), divided, TRUE, FALSE);
    } else {
        gtk_container_remove(GTK_CONTAINER(parent), old);
        gtk_box_pack_start(GTK_BOX(parent), divided, TRUE, TRUE, 0);
    }
    gtk_paned_pack1(GTK_PANED(divided), old, TRUE, FALSE);
    gtk_paned_pack2(GTK_PANED(divided), added->widget(), TRUE, FALSE);
    gtk_paned_set_position(GTK_PANED(divided), size / 2);
    gtk_widget_show_all(divided);
    added->focus();
}

std::vector<Pane *> Window::panes_of(GtkWidget *page) const
{
    std::vector<Pane *> result;
    for (const auto &[widget, pane] : panes_)
        if (gtk_widget_is_ancestor(widget, page)) result.push_back(pane.get());
    return result;
}

// Asks only when something is running. An idle shell closes without a question.
bool Window::may_close(const std::vector<Pane *> &panes)
{
    std::string busy;
    for (const Pane *pane : panes)
        if (busy.empty()) busy = pane->running();
    if (busy.empty()) return true;
    GtkWidget *dialog = gtk_message_dialog_new(GTK_WINDOW(window_), GTK_DIALOG_MODAL, GTK_MESSAGE_QUESTION, GTK_BUTTONS_NONE, "Fermer quand même ?");
    gtk_message_dialog_format_secondary_text(GTK_MESSAGE_DIALOG(dialog), "« %s » est en cours et sera arrêté.", busy.c_str());
    gtk_dialog_add_buttons(GTK_DIALOG(dialog), "Annuler", GTK_RESPONSE_CANCEL, "Fermer", GTK_RESPONSE_OK, nullptr);
    const bool good = gtk_dialog_run(GTK_DIALOG(dialog)) == GTK_RESPONSE_OK;
    gtk_widget_destroy(dialog);
    return good;
}

// We are often called by the pane itself ("my shell has ended"), so it cannot be
// deleted right here.
void Window::forget(Pane *pane)
{
    GtkWidget *widget = pane->widget();
    g_signal_handlers_disconnect_by_data(pane->terminal(), pane);
    if (current_ == pane) current_ = nullptr;
    auto node = panes_.extract(widget);
    g_idle_add([](gpointer data) -> gboolean {
        delete static_cast<Pane *>(data);
        return G_SOURCE_REMOVE;
    }, node.mapped().release());
}

// Alone in its tab: the tab goes, and the window with the last one. Otherwise the
// other half takes the whole place.
void Window::close(Pane *pane)
{
    if (!pane || !panes_.count(pane->widget())) return;
    GtkWidget *old = pane->widget(), *parent = gtk_widget_get_parent(old);
    if (!GTK_IS_PANED(parent)) {
        const int index = gtk_notebook_page_num(GTK_NOTEBOOK(book_), parent);
        forget(pane);
        if (gtk_notebook_get_n_pages(GTK_NOTEBOOK(book_)) <= 1) {
            g_object_unref(old);
            gtk_widget_destroy(window_);
            return;
        }
        gtk_notebook_remove_page(GTK_NOTEBOOK(book_), index);
        g_object_unref(old);
        gtk_notebook_set_show_tabs(GTK_NOTEBOOK(book_), gtk_notebook_get_n_pages(GTK_NOTEBOOK(book_)) > 1);
        return;
    }
    GtkWidget *other = gtk_paned_get_child1(GTK_PANED(parent)) == old ? gtk_paned_get_child2(GTK_PANED(parent)) : gtk_paned_get_child1(GTK_PANED(parent));
    GtkWidget *above = gtk_widget_get_parent(parent);
    forget(pane);
    g_object_ref(other);
    gtk_container_remove(GTK_CONTAINER(parent), other);
    gtk_container_remove(GTK_CONTAINER(parent), old);
    g_object_unref(old);
    if (GTK_IS_PANED(above)) {
        const bool first = gtk_paned_get_child1(GTK_PANED(above)) == parent;
        gtk_container_remove(GTK_CONTAINER(above), parent);
        first ? gtk_paned_pack1(GTK_PANED(above), other, TRUE, FALSE) : gtk_paned_pack2(GTK_PANED(above), other, TRUE, FALSE);
    } else {
        gtk_container_remove(GTK_CONTAINER(above), parent);
        gtk_box_pack_start(GTK_BOX(above), other, TRUE, TRUE, 0);
    }
    g_object_unref(other);
    const auto left = panes_of(gtk_notebook_get_nth_page(GTK_NOTEBOOK(book_), gtk_notebook_get_current_page(GTK_NOTEBOOK(book_))));
    if (!current_ && !left.empty()) left.front()->focus();
}

void Window::close_tab(GtkWidget *page)
{
    const auto found = panes_of(page);
    if (!may_close(found)) return;
    for (Pane *pane : found) close(pane);
}

void Window::refresh_titles()
{
    if (!current_) return;
    const std::string shown = title_.empty() ? current_->title() : title_;
    gtk_header_bar_set_title(GTK_HEADER_BAR(header_), shown.c_str());
    gtk_window_set_title(GTK_WINDOW(window_), shown.c_str());
    for (int i = 0; i < gtk_notebook_get_n_pages(GTK_NOTEBOOK(book_)); i++) {
        GtkWidget *page = gtk_notebook_get_nth_page(GTK_NOTEBOOK(book_), i);
        const auto found = panes_of(page);
        if (found.empty()) continue;
        const bool here = std::find(found.begin(), found.end(), current_) != found.end();
        gtk_label_set_text(GTK_LABEL(g_object_get_data(G_OBJECT(page), "name")), (here ? current_ : found.front())->title().c_str());
    }
}

void Window::menu(Pane *pane, GdkEventButton *event)
{
    current_ = pane;
    GtkWidget *menu = gtk_menu_new();
    const std::string found = pane->link(reinterpret_cast<GdkEvent *>(event));
    if (!found.empty()) {
        item(menu, "Ouvrir le lien", true, [this, found] { open_link(window_, found); });
        item(menu, "Copier le lien", true, [found] { gtk_clipboard_set_text(gtk_clipboard_get(GDK_SELECTION_CLIPBOARD), found.c_str(), -1); });
        line(menu);
    }
    item(menu, "Copier", vte_terminal_get_has_selection(pane->terminal()), [this] { if (current_) current_->copy(); });
    item(menu, "Coller", true, [this] { if (current_) current_->paste(); });
    line(menu);
    item(menu, "Partager à droite", true, [this] { split(GTK_ORIENTATION_HORIZONTAL); });
    item(menu, "Partager en bas", true, [this] { split(GTK_ORIENTATION_VERTICAL); });
    item(menu, "Nouvel onglet", true, [this] { add_tab({{}, current_ ? current_->folder() : ""}); });
    line(menu);
    item(menu, "Fermer cette partie", true, [this] { if (current_ && may_close({current_})) close(current_); });
    gtk_menu_attach_to_widget(GTK_MENU(menu), window_, nullptr);
    g_signal_connect(menu, "selection-done", G_CALLBACK(gtk_widget_destroy), nullptr);
    gtk_widget_show_all(menu);
    gtk_menu_popup_at_pointer(GTK_MENU(menu), reinterpret_cast<GdkEvent *>(event));
}

void Window::show_search(bool visible)
{
    gtk_widget_set_visible(finder_, visible);
    if (visible) gtk_widget_grab_focus(entry_);
    else if (current_) current_->search(""), current_->focus();
}

void Window::change(const std::function<void(Settings &)> &edit)
{
    edit(settings_);
    settings_.save();
    for (const auto &found : panes_) found.second->apply(settings_);
}

GtkWidget *Window::preferences()
{
    GtkWidget *popover = gtk_popover_new(nullptr), *grid = gtk_grid_new();
    gtk_grid_set_row_spacing(GTK_GRID(grid), 10);
    gtk_grid_set_column_spacing(GTK_GRID(grid), 12);
    gtk_container_set_border_width(GTK_CONTAINER(grid), 14);
    int row = 0;
    const auto add = [&](const char *name, GtkWidget *control) {
        GtkWidget *label = gtk_label_new(name);
        gtk_label_set_xalign(GTK_LABEL(label), 0);
        gtk_grid_attach(GTK_GRID(grid), label, 0, row, 1, 1);
        gtk_widget_set_hexpand(control, TRUE);
        gtk_grid_attach(GTK_GRID(grid), control, 1, row++, 1, 1);
    };
    GtkWidget *colors = gtk_combo_box_text_new();
    for (const auto &found : themes()) gtk_combo_box_text_append(GTK_COMBO_BOX_TEXT(colors), found.id, found.name);
    gtk_combo_box_set_active_id(GTK_COMBO_BOX(colors), theme(settings_.theme).id);
    on(colors, "changed", [this, colors] {
        const char *id = gtk_combo_box_get_active_id(GTK_COMBO_BOX(colors));
        if (id) change([id](Settings &settings) { settings.theme = id; });
    });
    add("Couleurs", colors);

    GtkWidget *font = gtk_font_button_new_with_font(settings_.font.c_str());
    gtk_font_chooser_set_filter_func(GTK_FONT_CHOOSER(font), [](const PangoFontFamily *family, const PangoFontFace *, gpointer) -> gboolean {
        return pango_font_family_is_monospace(const_cast<PangoFontFamily *>(family));
    }, nullptr, nullptr);
    on(font, "font-set", [this, font] {
        char *name = gtk_font_chooser_get_font(GTK_FONT_CHOOSER(font));
        if (name) change([name](Settings &settings) { settings.font = name; });
        g_free(name);
    });
    add("Police", font);

    GtkWidget *cursor = gtk_combo_box_text_new();
    gtk_combo_box_text_append(GTK_COMBO_BOX_TEXT(cursor), "block", "Bloc");
    gtk_combo_box_text_append(GTK_COMBO_BOX_TEXT(cursor), "line", "Barre");
    gtk_combo_box_text_append(GTK_COMBO_BOX_TEXT(cursor), "underline", "Souligné");
    if (!gtk_combo_box_set_active_id(GTK_COMBO_BOX(cursor), settings_.cursor.c_str())) gtk_combo_box_set_active(GTK_COMBO_BOX(cursor), 0);
    on(cursor, "changed", [this, cursor] {
        const char *id = gtk_combo_box_get_active_id(GTK_COMBO_BOX(cursor));
        if (id) change([id](Settings &settings) { settings.cursor = id; });
    });
    add("Curseur", cursor);

    GtkWidget *opacity = gtk_scale_new_with_range(GTK_ORIENTATION_HORIZONTAL, 40, 100, 5);
    gtk_range_set_value(GTK_RANGE(opacity), settings_.opacity);
    gtk_widget_set_size_request(opacity, 160, -1);
    on(opacity, "value-changed", [this, opacity] {
        const int value = static_cast<int>(gtk_range_get_value(GTK_RANGE(opacity)));
        change([value](Settings &settings) { settings.opacity = value; });
    });
    add("Opacité", opacity);

    GtkWidget *warn = gtk_check_button_new_with_label("Prévenir avant de coller plusieurs lignes");
    gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(warn), settings_.warn_paste);
    on(warn, "toggled", [this, warn] {
        const bool value = gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(warn));
        change([value](Settings &settings) { settings.warn_paste = value; });
    });
    gtk_grid_attach(GTK_GRID(grid), warn, 0, row, 2, 1);
    gtk_container_add(GTK_CONTAINER(popover), grid);
    gtk_widget_show_all(grid);
    return popover;
}

bool Window::key(GdkEventKey *event)
{
    const guint state = event->state & gtk_accelerator_get_default_mod_mask();
    guint symbol = gdk_keyval_to_lower(event->keyval);
    if (event->keyval == GDK_KEY_F11) {
        gdk_window_get_state(gtk_widget_get_window(window_)) & GDK_WINDOW_STATE_FULLSCREEN ? gtk_window_unfullscreen(GTK_WINDOW(window_)) : gtk_window_fullscreen(GTK_WINDOW(window_));
        return true;
    }
    if (!current_) return false;
    if (state == (GDK_CONTROL_MASK | GDK_SHIFT_MASK)) {
        switch (symbol) {
        case GDK_KEY_t: add_tab({{}, current_->folder()}); return true;
        case GDK_KEY_n: new Window(application_, settings_, {{}, current_->folder()}, ""); return true;
        case GDK_KEY_d: split(GTK_ORIENTATION_HORIZONTAL); return true;
        case GDK_KEY_e: split(GTK_ORIENTATION_VERTICAL); return true;
        case GDK_KEY_w: if (may_close({current_})) close(current_); return true;
        case GDK_KEY_c: current_->copy(); return true;
        case GDK_KEY_v: current_->paste(); return true;
        case GDK_KEY_f: show_search(true); return true;
        default: break;
        }
    }
    if (state & GDK_CONTROL_MASK && !(state & GDK_MOD1_MASK)) {
        if (symbol == GDK_KEY_plus || symbol == GDK_KEY_equal || symbol == GDK_KEY_KP_Add) return current_->zoom(1), true;
        if (symbol == GDK_KEY_minus || symbol == GDK_KEY_KP_Subtract) return current_->zoom(-1), true;
        if (symbol == GDK_KEY_0 || symbol == GDK_KEY_KP_0) return current_->zoom(0), true;
        if (symbol == GDK_KEY_Page_Up) return gtk_notebook_prev_page(GTK_NOTEBOOK(book_)), true;
        if (symbol == GDK_KEY_Page_Down) return gtk_notebook_next_page(GTK_NOTEBOOK(book_)), true;
    }
    // Alt+1 to Alt+9 by position: on a French keyboard, digits need Shift.
    if (state == GDK_MOD1_MASK && event->hardware_keycode >= 10 && event->hardware_keycode <= 18 && gtk_notebook_get_n_pages(GTK_NOTEBOOK(book_)) > 1) {
        gtk_notebook_set_current_page(GTK_NOTEBOOK(book_), event->hardware_keycode - 10);
        return true;
    }
    return false;
}

}
