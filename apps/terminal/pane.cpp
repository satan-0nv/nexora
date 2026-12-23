#define PCRE2_CODE_UNIT_WIDTH 0

#include "terminal/pane.hpp"

#include <algorithm>
#include <cmath>
#include <fstream>
#include <pcre2.h>
#include <pwd.h>
#include <unistd.h>

namespace nexora::terminal {

namespace {

const char *const address = R"((https?://|www\.)[A-Za-z0-9\-._~:/?#\[\]@!$&'()*+,;=%]*[A-Za-z0-9\-_~/#=&%+])";

GdkRGBA color(const char *text)
{
    GdkRGBA value {};
    gdk_rgba_parse(&value, text);
    return value;
}

std::string shell()
{
    const char *chosen = g_getenv("SHELL");
    if (chosen && access(chosen, X_OK) == 0) return chosen;
    const passwd *user = getpwuid(getuid());
    return user && user->pw_shell && access(user->pw_shell, X_OK) == 0 ? user->pw_shell : "/bin/sh";
}

struct Paste {
    GtkWidget *terminal;
    bool warn;
};

// Shows what is really about to be pasted, hidden characters included as "?".
bool accept_paste(GtkWidget *terminal, const std::string &text)
{
    GtkWidget *dialog = gtk_message_dialog_new(GTK_WINDOW(gtk_widget_get_toplevel(terminal)), GTK_DIALOG_MODAL, GTK_MESSAGE_WARNING, GTK_BUTTONS_NONE, "Coller ces commandes ?");
    gtk_message_dialog_format_secondary_text(GTK_MESSAGE_DIALOG(dialog), "Ce texte a plusieurs lignes ou des caractères cachés. Une commande copiée sur Internet peut abîmer ton PC : lis-la d'abord.");
    GtkTextBuffer *buffer = gtk_text_buffer_new(nullptr);
    std::string shown = text.substr(0, 4000);
    while (!shown.empty() && !g_utf8_validate(shown.data(), static_cast<gssize>(shown.size()), nullptr)) shown.pop_back();
    for (char &c : shown)
        if (static_cast<unsigned char>(c) < 32 && c != '\n' && c != '\t') c = '?';
    gtk_text_buffer_set_text(buffer, shown.c_str(), static_cast<int>(shown.size()));
    GtkWidget *view = gtk_text_view_new_with_buffer(buffer), *scroll = gtk_scrolled_window_new(nullptr, nullptr);
    g_object_unref(buffer);
    gtk_text_view_set_editable(GTK_TEXT_VIEW(view), FALSE);
    gtk_text_view_set_monospace(GTK_TEXT_VIEW(view), TRUE);
    gtk_widget_set_size_request(scroll, 460, 160);
    gtk_container_add(GTK_CONTAINER(scroll), view);
    gtk_box_pack_end(GTK_BOX(gtk_message_dialog_get_message_area(GTK_MESSAGE_DIALOG(dialog))), scroll, TRUE, TRUE, 0);
    gtk_widget_show_all(scroll);
    gtk_dialog_add_buttons(GTK_DIALOG(dialog), "Annuler", GTK_RESPONSE_CANCEL, "Coller", GTK_RESPONSE_OK, nullptr);
    gtk_dialog_set_default_response(GTK_DIALOG(dialog), GTK_RESPONSE_CANCEL);
    const bool good = gtk_dialog_run(GTK_DIALOG(dialog)) == GTK_RESPONSE_OK;
    gtk_widget_destroy(dialog);
    return good;
}

void pasted(GtkClipboard *, const char *text, gpointer data)
{
    auto *paste = static_cast<Paste *>(data);
    if (text && GTK_IS_WINDOW(gtk_widget_get_toplevel(paste->terminal)) && (!paste->warn || !dangerous(text) || accept_paste(paste->terminal, text)))
        vte_terminal_paste_text(VTE_TERMINAL(paste->terminal), text);
    g_object_unref(paste->terminal);
    delete paste;
}

}

// A web page can copy more than what you selected. A line break would run the
// command at once, and a control character can hide part of it.
bool dangerous(const std::string &text)
{
    const auto end = text.find_last_not_of("\r\n");
    return std::any_of(text.begin(), text.end(), [](unsigned char c) { return (c < 32 && c != '\t' && c != '\n' && c != '\r') || c == 127; })
        || (end != std::string::npos && text.find_first_of("\r\n") < text.size());
}

bool open_link(GtkWidget *parent, const std::string &link)
{
    // Web links only: a program can print any link, "file:" ones too.
    const std::string target = link.rfind("www.", 0) == 0 ? "https://" + link : link;
    if (target.rfind("https://", 0) != 0 && target.rfind("http://", 0) != 0) return false;
    return gtk_show_uri_on_window(GTK_WINDOW(gtk_widget_get_toplevel(parent)), target.c_str(), GDK_CURRENT_TIME, nullptr);
}

Pane::Pane(const Settings &settings, const Launch &launch, Events events) : events_(std::move(events))
{
    terminal_ = VTE_TERMINAL(vte_terminal_new());
    box_ = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 0);
    GtkWidget *bar = gtk_scrollbar_new(GTK_ORIENTATION_VERTICAL, gtk_scrollable_get_vadjustment(GTK_SCROLLABLE(terminal_)));
    gtk_box_pack_start(GTK_BOX(box_), GTK_WIDGET(terminal_), TRUE, TRUE, 0);
    gtk_box_pack_end(GTK_BOX(box_), bar, FALSE, FALSE, 0);
    gtk_style_context_add_class(gtk_widget_get_style_context(GTK_WIDGET(terminal_)), "nx-terminal");

