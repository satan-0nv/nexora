#include "common/process.hpp"
#include "common/text.hpp"
#include "snapshots/store.hpp"

#include <ctime>
#include <iostream>
#include <iterator>
#include <sys/stat.h>

using namespace nexora;
using namespace nexora::snapshots;

namespace {

constexpr const char *usage =
    "Usage : nexora-snapshots COMMANDE\n"
    "\n"
    "  status             est-ce que ce PC peut revenir en arrière, et où en est-il\n"
    "  list               les points de retour, du plus récent au plus ancien\n"
    "  create [RAISON]    garde l'état du système maintenant\n"
    "  back POINT         fait de cet état le système de tous les jours\n"
    "  keep               pendant un essai : garde l'état essayé\n"
    "  delete POINT       supprime un point de retour\n"
    "\n"
    "Tes documents ne changent jamais : seulement le système et les logiciels.\n"
    "Pour essayer un état sans rien changer : au démarrage, « Revenir en arrière ».\n";

const char *name_of(Mode mode)
{
    switch (mode) {
    case Mode::normal: return "normal";
    case Mode::trial: return "trial";
    case Mode::replaced: return "replaced";
    default: return "none";
    }
}

int show_status(bool plain)
{
    const Place place = where();
    const auto all = shown();
    if (plain) {
        std::cout << "mode=" << name_of(place.mode) << "\nstate=" << place.state << "\ncount=" << all.size() << '\n';
        return place.mode == Mode::none ? 3 : 0;
    }
    switch (place.mode) {
    case Mode::none:
        std::cout << "Ce PC ne garde pas de points de retour au démarrage. nexora-update utilise Timeshift.\n";
        return 3;
    case Mode::trial:
        std::cout << "Tu essaies l'état " << place.state << ".\nPour le garder : sudo nexora-snapshots keep. Sinon, redémarre simplement.\n";
        return 0;
    case Mode::replaced: std::cout << "Le retour en arrière est prêt : redémarre le PC.\n"; return 0;
    default: break;
    }
    std::cout << all.size() << " point(s) de retour.";
    if (!all.empty()) std::cout << " Le dernier : " << date_text(all.front().when) << ", " << all.front().why << ".";
    std::cout << '\n';
    return 0;
}

int show_list(bool plain)
{
    const Place place = where();
    if (place.mode == Mode::none) throw Error("Ce PC n'a pas été installé pour revenir en arrière au démarrage.", 3);
    for (const auto &state : shown()) {
        if (plain) {
            std::cout << state.id << '\t' << state.when << '\t' << (state.automatic ? 1 : 0) << '\t' << (state.entry.empty() ? 0 : 1) << '\t' << state.kernel << '\t' << state.why << '\n';
            continue;
        }
        std::cout << state.id << "  " << date_text(state.when) << "  " << state.why << (state.entry.empty() ? "  (pas dans le menu de démarrage)" : "")
                  << (state.id == place.state ? "  <- en ce moment" : "") << '\n';
    }
    return 0;
}

// The installer works in the new system from outside: there is nothing to go back to yet.
bool in_chroot()
{
    struct stat here {}, first {};
    return stat("/", &here) != 0 || stat("/proc/1/root/.", &first) != 0 || here.st_dev != first.st_dev || here.st_ino != first.st_ino;
}

// Called by pacman before it changes anything, with the names of the packages. A
// problem here never stops an update, except when the update itself would do harm.
int before_packages()
{
    if (in_chroot()) return 0;
    const Place place = where();
    if (place.mode == Mode::none) return 0;
    if (place.mode == Mode::trial) {
        std::cerr << "Tu essaies un ancien état du système. Garde-le d'abord (« Points de retour » dans le menu), ou redémarre.\n";
        return 1;
    }
    if (place.mode == Mode::replaced) {
        std::cerr << "Le PC vient de revenir à un autre état : redémarre avant de changer des logiciels.\n";
        return 1;
    }
    const std::string names((std::istreambuf_iterator<char>(std::cin)), {});
    try {
        const auto all = shown();
        // Several commands in a row are one change for a person.
        if (!all.empty() && std::time(nullptr) - all.front().when < 600 && std::time(nullptr) >= all.front().when) return 0;
        Store store([](const std::string &) {});
        const State state = store.create(reason(lines(names), lines(run({"pacman", "-Qq"}).out)), true);
        std::cout << "Point de retour créé : " << date_text(state.when) << (state.entry.empty() ? "" : " (menu de démarrage, « Revenir en arrière »)") << '\n';
    } catch (const std::exception &problem) {
        std::cerr << "Pas de point de retour cette fois : " << problem.what() << '\n';
    }
    return 0;
}

int act(std::vector<std::string> words)
{
    bool plain = false;
    if (!words.empty() && words.front() == "--plain") { plain = true; words.erase(words.begin()); }
    const std::string what = words.empty() ? "" : words[0];
    const auto say = [](const std::string &text) { std::cout << text << std::endl; };
    if (what == "status" && words.size() == 1) return show_status(plain);
    if (what == "list" && words.size() == 1) return show_list(plain);
    if (what == "before-packages") return before_packages();
    if (what == "create" && words.size() <= 2) {
        Store store(say);
        const State state = store.create(words.size() == 2 && !trim(words[1]).empty() ? trim(words[1]).substr(0, 200) : "fait à la main", false);
        say("Point de retour créé : " + date_text(state.when) + (state.entry.empty() ? ". Il n'est pas dans le menu de démarrage." : "."));
        return 0;
    }
    if (what == "back" && words.size() == 2) {
        Store store(say);
        store.go_back(words[1]);
        say("C'est prêt. Redémarre maintenant : ce que tu changes d'ici là dans le système serait perdu.");
        return 0;
    }
    if (what == "keep" && words.size() == 1) {
        Store store(say);
        if (store.place().mode != Mode::trial) throw Error("Le PC n'essaie aucun état en ce moment.", 2);
        store.go_back(store.place().state);
        say("C'est gardé. Redémarre maintenant.");
        return 0;
    }
    if (what == "delete" && words.size() == 2) {
        Store store(say);
        store.remove(words[1]);
        say("Supprimé.");
        return 0;
    }
    if (what == "tidy" && words.size() == 1) {
        Store store(say);
        store.tidy();
        return 0;
    }
    (what.empty() || what == "--help" || what == "help" ? std::cout : std::cerr) << usage;
    return what.empty() || what == "--help" || what == "help" ? 0 : 2;
}

} // namespace

int main(int count, char **values)
{
    // The commands that this program runs must answer in the language it reads.
    setenv("LC_ALL", "C.UTF-8", 1);
    try {
        return act({values + 1, values + count});
    } catch (const Error &problem) {
        std::cerr << problem.what() << '\n';
        return problem.code();
    } catch (const std::exception &problem) {
        std::cerr << "nexora-snapshots : " << problem.what() << '\n';
        return 1;
    }
}
