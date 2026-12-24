#include "shield/words.hpp"

#include <glib.h>

namespace nexora::shield {

namespace {

// The name alone, as it can be shown: a program chooses its own name, and some
// contain orders for the terminal, or letters that turn ".exe" the other way round.
std::string base(const std::string &path)
{
    char *valid = g_utf8_make_valid(path.c_str() + path.rfind('/') + 1, -1);
    std::string result;
    for (const char *at = valid; *at && result.size() < 80; at = g_utf8_next_char(at)) {
        if (g_unichar_isprint(g_utf8_get_char(at))) result.append(at, g_utf8_next_char(at));
        else result += ' ';
    }
    g_free(valid);
    return result;
}

}

std::string to_uri(const std::string &path)
{
    char *text = g_uri_escape_bytes(reinterpret_cast<const guint8 *>(path.data()), path.size(), "/");
    const std::string result = text;
    g_free(text);
    return result;
}

std::string from_uri(const std::string &text)
{
    GBytes *bytes = g_uri_unescape_bytes(text.c_str(), -1, nullptr, nullptr);
    if (!bytes) return text;
    gsize size = 0;
    const char *data = static_cast<const char *>(g_bytes_get_data(bytes, &size));
    const std::string result(data ? data : "", size);
    g_bytes_unref(bytes);
    return result;
}

std::string title(Kind kind)
{
    switch (kind) {
    case Kind::ransom: return "Un programme abîme tes fichiers";
    case Kind::passwords: return "Un programme a lu tes mots de passe";
    case Kind::remote: return "Quelqu'un commande ce PC à distance";
    case Kind::hidden: return "Un programme caché contacte Internet";
    case Kind::startup: return "Un programme veut se relancer tout seul";
    case Kind::driver: return "Un pilote inconnu est entré dans le noyau";
    case Kind::known: return "Un virus connu a été empêché de démarrer";
    }
    return "";
}

std::string sentence(Kind kind, const std::string &program, const std::string &about, unsigned files, bool kept)
{
    const std::string name = "« " + base(program) + " »", file = "« " + base(about) + " »";
    switch (kind) {
    case Kind::ransom: return name + " a rendu " + std::to_string(files) + " documents illisibles en quelques secondes, comme un rançongiciel.";
    case Kind::passwords: return name + " a lu " + file + ", où sont gardés tes mots de passe ou tes clés, puis " + (kept ? "a voulu contacter Internet. Le noyau a refusé la connexion." : "a contacté Internet.");
    case Kind::remote: return name + " a donné une ligne de commande à une autre machine.";
    case Kind::hidden: return name + " n'existe pas sur le disque et a contacté Internet.";
    case Kind::startup: return name + " a modifié " + file + " pour être lancé à chaque ouverture de session.";
    case Kind::driver: return name + " a chargé " + file + ", qui ne vient pas du système.";
    case Kind::known: return name + " est un virus connu. Le noyau a refusé de le lancer.";
    }
    return "";
}

}