    vte_terminal_set_mouse_autohide(terminal_, TRUE);
    vte_terminal_set_scroll_on_keystroke(terminal_, TRUE);
    vte_terminal_set_scroll_on_output(terminal_, FALSE);
    vte_terminal_set_allow_hyperlink(terminal_, TRUE);
    vte_terminal_set_bold_is_bright(terminal_, FALSE);
    vte_terminal_search_set_wrap_around(terminal_, TRUE);
    VteRegex *regex = vte_regex_new_for_match(address, -1, PCRE2_MULTILINE | PCRE2_CASELESS | PCRE2_UTF, nullptr);
    if (regex) {
        vte_terminal_match_set_cursor_name(terminal_, vte_terminal_match_add_regex(terminal_, regex, 0), "pointer");
        vte_regex_unref(regex);
    }
    apply(settings);

    g_signal_connect(terminal_, "child-exited", G_CALLBACK(+[](VteTerminal *, int, gpointer data) {
        auto *self = static_cast<Pane *>(data);
        self->child_ = -1;
        self->events_.closed(self);
    }), this);
    g_signal_connect(terminal_, "focus-in-event", G_CALLBACK(+[](GtkWidget *, GdkEvent *, gpointer data) -> gboolean {
        auto *self = static_cast<Pane *>(data);
        self->events_.focused(self);
        return FALSE;
    }), this);
    g_signal_connect(terminal_, "window-title-changed", G_CALLBACK(+[](VteTerminal *, gpointer data) {
        auto *self = static_cast<Pane *>(data);
        self->events_.renamed(self);
    }), this);
    g_signal_connect(terminal_, "button-press-event", G_CALLBACK(+[](GtkWidget *widget, GdkEventButton *event, gpointer data) -> gboolean {
        auto *self = static_cast<Pane *>(data);
        if (event->type != GDK_BUTTON_PRESS) return FALSE;
        if (event->button == GDK_BUTTON_PRIMARY && (event->state & GDK_CONTROL_MASK)) {
            const std::string found = self->link(reinterpret_cast<GdkEvent *>(event));
            return !found.empty() && open_link(widget, found);
        }
        if (event->button != GDK_BUTTON_SECONDARY || (event->state & GDK_SHIFT_MASK)) return FALSE;
        self->focus();
        self->events_.menu(self, event);
        return TRUE;
    }), this);
    spawn(launch);
}

void Pane::spawn(const Launch &launch)
{
    std::vector<std::string> command = launch.command.empty() ? std::vector<std::string> {shell()} : launch.command;
    std::vector<char *> arguments;
    for (auto &word : command) arguments.push_back(word.data());
    arguments.push_back(nullptr);
    char **environment = g_get_environ();
    environment = g_environ_setenv(environment, "COLORTERM", "truecolor", TRUE);
    environment = g_environ_setenv(environment, "TERM_PROGRAM", "nexora-terminal", TRUE);
    const std::string home = g_get_home_dir();
    const std::string folder = !launch.folder.empty() && access(launch.folder.c_str(), X_OK) == 0 ? launch.folder : home;
    vte_terminal_spawn_async(terminal_, VTE_PTY_DEFAULT, folder.c_str(), arguments.data(), environment, G_SPAWN_SEARCH_PATH, nullptr, nullptr, nullptr, -1, nullptr,
        [](VteTerminal *terminal, GPid child, GError *error, gpointer data) {
            if (!terminal) return;
            if (!error) {
                static_cast<Pane *>(data)->child_ = child;
                return;
            }
            const std::string text = std::string("\033[31mImpossible de lancer la commande : ") + error->message + "\033[0m\r\n";
            vte_terminal_feed(terminal, text.c_str(), static_cast<gssize>(text.size()));
        }, this);
    g_strfreev(environment);
}

