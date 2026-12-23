#pragma once

#include "terminal/settings.hpp"

#include <functional>
#include <string>
#include <vector>
#include <vte/vte.h>

namespace nexora::terminal {

struct Launch {
    std::vector<std::string> command;
    std::string folder;
};

class Pane {
public:
    struct Events {
        std::function<void(Pane *)> closed;
        std::function<void(Pane *)> focused;
        std::function<void(Pane *)> renamed;
        std::function<void(Pane *, GdkEventButton *)> menu;
    };

    Pane(const Settings &settings, const Launch &launch, Events events);

    GtkWidget *widget() const { return box_; }
    VteTerminal *terminal() const { return terminal_; }
    void apply(const Settings &settings);
    void focus() { gtk_widget_grab_focus(GTK_WIDGET(terminal_)); }
    void copy() { vte_terminal_copy_clipboard_format(terminal_, VTE_FORMAT_TEXT); }
    void paste();
    void zoom(int step);
    bool search(const std::string &text);
    void next(bool forward);
    std::string folder() const;
    std::string title() const;
    std::string running() const;
    std::string link(GdkEvent *event) const;

private:
    void spawn(const Launch &launch);

    GtkWidget *box_ = nullptr;
    VteTerminal *terminal_ = nullptr;
    GPid child_ = -1;
    bool warn_paste_ = true;
    Events events_;
};

bool open_link(GtkWidget *parent, const std::string &link);
bool dangerous(const std::string &text);

}
