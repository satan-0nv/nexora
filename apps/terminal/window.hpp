#pragma once

#include "terminal/pane.hpp"

#include <map>
#include <memory>

namespace nexora::terminal {

class Window {
public:
    Window(GtkApplication *application, Settings settings, const Launch &launch, const std::string &title);

    GtkWidget *widget() const { return window_; }

private:
    Pane *make(const Launch &launch);
    void add_tab(const Launch &launch);
    void split(GtkOrientation orientation);
    void close(Pane *pane);
    void forget(Pane *pane);
    void close_tab(GtkWidget *page);
    bool may_close(const std::vector<Pane *> &panes);
    std::vector<Pane *> panes_of(GtkWidget *page) const;
    void refresh_titles();
    void menu(Pane *pane, GdkEventButton *event);
    void show_search(bool visible);
    void change(const std::function<void(Settings &)> &edit);
    GtkWidget *preferences();
    bool key(GdkEventKey *event);

    GtkApplication *application_;
    GtkWidget *window_ = nullptr, *book_ = nullptr, *finder_ = nullptr, *entry_ = nullptr, *header_ = nullptr;
    Settings settings_;
    std::string title_;
    std::map<GtkWidget *, std::unique_ptr<Pane>> panes_;
    Pane *current_ = nullptr;
    bool leaving_ = false;
};

}
