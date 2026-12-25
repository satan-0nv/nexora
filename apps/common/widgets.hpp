#pragma once

#include <functional>
#include <gtk/gtk.h>
#include <initializer_list>
#include <string>

// The pieces that several windows of NEXORA share.
namespace nexora {

inline constexpr const char *window_style =
    ".nx-card { border-radius: 14px; padding: 18px 22px; background: linear-gradient(135deg, #26343a, #172126); color: #f2f7f4; }"
    ".nx-card.good { background: linear-gradient(135deg, #1f8f63, #12634a); }"
    ".nx-card.late { background: linear-gradient(135deg, #b5741c, #7c4a0c); }"
    ".nx-title { font-size: 1.5em; font-weight: 700; }"
    ".nx-detail { opacity: .85; }"
    ".nx-section { font-weight: 700; margin-top: 4px; }"
    ".nx-list { border-radius: 10px; }"
    ".nx-list row { padding: 8px 10px; }";

inline void use_style()
{
    GtkCssProvider *provider = gtk_css_provider_new();
    gtk_css_provider_load_from_data(provider, window_style, -1, nullptr);
    gtk_style_context_add_provider_for_screen(gdk_screen_get_default(), GTK_STYLE_PROVIDER(provider), GTK_STYLE_PROVIDER_PRIORITY_APPLICATION);
    g_object_unref(provider);
}

inline GtkWidget *label(const std::string &text, const char *name)
{
    GtkWidget *widget = gtk_label_new(text.c_str());
    gtk_label_set_xalign(GTK_LABEL(widget), 0);
    gtk_label_set_ellipsize(GTK_LABEL(widget), PANGO_ELLIPSIZE_MIDDLE);
    if (name) gtk_style_context_add_class(gtk_widget_get_style_context(widget), name);
    return widget;
}

inline GtkWidget *paragraph(const std::string &text, const char *name)
{
    GtkWidget *widget = label(text, name);
    gtk_label_set_ellipsize(GTK_LABEL(widget), PANGO_ELLIPSIZE_NONE);
    gtk_label_set_line_wrap(GTK_LABEL(widget), TRUE);
    return widget;
}

// What an empty list says. GTK draws its "placeholder", but a screen reader never hears
// of it: the words are also the name of the list, for as long as it is empty.
inline void say_when_empty(GtkWidget *list, GtkWidget *words)
{
    gtk_widget_show(words);
    gtk_list_box_set_placeholder(GTK_LIST_BOX(list), words);
    g_object_set_data_full(G_OBJECT(list), "when-empty", g_strdup(gtk_label_get_text(GTK_LABEL(words))), g_free);
    const auto follow = +[](GtkContainer *box, GtkWidget *, gpointer) {
        const bool empty = !gtk_list_box_get_row_at_index(GTK_LIST_BOX(box), 0);
        const auto *said = static_cast<const char *>(g_object_get_data(G_OBJECT(box), "when-empty"));
        if (AtkObject *spoken = gtk_widget_get_accessible(GTK_WIDGET(box))) atk_object_set_name(spoken, empty && said ? said : "");
    };
    g_signal_connect_after(list, "add", G_CALLBACK(follow), nullptr);
    g_signal_connect_after(list, "remove", G_CALLBACK(follow), nullptr);
    follow(GTK_CONTAINER(list), nullptr, nullptr);
}

inline GtkWidget *list_of(const char *nothing)
{
    GtkWidget *box = gtk_list_box_new(), *text = paragraph(nothing, "dim-label");
    gtk_list_box_set_selection_mode(GTK_LIST_BOX(box), GTK_SELECTION_NONE);
    gtk_style_context_add_class(gtk_widget_get_style_context(box), "nx-list");
    gtk_style_context_add_class(gtk_widget_get_style_context(box), "frame");
    g_object_set(text, "margin", 14, nullptr);
    say_when_empty(box, text);
    return box;
}

inline void clear_list(GtkWidget *list)
{
    gtk_container_foreach(GTK_CONTAINER(list), [](GtkWidget *child, gpointer) { gtk_widget_destroy(child); }, nullptr);
}

// A line of a list: a picture, two lines of text, and what can be done with it.
inline GtkWidget *add_row(GtkWidget *list, const char *icon, const std::string &title, const std::string &detail)
{
    GtkWidget *line = gtk_list_box_row_new(), *box = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 10), *names = gtk_box_new(GTK_ORIENTATION_VERTICAL, 2);
    gtk_box_pack_start(GTK_BOX(box), gtk_image_new_from_icon_name(icon, GTK_ICON_SIZE_DND), FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(names), label(title, nullptr), FALSE, FALSE, 0);
    if (!detail.empty()) gtk_box_pack_start(GTK_BOX(names), label(detail, "dim-label"), FALSE, FALSE, 0);
    gtk_widget_set_valign(names, GTK_ALIGN_CENTER);
    gtk_box_pack_start(GTK_BOX(box), names, TRUE, TRUE, 0);
    gtk_container_add(GTK_CONTAINER(line), box);
    gtk_list_box_row_set_activatable(GTK_LIST_BOX_ROW(line), FALSE);
    gtk_container_add(GTK_CONTAINER(list), line);
    return box;
}

// "about" is for a screen reader: "Retirer" alone does not say what.
inline GtkWidget *button(GtkWidget *box, const char *text, const std::string &about, std::function<void()> action)
{
    GtkWidget *widget = gtk_button_new_with_label(text);
    gtk_widget_set_valign(widget, GTK_ALIGN_CENTER);
    if (!about.empty()) atk_object_set_name(gtk_widget_get_accessible(widget), (std::string(text) + " " + about).c_str());
    g_signal_connect_data(widget, "clicked", G_CALLBACK(+[](GtkButton *, gpointer data) {
        // A copy: the action may rebuild the list, and this button with it.
        const auto act = *static_cast<std::function<void()> *>(data);
        act();
    }), new std::function<void()>(std::move(action)), +[](gpointer data, GClosure *) { delete static_cast<std::function<void()> *>(data); }, static_cast<GConnectFlags>(0));
    if (box) gtk_box_pack_end(GTK_BOX(box), widget, FALSE, FALSE, 0);
    return widget;
}

inline GtkWidget *line_of(std::initializer_list<GtkWidget *> widgets)
{
    GtkWidget *box = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
    for (GtkWidget *widget : widgets) gtk_box_pack_start(GTK_BOX(box), widget, FALSE, FALSE, 0);
    return box;
}

} // namespace nexora
