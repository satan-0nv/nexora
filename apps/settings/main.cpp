#include "common/text.hpp"
#include "settings/engine.hpp"

#include <fstream>
#include <iostream>
#include <iterator>
#include <unistd.h>

using namespace nexora;
using namespace nexora::settings;

namespace {

const char *const help =
    "NEXORA Settings : les réglages de ce PC, depuis le terminal.\n"
    "\n"
    "  nexora-settings list                tous les réglages et leur valeur\n"
    "  nexora-settings get REGLAGE         une valeur\n"
    "  nexora-settings set REGLAGE VALEUR  change une valeur\n"
    "  nexora-settings choices REGLAGE     les valeurs possibles\n"
    "  nexora-settings reset REGLAGE|all   remet la valeur d'avant\n"
    "  nexora-settings export FICHIER      enregistre tous tes réglages\n"
    "  nexora-settings import FICHIER      reprend des réglages enregistrés\n"
    "\n"
    "La fenêtre : nexora-settings-center\n";

int list(Engine &engine, bool machine)
{
    static const char *const kinds[] = {"toggle", "choice", "number", "text", "font", "color", "picture"};
    std::string section;
    for (const auto &setting : engine.available()) {
        std::string value;
        try { value = engine.get(setting); } catch (const Error &) { value = ""; }
        if (machine) {
            std::cout << setting.id << '\t' << kinds[static_cast<int>(setting.kind)] << '\t' << (setting.gesture ? "gesture" : setting.personal ? "personal" : "machine") << '\t' << setting.low << '\t' << setting.high << '\t' << value << '\n';
            continue;
        }
        if (section != setting.page + setting.section) std::cout << "\n" << setting.section << "\n";
        section = setting.page + setting.section;
        std::cout << "  " << setting.id << " = " << (setting.gesture ? "(à choisir)" : value) << "    " << setting.title << "\n";
    }
    return 0;
}

int reset(Engine &engine, const std::string &id)
{
    if (id != "all") {
        engine.reset(id);
        return 0;
    }
    int code = 0;
    bool login = false;
    for (const auto &one : engine.changed()) {
        const bool here = one.rfind("login.", 0) == 0;
        if (here && login) continue;
        login = login || here;
        try { if (here) engine.reset_login(); else engine.reset(one); } catch (const Error &error) {
            std::cerr << error.what() << '\n';
            code = 1;
        }
    }
    std::cout << "Les réglages sont revenus comme avant tes changements.\n";
    return code;
}

int run_command(const std::vector<std::string> &arguments)
{
    if (arguments.empty() || arguments[0] == "--help" || arguments[0] == "-h") {
        std::cout << help;
        return 0;
    }
    const std::string &command = arguments[0];
    const std::size_t count = arguments.size();
    if (getuid() == 0) throw Error("Ces réglages sont ceux d'une personne : lance la commande sans sudo.", 2);
    Engine engine;
    if (engine.desktop() == Desktop::other) throw Error("Ouvre d'abord une session XFCE ou Plasma.", 3);
    if (command == "list" && count == 1) return list(engine, false);
    if (command == "list" && count == 2 && arguments[1] == "--machine") return list(engine, true);
    if (command == "get" && count == 2) return std::cout << engine.get(engine.find(arguments[1])) << '\n', 0;
    if (command == "set" && count == 3) return engine.set(arguments[1], arguments[2]), 0;
    // For the first login only, so it is not in the help.
    if (command == "set" && count == 4 && arguments[1] == "--default") return engine.set(arguments[2], arguments[3], false), 0;
    if (command == "choices" && count == 2) {
        for (const auto &option : engine.options(engine.find(arguments[1]))) std::cout << option.value << '\t' << option.label << '\n';
        return 0;
    }
    if (command == "reset" && count == 2) return reset(engine, arguments[1]);
    if (command == "export" && count == 2) {
        const std::string text = engine.save_profile();
        std::ofstream file(arguments[1], std::ios::binary);
        file << text;
        file.close();
        if (file.fail()) throw Error("Impossible d'écrire dans " + arguments[1]);
        std::cout << "Réglages enregistrés dans " << arguments[1] << "\n";
        return 0;
    }
    if (command == "import" && count == 2) {
        std::ifstream file(arguments[1], std::ios::binary);
        if (!file) throw Error("Fichier introuvable : " + arguments[1], 2);
        const auto problems = engine.load_profile({std::istreambuf_iterator<char>(file), {}});
        std::cout << (problems.empty() ? "Réglages repris.\n" : "Réglages repris, sauf ceux-ci :\n");
        for (const auto &problem : problems) std::cout << "  " << problem << '\n';
        return 0;
    }
    throw Error(help, 2);
}

}

int main(int argc, char **argv)
{
    try {
        return run_command({argv + 1, argv + argc});
    } catch (const Error &error) {
        std::cerr << error.what() << '\n';
        return error.code();
    } catch (const std::exception &error) {
        std::cerr << "Erreur inattendue : " << error.what() << '\n';
        return 1;
    }
}
