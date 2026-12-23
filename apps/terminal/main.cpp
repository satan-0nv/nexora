#include "terminal/window.hpp"

#include <cstring>

using namespace nexora::terminal;

namespace {

const char *const help =
    "nexora-terminal [OPTIONS] [-x COMMANDE...]\n\n"
    "  -x, -e, --execute COMMANDE...    lance cette commande (toujours en dernier)\n"
    "  -w, --working-directory DOSSIER  dossier de départ\n"
    "  -T, --title TITRE                titre de la fenêtre\n"
    "      --theme NOM                  nexora, nuit, noir, braise ou clair\n"
    "      --version\n";

struct Request {
    Launch launch;
    std::string title, theme;
};

int read(int argc, char **argv, Request &request)
{
    for (int i = 1; i < argc; i++) {
        const std::string name = argv[i];
        const auto value = [&](const char *option) -> const char * {
            const std::size_t length = std::strlen(option);
            if (name.compare(0, length, option) == 0 && name.size() > length && name[length] == '=') return argv[i] + length + 1;
            if (name != option) return nullptr;
            return i + 1 < argc ? argv[++i] : "";
        };
        if (name == "-x" || name == "-e" || name == "--execute" || name == "--") {
            request.launch.command.assign(argv + i + 1, argv + argc);
            if (request.launch.command.empty()) return g_printerr("%s", help), 2;
            if (request.launch.command.size() == 1 && request.launch.command[0].find(' ') != std::string::npos) {
                int count = 0;
                char **words = nullptr;
                if (g_shell_parse_argv(request.launch.command[0].c_str(), &count, &words, nullptr)) request.launch.command.assign(words, words + count);
                g_strfreev(words);
            }
            return -1;
        }
        if (name == "--help" || name == "-h") return g_print("%s", help), 0;
        if (name == "--version") return g_print("nexora-terminal 2.0.0 (VTE %u.%u)\n", vte_get_major_version(), vte_get_minor_version()), 0;
        if (const char *folder = value("--working-directory")) request.launch.folder = folder;
        else if (const char *short_folder = value("-w")) request.launch.folder = short_folder;
        else if (const char *title = value("--title")) request.title = title;
        else if (const char *short_title = value("-T")) request.title = short_title;
        else if (const char *theme = value("--theme")) request.theme = theme;
        else return g_printerr("Option inconnue : %s\n\n%s", argv[i], help), 2;
    }
    return -1;
}

void activate(GtkApplication *application, gpointer data)
{
    const auto *request = static_cast<Request *>(data);
    Settings settings;
    settings.load();
    if (!request->theme.empty()) settings.theme = request->theme;
    new Window(application, settings, request->launch, request->title);
}

}

int main(int argc, char **argv)
{
    Request request;
    const int early = read(argc, argv, request);
    if (early >= 0) return early;
    if (request.launch.folder.empty()) {
        char *here = g_get_current_dir();
        request.launch.folder = here;
        g_free(here);
    }
    g_set_prgname("nexora-terminal");
    GtkApplication *application = gtk_application_new("org.nexora.terminal", G_APPLICATION_NON_UNIQUE);
    g_signal_connect(application, "activate", G_CALLBACK(activate), &request);
    const int status = g_application_run(G_APPLICATION(application), 1, argv);
    g_object_unref(application);
    return status;
}