void Pane::apply(const Settings &settings)
{
    const Theme &chosen = theme(settings.theme);
    GdkRGBA palette[16];
    std::transform(chosen.palette.begin(), chosen.palette.end(), palette, color);
    GdkRGBA front = color(chosen.foreground), back = color(chosen.background), cursor = color(chosen.cursor);
    back.alpha = settings.opacity / 100.0;
    vte_terminal_set_colors(terminal_, &front, &back, palette, 16);
    vte_terminal_set_color_cursor(terminal_, &cursor);
    PangoFontDescription *font = pango_font_description_from_string(settings.font.c_str());
    vte_terminal_set_font(terminal_, font);
    pango_font_description_free(font);
    vte_terminal_set_cursor_shape(terminal_, settings.cursor == "line" ? VTE_CURSOR_SHAPE_IBEAM : settings.cursor == "underline" ? VTE_CURSOR_SHAPE_UNDERLINE : VTE_CURSOR_SHAPE_BLOCK);
    vte_terminal_set_scrollback_lines(terminal_, settings.scrollback);
    vte_terminal_set_audible_bell(terminal_, settings.bell);
    warn_paste_ = settings.warn_paste;
}

void Pane::paste()
{
    g_object_ref(terminal_);
    gtk_clipboard_request_text(gtk_clipboard_get(GDK_SELECTION_CLIPBOARD), pasted, new Paste {GTK_WIDGET(terminal_), warn_paste_});
}

void Pane::zoom(int step)
{
    vte_terminal_set_font_scale(terminal_, step ? std::clamp(vte_terminal_get_font_scale(terminal_) * std::pow(1.1, step), 0.4, 4.0) : 1.0);
}

bool Pane::search(const std::string &text)
{
    if (text.empty()) {
        vte_terminal_search_set_regex(terminal_, nullptr, 0);
        vte_terminal_unselect_all(terminal_);
        return true;
    }
    // People look for "a.b" or "(1)" as text, not as a pattern.
    char *plain = g_regex_escape_string(text.c_str(), -1);
    VteRegex *regex = vte_regex_new_for_search(plain, -1, PCRE2_MULTILINE | PCRE2_CASELESS | PCRE2_UTF, nullptr);
    g_free(plain);
    if (!regex) return false;
    vte_terminal_search_set_regex(terminal_, regex, 0);
    vte_regex_unref(regex);
    return vte_terminal_search_find_previous(terminal_);
}

void Pane::next(bool forward)
{
    forward ? vte_terminal_search_find_next(terminal_) : vte_terminal_search_find_previous(terminal_);
}

// Where the shell is right now, so that a new tab opens in the same place.
std::string Pane::folder() const
{
    if (child_ <= 0) return {};
    char *target = g_file_read_link(("/proc/" + std::to_string(child_) + "/cwd").c_str(), nullptr);
    const std::string result = target ? target : "";
    g_free(target);
    return result;
}

std::string Pane::title() const
{
#if VTE_CHECK_VERSION(0, 78, 0)
    const char *text = vte_terminal_get_termprop_string(terminal_, VTE_TERMPROP_XTERM_TITLE, nullptr);
#else
    const char *text = vte_terminal_get_window_title(terminal_);
#endif
    return text && *text ? text : "Terminal";
}

// The program in the foreground, or nothing when the shell waits for a command.
std::string Pane::running() const
{
    VtePty *pty = vte_terminal_get_pty(terminal_);
    if (!pty || child_ <= 0) return {};
    const pid_t front = tcgetpgrp(vte_pty_get_fd(pty));
    if (front <= 0 || front == child_) return {};
    std::string name;
    std::getline(std::ifstream("/proc/" + std::to_string(front) + "/comm"), name);
    return name;
}

std::string Pane::link(GdkEvent *event) const
{
    char *found = vte_terminal_hyperlink_check_event(terminal_, event);
    if (!found) found = vte_terminal_match_check_event(terminal_, event, nullptr);
    const std::string result = found ? found : "";
    g_free(found);
    return result;
}

}
