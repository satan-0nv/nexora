#include "common/async.hpp"
#include "common/text.hpp"
#include "common/widgets.hpp"
#include "snapshots/plan.hpp"

#include <cstdlib>
#include <cstring>
#include <fstream>
#include <string>
#include <vector>

namespace {

using nexora::add_row;
using nexora::button;
using nexora::label;
using nexora::list_of;
using nexora::paragraph;
using nexora::snapshots::date_text;

struct App {
    GtkWidget *window = nullptr, *bar = nullptr, *message = nullptr;
    GtkWidget *card = nullptr, *title = nullptr, *detail = nullptr, *progress = nullptr, *go = nullptr, *restart = nullptr;
    GtkWidget *section = nullptr, *states = nullptr;
    std::string mode, state, known;
    guint pulse = 0;
};

App app;

void refresh();

void say(const std::string &text, GtkMessageType type = GTK_MESSAGE_ERROR)
{
    gtk_info_bar_set_message_type(GTK_INFO_BAR(app.bar), type);
    gtk_label_set_text(GTK_LABEL(app.message), nexora::trim(text).c_str());
    gtk_widget_set_visible(app.bar, !text.empty());
}

bool ask(const std::string &question, const char *explained, const char *yes)
{
    GtkWidget *dialog = gtk_message_dialog_new(GTK_WINDOW(app.window), GTK_DIALOG_MODAL, GTK_MESSAGE_QUESTION, GTK_BUTTONS_NONE, "%s", question.c_str());
    gtk_message_dialog_format_secondary_text(GTK_MESSAGE_DIALOG(dialog), "%s", explained);
    gtk_dialog_add_buttons(GTK_DIALOG(dialog), "Annuler", GTK_RESPONSE_CANCEL, yes, GTK_RESPONSE_ACCEPT, nullptr);
    gtk_dialog_set_default_response(GTK_DIALOG(dialog), GTK_RESPONSE_CANCEL);
    const int answer = gtk_dialog_run(GTK_DIALOG(dialog));
    gtk_widget_destroy(dialog);
    return answer == GTK_RESPONSE_ACCEPT;
}

void busy(bool on)
{
    for (GtkWidget *widget : {app.go, app.restart, app.states}) gtk_widget_set_sensitive(widget, !on);
    gtk_widget_set_visible(app.progress, on);
    if (on && !app.pulse) app.pulse = g_timeout_add(120, +[](gpointer) -> gboolean { gtk_progress_bar_pulse(GTK_PROGRESS_BAR(app.progress)); return G_SOURCE_CONTINUE; }, nullptr);
    if (!on && app.pulse) { g_source_remove(app.pulse); app.pulse = 0; }
}

// Everything that changes something: with the rights of an administrator, line by line
// on the screen, because making the boot images again takes a while.
void act(std::vector<std::string> words)
{
    words.insert(words.begin(), {"pkexec", "/usr/bin/nexora-snapshots"});
    say("");
    gtk_progress_bar_set_text(GTK_PROGRESS_BAR(app.progress), "Un instant…");
    busy(true);
    nexora::follow(words, [](const std::string &line) { gtk_progress_bar_set_text(GTK_PROGRESS_BAR(app.progress), nexora::trim(line).c_str()); },
        [](int code, const std::string &, const std::string &problem) {
            busy(false);
            // pkexec gives 126 or 127 when the password dialog is closed.
            if (code != 0 && code != 126 && code != 127) say(problem.empty() ? "Cela n'a pas marché." : problem);
            app.known.clear();
            refresh();
        });
}

void restart()
{
    if (!ask("Redémarrer le PC maintenant ?", "Enregistre d'abord ce que tu es en train de faire.", "Redémarrer")) return;
    nexora::start({"systemctl", "reboot"}, "", [](int code, const std::string &, const std::string &problem) { if (code) say(problem); });
}

void press_go()
{
    if (app.mode == "trial") {
        if (ask("Garder cet état ?", "Il devient le système de tous les jours. Celui d'avant est gardé aussi : tu pourras y revenir. Le PC devra redémarrer.", "Garder")) act({"keep"});
    } else if (app.mode == "none") {
        nexora::start({"timeshift-launcher"}, "", [](int code, const std::string &, const std::string &) { if (code == 127) say("Timeshift n'est pas installé."); });
    } else act({"create"});
}

void show_card(std::size_t count, const std::string &tried)
{
    GtkStyleContext *context = gtk_widget_get_style_context(app.card);
    for (const char *name : {"good", "late"}) gtk_style_context_remove_class(context, name);
    const char *title = "Ton PC peut revenir en arrière", *go = "Créer un point de retour";
    std::string detail = "Un point de retour est créé tout seul avant chaque changement de logiciels, et apparaît aussi au démarrage du PC, dans « Revenir en arrière ». Tes documents ne changent jamais.";
    const char *look = "good";
    if (app.mode == "none") {
        title = "Ce PC utilise Timeshift";
        detail = "Il n'a pas été installé avec le retour en arrière au démarrage. nexora-update fait quand même une copie du système avant chaque mise à jour.";
        go = "Ouvrir Timeshift";
        look = "";
    } else if (app.mode == "trial") {
        title = "Tu essaies un ancien état";
        detail = (tried.empty() ? "" : "C'est celui du " + tried + ". ") + std::string("Rien n'est encore changé : si tout va bien, garde-le ; sinon redémarre, et tout redevient comme avant.");
        go = "Garder cet état";
        look = "late";
    } else if (app.mode == "replaced") {
        title = "C'est prêt : redémarre";
        detail = "Le PC démarrera sur l'état choisi. Ce que tu changes d'ici là dans le système serait perdu ; tes documents, non.";
        look = "late";
    } else if (!count) {
        detail += " Il n'y en a pas encore.";
    }
    if (*look) gtk_style_context_add_class(context, look);
    gtk_label_set_text(GTK_LABEL(app.title), title);
    gtk_label_set_text(GTK_LABEL(app.detail), detail.c_str());
    gtk_button_set_label(GTK_BUTTON(app.go), go);
    gtk_widget_set_visible(app.go, app.mode != "replaced");
    gtk_widget_set_visible(app.restart, app.mode == "trial" || app.mode == "replaced");
    for (GtkWidget *widget : {app.section, app.states}) gtk_widget_set_visible(widget, app.mode != "none");
}

void show_states(const std::string &text)
{
    nexora::clear_list(app.states);
    std::size_t count = 0;
    std::string tried;
    for (const auto &line : nexora::lines(text)) {
        // id, when, automatic, in the menu, kernel, why
        std::vector<std::string> parts;
        for (std::size_t begin = 0;;) {
            const auto end = parts.size() < 5 ? line.find('\t', begin) : std::string::npos;
            parts.push_back(line.substr(begin, end == std::string::npos ? end : end - begin));
            if (end == std::string::npos) break;
            begin = end + 1;
        }
        if (parts.size() != 6 || !nexora::snapshots::valid(parts[0])) continue;
        count++;
        const std::string id = parts[0], date = date_text(std::atoll(parts[1].c_str()));
        std::string why = parts[5];
        if (id == app.state) { why += "  •  en ce moment"; tried = date; }
        else if (parts[3] != "1") why += "  •  pas dans le menu de démarrage";
        GtkWidget *box = add_row(app.states, parts[2] == "1" ? "document-open-recent" : "emblem-favorite", date, why);
        if (app.mode != "normal") continue;
        button(box, "Supprimer", date, [id, date] {
            if (ask("Supprimer le point de retour du " + date + " ?", "Le système d'aujourd'hui ne change pas, mais on ne pourra plus revenir à cet état.", "Supprimer")) act({"delete", id});
        });
        button(box, "Revenir…", date, [id, date] {
            if (ask("Revenir à l'état du " + date + " ?",
                    "Le système, les logiciels, les comptes et leurs mots de passe, et les Wi-Fi enregistrés redeviennent ceux de cette date.\n\n"
                    "Tes documents ne changent pas. L'état d'aujourd'hui est gardé : tu pourras y revenir aussi.", "Revenir"))
                act({"back", id});
        });
    }
    show_card(count, tried);
    gtk_widget_show_all(app.states);
    gtk_widget_set_visible(app.states, app.mode != "none");
}

void refresh()
{
    nexora::start({"nexora-snapshots", "--plain", "status"}, "", [](int, const std::string &out, const std::string &) {
        const auto values = nexora::pairs(out);
        const auto read = [&](const char *name) { const auto found = values.find(name); return found == values.end() ? std::string() : found->second; };
        app.mode = read("mode");
        app.state = read("state");
        nexora::start({"nexora-snapshots", "--plain", "list"}, "", [](int, const std::string &list, const std::string &) {
            const std::string now = app.mode + app.state + list;
            if (now == app.known) return;
            app.known = now;
            show_states(list);
        });
    });
}

void activate(GtkApplication *application, gpointer)
{
    if (app.window) return gtk_window_present(GTK_WINDOW(app.window));
    nexora::use_style();
    app.window = gtk_application_window_new(application);
    gtk_window_set_title(GTK_WINDOW(app.window), "Points de retour");
    gtk_window_set_default_size(GTK_WINDOW(app.window), 640, 560);
    gtk_window_set_icon_name(GTK_WINDOW(app.window), "org.nexora.snapshots");
    GtkWidget *header = gtk_header_bar_new();
    gtk_header_bar_set_title(GTK_HEADER_BAR(header), "Points de retour");
    gtk_header_bar_set_show_close_button(GTK_HEADER_BAR(header), TRUE);
    gtk_window_set_titlebar(GTK_WINDOW(app.window), header);

    app.bar = gtk_info_bar_new();
    app.message = paragraph("", nullptr);
    gtk_container_add(GTK_CONTAINER(gtk_info_bar_get_content_area(GTK_INFO_BAR(app.bar))), app.message);
    gtk_info_bar_set_show_close_button(GTK_INFO_BAR(app.bar), TRUE);
    g_signal_connect(app.bar, "response", G_CALLBACK(+[](GtkInfoBar *bar, int, gpointer) { gtk_widget_hide(GTK_WIDGET(bar)); }), nullptr);

    app.card = gtk_box_new(GTK_ORIENTATION_VERTICAL, 8);
    gtk_style_context_add_class(gtk_widget_get_style_context(app.card), "nx-card");
    app.title = label("", "nx-title");
    app.detail = paragraph("", "nx-detail");
    app.progress = gtk_progress_bar_new();
    gtk_progress_bar_set_show_text(GTK_PROGRESS_BAR(app.progress), TRUE);
    app.go = button(nullptr, "Créer un point de retour", "", press_go);
    app.restart = button(nullptr, "Redémarrer", "", restart);
    for (GtkWidget *widget : {app.title, app.detail, app.progress, nexora::line_of({app.go, app.restart})}) gtk_box_pack_start(GTK_BOX(app.card), widget, FALSE, FALSE, 0);

    app.section = label("Où revenir", "nx-section");
    app.states = list_of("Le premier sera créé tout seul, juste avant le prochain changement de logiciels.");
    GtkWidget *page = gtk_box_new(GTK_ORIENTATION_VERTICAL, 14), *scroll = gtk_scrolled_window_new(nullptr, nullptr), *all = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
    gtk_container_set_border_width(GTK_CONTAINER(page), 18);
    for (GtkWidget *widget : {app.card, app.section, app.states}) gtk_box_pack_start(GTK_BOX(page), widget, FALSE, FALSE, 0);
    gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(scroll), GTK_POLICY_NEVER, GTK_POLICY_AUTOMATIC);
    gtk_container_add(GTK_CONTAINER(scroll), page);
    gtk_box_pack_start(GTK_BOX(all), app.bar, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(all), scroll, TRUE, TRUE, 0);
    gtk_container_add(GTK_CONTAINER(app.window), all);
    gtk_widget_show_all(app.window);
    for (GtkWidget *widget : {app.bar, app.progress, app.restart}) gtk_widget_hide(widget);
    refresh();
}

// The word that the boot menu adds when it starts the PC on a state.
bool trial()
{
    std::ifstream file("/proc/cmdline");
    std::string text;
    std::getline(file, text);
    return text.find("nexora.state=") != std::string::npos;
}

} // namespace

int main(int argc, char **argv)
{
    if (argc > 1 && std::strcmp(argv[1], "--if-trial") == 0) {
        if (!trial()) return 0;
        argc = 1;
    }
    g_set_prgname("nexora-snapshots-center");
    GtkApplication *application = gtk_application_new("org.nexora.snapshots", G_APPLICATION_DEFAULT_FLAGS);
    g_signal_connect(application, "activate", G_CALLBACK(activate), nullptr);
    const int code = g_application_run(G_APPLICATION(application), argc, argv);
    g_object_unref(application);
    return code;
}
