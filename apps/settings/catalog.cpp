#include "settings/engine.hpp"

// Every setting of the window, in the order it shows them. The tests change each
// one of these for real, so nothing here may be there only for show.

namespace nexora::settings {

namespace {

using How = Source::How;

Source x(const char *channel, const char *property, const char *type) { return {How::xfconf, channel, property, type}; }
Source k(const char *file, const char *group, const char *key) { return {How::kconf, file, group, key}; }
Source f(const char *name, const char *more = "") { return {How::special, name, more, ""}; }
const Source none;

struct List {
    std::vector<Setting> all;
    std::string page, section;

    Setting &add(const char *id, Kind kind, const char *title, const char *help, const char *standard, Source xfce, Source plasma, const char *words = "")
    {
        Setting setting;
        setting.id = id;
        setting.page = page;
        setting.section = section;
        setting.title = title;
        setting.help = help;
        setting.kind = kind;
        setting.standard = standard;
        setting.xfce = std::move(xfce);
        setting.plasma = std::move(plasma);
        setting.words = words;
        all.push_back(std::move(setting));
        return all.back();
    }
    void toggle(const char *id, const char *title, const char *help, const char *standard, Source xfce, Source plasma, const char *words = "") { add(id, Kind::toggle, title, help, standard, xfce, plasma, words); }
    void choice(const char *id, const char *title, const char *help, const char *standard, Source xfce, Source plasma, std::vector<Option> options, const char *words = "") { add(id, Kind::choice, title, help, standard, xfce, plasma, words).options = std::move(options); }
    void pick(const char *id, const char *title, const char *help, Source xfce, Source plasma, const char *list, const char *words = "") { add(id, Kind::choice, title, help, "", xfce, plasma, words).list = list; }
    void number(const char *id, const char *title, const char *help, const char *standard, Source xfce, Source plasma, double low, double high, const char *unit = "", const char *words = "")
    {
        Setting &setting = add(id, Kind::number, title, help, standard, xfce, plasma, words);
        setting.low = low;
        setting.high = high;
        setting.unit = unit;
    }
    void font(const char *id, const char *title, const char *standard, Source xfce, Source plasma) { add(id, Kind::font, title, "", standard, xfce, plasma, "police texte écriture"); }
    void here_only() { all.back().personal = false; }
    void gesture() { all.back().gesture = true; }
};

std::vector<Setting> build()
{
    List l;

    l.page = "system";
    l.section = "Ce PC";
    l.add("system.name", Kind::text, "Nom du PC", "Celui que les autres appareils du réseau voient. Demande le mot de passe.", "", f("command", "hostnamectl"), f("command", "hostnamectl"), "hostname réseau");
    l.here_only();
    l.section = "Énergie";
    l.choice("power.profile", "Performances", "Plus de vitesse, ou plus de batterie", "balanced", f("power"), f("power"), {{"power-saver", "Économie d'énergie"}, {"balanced", "Équilibré"}, {"performance", "Performances"}}, "batterie vitesse processeur");
    l.here_only();
    l.number("power.screen-ac", "Éteindre l'écran, sur secteur", "0 : jamais", "10", x("xfce4-power-manager", "/xfce4-power-manager/dpms-on-ac-off", "uint"), none, 0, 60, "min", "veille écran");
    l.number("power.screen-battery", "Éteindre l'écran, sur batterie", "0 : jamais", "5", x("xfce4-power-manager", "/xfce4-power-manager/dpms-on-battery-off", "uint"), none, 0, 60, "min", "veille écran");
    const std::vector<Option> lid = {{"0", "Éteindre l'écran"}, {"1", "Mettre en veille"}, {"3", "Verrouiller"}};
    l.choice("power.lid-ac", "Fermer le portable, sur secteur", "", "1", x("xfce4-power-manager", "/xfce4-power-manager/lid-action-on-ac", "uint"), none, lid, "capot veille");
    l.choice("power.lid-battery", "Fermer le portable, sur batterie", "", "1", x("xfce4-power-manager", "/xfce4-power-manager/lid-action-on-battery", "uint"), none, lid, "capot veille");
    l.section = "Son";
    l.toggle("sound.on", "Son", "", "true", f("sound"), f("sound"), "muet silence audio");
    l.here_only();
    l.number("sound.volume", "Volume", "", "50", f("volume"), f("volume"), 0, 100, "%", "audio");
    l.here_only();
    l.toggle("sound.events", "Sons du bureau", "Petits sons des boutons et des alertes", "false", x("xsettings", "/Net/EnableEventSounds", "bool"), k("kdeglobals", "Sounds", "Enable"), "audio bip");
    l.section = "Notifications";
    l.toggle("notify.quiet", "Ne pas déranger", "Cache les notifications", "false", x("xfce4-notifyd", "/do-not-disturb", "bool"), none, "silence");
    l.choice("notify.place", "Place à l'écran", "", "2", x("xfce4-notifyd", "/notify-location", "uint"), none, {{"0", "En haut à gauche"}, {"2", "En haut à droite"}, {"1", "En bas à gauche"}, {"3", "En bas à droite"}}, "position");
    l.choice("notify.corner", "Place à l'écran", "", "NearWidget", none, k("plasmanotifyrc", "Notifications", "PopupPosition"), {{"NearWidget", "Près de la barre"}, {"TopLeft", "En haut à gauche"}, {"TopRight", "En haut à droite"}, {"BottomLeft", "En bas à gauche"}, {"BottomRight", "En bas à droite"}}, "position");
    l.number("notify.time", "Durée", "", "10", x("xfce4-notifyd", "/expire-timeout", "int"), none, 1, 60, "s");
    l.number("notify.delay", "Durée", "", "5000", none, k("plasmanotifyrc", "Notifications", "PopupTimeout"), 1000, 60000, "ms");
    l.number("notify.opacity", "Opacité", "", "90", x("xfce4-notifyd", "/initial-opacity", "percent"), none, 20, 100, "%", "transparence");
    l.pick("notify.theme", "Apparence des notifications", "", x("xfce4-notifyd", "/theme", "string"), none, "notifications", "thème");

    l.page = "look";
    l.section = "Style complet";
    l.choice("look.style", "Appliquer un style", "Change la barre, les couleurs et les boutons d'un coup. Tout reste modifiable ensuite.", "", f("style"), f("style"), {{"nexora", "NEXORA"}, {"windows", "Comme Windows"}, {"mac", "Comme macOS"}, {"light", "Léger, sans effets"}}, "thème preset disposition");
    l.gesture();
    l.section = "Couleurs";
    l.toggle("look.dark", "Mode sombre", "", "true", f("dark"), f("dark"), "clair nuit thème noir blanc");
    l.add("look.accent", Kind::color, "Couleur principale", "Boutons, sélections et liens. Les fenêtres déjà ouvertes changent quand on les rouvre.", "#35a854", f("accent"), f("accent"), "accent teinte");
    l.section = "Fond d'écran";
    l.add("look.wallpaper", Kind::picture, "Image", "", "", f("wallpaper"), f("wallpaper"), "fond écran papier peint photo");
    l.choice("look.wallpaper-style", "Remplissage", "", "5", f("wallpaper-style"), none, {{"5", "Remplir l'écran"}, {"4", "Image entière"}, {"3", "Étirer"}, {"1", "Centrer"}, {"2", "Mosaïque"}, {"6", "Tous les écrans"}}, "fond écran");
    l.section = "Thèmes";
    l.pick("look.theme", "Fenêtres et boutons", "", x("xsettings", "/Net/ThemeName", "string"), none, "themes", "gtk thème");
    l.pick("look.borders", "Bords des fenêtres", "", x("xfwm4", "/general/theme", "string"), none, "borders", "décoration");
    l.pick("look.scheme", "Jeu de couleurs", "", none, f("scheme"), "schemes", "thème");
    l.pick("look.plasma-style", "Style de la barre et des menus", "", none, f("plasma-style"), "styles", "thème plasma");
    l.choice("look.widgets", "Style des boutons", "Visible dans les programmes ouverts ensuite", "Breeze", none, k("kdeglobals", "KDE", "widgetStyle"), {{"Breeze", "Breeze"}, {"Oxygen", "Oxygen"}, {"Fusion", "Fusion"}, {"kvantum", "Kvantum"}}, "application thème");
    l.pick("look.icons", "Icônes", "", x("xsettings", "/Net/IconThemeName", "string"), f("icons"), "icons", "dossiers");
    l.pick("look.cursor", "Pointeur de la souris", "", x("xsettings", "/Gtk/CursorThemeName", "string"), f("cursor"), "cursors", "curseur");
    l.number("look.cursor-size", "Taille du pointeur", "Complet à la prochaine ouverture de session", "24", x("xsettings", "/Gtk/CursorThemeSize", "int"), k("kcminputrc", "Mouse", "cursorSize"), 16, 96, "px", "curseur souris");
    l.section = "Polices";
    l.font("font.main", "Textes", "Inter 10", x("xsettings", "/Gtk/FontName", "string"), k("kdeglobals", "General", "font"));
    l.font("font.mono", "Code et terminal", "JetBrains Mono 10", x("xsettings", "/Gtk/MonospaceFontName", "string"), k("kdeglobals", "General", "fixed"));
    l.font("font.title", "Titres des fenêtres", "Inter Semi-Bold 10", x("xfwm4", "/general/title_font", "string"), k("kdeglobals", "WM", "activeFont"));
    l.font("font.menu", "Menus", "Inter 10", none, k("kdeglobals", "General", "menuFont"));
    l.toggle("font.smooth", "Lisser les textes", "", "1", x("xsettings", "/Xft/Antialias", "int"), none, "anticrénelage");
    l.all.back().kind = Kind::choice;
    l.all.back().options = {{"1", "Oui"}, {"0", "Non"}};
    l.choice("font.hint", "Netteté", "", "hintslight", x("xsettings", "/Xft/HintStyle", "string"), none, {{"hintnone", "Aucune"}, {"hintslight", "Légère"}, {"hintmedium", "Moyenne"}, {"hintfull", "Forte"}}, "police hinting");
    l.choice("font.pixels", "Ordre des couleurs de l'écran", "Si le texte a des bords colorés, essaie un autre choix", "rgb", x("xsettings", "/Xft/RGBA", "string"), none, {{"none", "Aucun"}, {"rgb", "RGB"}, {"bgr", "BGR"}, {"vrgb", "RGB vertical"}, {"vbgr", "BGR vertical"}}, "police sous-pixel");

    l.page = "display";
    l.section = "Taille";
    l.choice("display.text", "Taille des textes", "Pour lire plus facilement. Se voit surtout dans les programmes ouverts ensuite.", "96", x("xsettings", "/Xft/DPI", "int"), none, {{"96", "100 %"}, {"108", "112 %"}, {"120", "125 %"}, {"144", "150 %"}, {"168", "175 %"}, {"192", "200 %"}}, "zoom agrandir dpi échelle");
    l.choice("display.scale", "Tout agrandir", "Pour les écrans très fins (4K)", "1", x("xsettings", "/Gdk/WindowScalingFactor", "int"), none, {{"1", "Normal"}, {"2", "Double"}}, "zoom 4k hidpi échelle");
    l.section = "Lumière bleue";
    l.toggle("display.night", "Mode nuit", "Couleurs plus chaudes le soir", "false", f("night"), k("kwinrc", "NightColor", "Active"), "lumière bleue yeux");
    l.number("display.night-warmth", "Chaleur du mode nuit", "Plus le nombre est bas, plus l'écran est orange", "4500", x("nexora-night", "/warmth", "uint"), k("kwinrc", "NightColor", "NightTemperature"), 1000, 6500, "K", "lumière bleue température");
    l.number("display.night-from", "Commence à", "La même heure deux fois : toute la journée", "21", x("nexora-night", "/from", "uint"), none, 0, 23, "h", "mode nuit lumière bleue heure soir");
    l.number("display.night-to", "Finit à", "", "7", x("nexora-night", "/to", "uint"), none, 0, 23, "h", "mode nuit lumière bleue heure matin");

    l.page = "bar";
    l.section = "Disposition";
    l.pick("bar.layout", "Changer de disposition", "L'actuelle est sauvegardée", f("layout"), none, "layouts", "panneau panel dock");
    l.gesture();
    static const std::vector<Option> places = {{"bottom", "En bas"}, {"top", "En haut"}, {"left", "À gauche"}, {"right", "À droite"}};
    for (const int n : {1, 2}) {
        const std::string number = std::to_string(n), id = n == 1 ? "bar." : "bar2.", at = "@panel" + number;
        const auto name = [&](const char *end) { return id + end; };
        const auto panel = [&](const char *property, const char *type) { return Source {How::xfconf, "xfce4-panel", at + property, type}; };
        const auto shell = [&](const char *property) { return Source {How::panel, std::to_string(n - 1), property, ""}; };
        const auto own = [&](const char *what) { return Source {How::special, what, number, ""}; };
        l.section = n == 1 ? "Barre principale" : "Deuxième barre";
        l.choice(name("place").c_str(), "Place", "", "bottom", own("panel-place"), shell("location"), places, "position haut bas gauche droite panneau");
        l.number(name("size").c_str(), "Épaisseur", "", "42", panel("/size", "uint"), shell("height"), 20, 128, "px", "taille hauteur panneau");
        l.number(name("length").c_str(), "Longueur", "", "100", panel("/length", "uint"), none, 10, 100, "%", "largeur panneau");
        l.number(name("icons").c_str(), "Taille des icônes", "0 : automatique", "0", panel("/icon-size", "uint"), none, 0, 96, "px", "panneau");
        l.choice(name("hide").c_str(), "Cacher la barre", "", "0", panel("/autohide-behavior", "uint"), none, {{"0", "Jamais"}, {"1", "Quand une fenêtre la touche"}, {"2", "Toujours"}}, "masquer automatique panneau");
        l.choice(name("hiding").c_str(), "Cacher la barre", "", "none", none, shell("hiding"), {{"none", "Jamais"}, {"dodgewindows", "Quand une fenêtre la touche"}, {"windowsgobelow", "Les fenêtres passent dessous"}, {"autohide", "Toujours"}}, "masquer automatique panneau");
        l.toggle(name("floating").c_str(), "Barre flottante", "Laisse un espace autour de la barre", "false", none, shell("floating"), "panneau dock");
        l.choice(name("opacity").c_str(), "Transparence", "", "adaptive", none, shell("opacity"), {{"adaptive", "Automatique"}, {"opaque", "Aucune"}, {"translucent", "Toujours"}}, "opacité panneau");
        l.choice(name("align").c_str(), "Alignement", "", "center", none, shell("alignment"), {{"left", "À gauche"}, {"center", "Au milieu"}, {"right", "À droite"}}, "panneau");
        l.add(name("color").c_str(), Kind::color, "Couleur de la barre", "", "", own("panel-color"), none, "fond panneau");
        l.number(name("alpha").c_str(), "Opacité de la barre", "", "100", own("panel-alpha"), none, 0, 100, "%", "transparence panneau");
        l.toggle(name("lock").c_str(), "Verrouiller la barre", "Empêche de la déplacer par erreur", "true", panel("/position-locked", "bool"), none, "panneau");
    }
    l.section = "Menu";
    const auto menu = [](const char *property, const char *type) { return Source {How::xfconf, "xfce4-panel", std::string("@whiskermenu") + property, type}; };
    l.toggle("menu.title-on", "Montrer un nom à côté du logo", "", "false", menu("/show-button-title", "bool"), none, "démarrer bouton");
    l.add("menu.title", Kind::text, "Nom du bouton", "", "NEXORA", menu("/button-title", "string"), none, "démarrer texte");
    l.choice("menu.view", "Présentation", "", "1", menu("/view-mode", "int"), none, {{"0", "Icônes"}, {"1", "Liste"}, {"2", "Arborescence"}}, "démarrer");
    l.number("menu.width", "Largeur", "", "620", menu("/menu-width", "int"), none, 300, 1600, "px", "démarrer taille");
    l.number("menu.height", "Hauteur", "", "560", menu("/menu-height", "int"), none, 300, 1200, "px", "démarrer taille");
    l.number("menu.opacity", "Opacité", "", "100", menu("/menu-opacity", "int"), none, 0, 100, "%", "démarrer transparence");
    l.toggle("menu.search-low", "Recherche en bas", "", "false", menu("/position-search-alternate", "bool"), none, "démarrer");
    l.section = "Horloge";
    const auto clock = [](const char *property, const char *type) { return Source {How::xfconf, "xfce4-panel", std::string("@clock") + property, type}; };
    l.choice("clock.mode", "Type", "", "2", clock("/mode", "uint"), none, {{"0", "À aiguilles"}, {"2", "Chiffres"}, {"1", "Binaire"}, {"3", "En mots"}, {"4", "LCD"}}, "heure");
    l.choice("clock.shows", "Contenu", "", "1", clock("/digital-layout", "uint"), none, {{"0", "Date, puis heure"}, {"1", "Heure, puis date"}, {"2", "Date seule"}, {"3", "Heure seule"}}, "heure date");
    l.choice("clock.time", "Heure", "", "%H:%M", clock("/digital-time-format", "string"), none, {{"%H:%M", "14:05"}, {"%H:%M:%S", "14:05:30"}, {"%I:%M %p", "02:05 PM"}}, "secondes format 24h");
    l.choice("clock.date", "Date", "", "%d/%m/%Y", clock("/digital-date-format", "string"), none, {{"%d/%m/%Y", "25/12/2026"}, {"%a %d %b", "ven. 25 déc."}, {"%A %d %B", "vendredi 25 décembre"}, {"%Y-%m-%d", "2026-12-25"}, {"%m/%d/%Y", "12/25/2026"}}, "jour format");
    // Only drawn on a computer that has a battery.
    l.section = "Batterie";
    l.choice("battery.label", "À côté de l'icône", "Visible seulement sur un portable", "1", x("xfce4-power-manager", "/xfce4-power-manager/show-panel-label", "int"), none, {{"1", "Pourcentage"}, {"2", "Temps restant"}, {"3", "Pourcentage et temps"}, {"0", "Rien"}}, "charge % autonomie portable");
    l.toggle("battery.percent", "Montrer le pourcentage", "Visible seulement sur un portable", "true", none, f("battery-percent"), "charge % autonomie portable batterie");

    l.page = "windows";
    l.section = "Barre de titre";
    l.choice("windows.buttons", "Boutons", "", "|HMC", x("xfwm4", "/general/button_layout", "string"), none, {{"|HMC", "À droite"}, {"O|HMC", "À droite, avec le menu"}, {"CHM|", "À gauche"}, {"|C", "Fermer seulement"}, {"O|SHMC", "Tous"}}, "fermer réduire agrandir");
    // The same thing for Plasma, which keeps the two sides apart.
    l.add("windows.buttons", Kind::choice, "Boutons", "", "|IAX", none, k("kwinrc", "org.kde.kdecoration2", "ButtonsOnLeft|ButtonsOnRight"), "fermer réduire agrandir").options = {{"|IAX", "À droite"}, {"M|IAX", "À droite, avec le menu"}, {"XIA|", "À gauche"}, {"|X", "Fermer seulement"}, {"MS|HIAX", "Tous"}};
    l.choice("windows.title", "Place du titre", "", "center", x("xfwm4", "/general/title_alignment", "string"), none, {{"left", "À gauche"}, {"center", "Au milieu"}, {"right", "À droite"}});
    l.choice("windows.double-click", "Double-clic sur le titre", "", "maximize", x("xfwm4", "/general/double_click_action", "string"), none, {{"maximize", "Agrandir"}, {"shade", "Enrouler"}, {"hide", "Réduire"}, {"fill", "Remplir l'espace libre"}, {"none", "Rien"}});
    l.choice("windows.double-click-kde", "Double-clic sur le titre", "", "Maximize", none, k("kwinrc", "Windows", "TitlebarDoubleClickCommand"), {{"Maximize", "Agrandir"}, {"Shade", "Enrouler"}, {"Minimize", "Réduire"}, {"Close", "Fermer"}, {"Nothing", "Rien"}});
    l.toggle("windows.maximized-title", "Titre des fenêtres agrandies", "Sans lui, une fenêtre agrandie gagne de la place", "true", x("xfwm4", "/general/titleless_maximize", "bool"), none, "bord");
    l.all.back().title = "Cacher le titre des fenêtres agrandies";
    l.all.back().standard = "false";
    l.toggle("windows.maximized-border", "Cacher le bord des fenêtres agrandies", "", "false", none, k("kwinrc", "Windows", "BorderlessMaximizedWindows"), "titre");
    l.section = "Comportement";
    l.toggle("windows.focus-click", "Cliquer pour activer une fenêtre", "Sinon, il suffit de passer la souris dessus", "true", x("xfwm4", "/general/click_to_focus", "bool"), none, "focus souris");
    l.choice("windows.focus", "Activer une fenêtre", "", "ClickToFocus", none, k("kwinrc", "Windows", "FocusPolicy"), {{"ClickToFocus", "En cliquant"}, {"FocusFollowsMouse", "En passant la souris"}, {"FocusUnderMouse", "Toujours sous la souris"}}, "focus souris");
    l.toggle("windows.raise", "Passer devant en cliquant", "", "true", x("xfwm4", "/general/raise_on_click", "bool"), none);
    l.toggle("windows.tile", "Coller aux bords de l'écran", "Glisse une fenêtre sur un bord pour qu'elle en prenne la moitié", "true", x("xfwm4", "/general/tile_on_move", "bool"), k("kwinrc", "Windows", "ElectricBorderTiling"), "snap moitié ancrer");
    l.toggle("windows.snap-screen", "Aimanter au bord de l'écran", "", "true", x("xfwm4", "/general/snap_to_border", "bool"), none, "snap");
    l.toggle("windows.snap-windows", "Aimanter aux autres fenêtres", "", "false", x("xfwm4", "/general/snap_to_windows", "bool"), none, "snap");
    l.number("windows.snap-width", "Force de l'aimant", "", "10", x("xfwm4", "/general/snap_width", "int"), k("kwinrc", "Windows", "BorderSnapZone"), 0, 100, "px", "snap");
    l.toggle("windows.see-move", "Montrer le contenu en déplaçant", "Coupe-le si le PC est lent", "true", x("xfwm4", "/general/box_move", "bool"), none);
    l.all.back().title = "Déplacer seulement le contour";
    l.all.back().help = "Plus léger pour un vieux PC";
    l.all.back().standard = "false";
    l.choice("windows.place", "Nouvelles fenêtres", "", "center", x("xfwm4", "/general/placement_mode", "string"), none, {{"center", "Au milieu"}, {"mouse", "Sous la souris"}}, "position");
    l.choice("windows.place-kde", "Nouvelles fenêtres", "", "Centered", none, k("kwinrc", "Windows", "Placement"), {{"Centered", "Au milieu"}, {"Smart", "Où il y a de la place"}, {"UnderMouse", "Sous la souris"}, {"ZeroCornered", "Dans le coin"}, {"Maximizing", "Agrandies"}}, "position");
    l.choice("windows.key", "Touche pour déplacer une fenêtre", "Tiens-la et glisse la fenêtre de n'importe où", "Alt", x("xfwm4", "/general/easy_click", "string"), none, {{"Alt", "Alt"}, {"Super", "Windows"}, {"None", "Aucune"}}, "raccourci");
    l.choice("windows.key-kde", "Touche pour déplacer une fenêtre", "Tiens-la et glisse la fenêtre de n'importe où", "Meta", none, k("kwinrc", "MouseBindings", "CommandAllKey"), {{"Alt", "Alt"}, {"Meta", "Windows"}}, "raccourci");
    l.section = "Bureaux virtuels";
    l.number("windows.desks", "Nombre de bureaux", "", "4", x("xfwm4", "/general/workspace_count", "int"), none, 1, 16, "", "espaces de travail");
    l.toggle("windows.wrap", "Changer de bureau en poussant une fenêtre au bord", "", "false", x("xfwm4", "/general/wrap_windows", "bool"), none, "espaces de travail");
    l.toggle("windows.cycle-all", "Alt+Tab montre tous les bureaux", "", "false", x("xfwm4", "/general/cycle_workspaces", "bool"), none, "espaces de travail");

    l.page = "effects";
    l.section = "Animations et ombres";
    l.toggle("effects.all", "Effets", "Ombres et transparence. À couper sur un PC lent.", "true", x("xfwm4", "/general/use_compositing", "bool"), none, "composition rapide");
    l.toggle("effects.shadow", "Ombre des fenêtres", "", "true", x("xfwm4", "/general/show_frame_shadow", "bool"), none);
    l.toggle("effects.shadow-menu", "Ombre des menus", "", "true", x("xfwm4", "/general/show_popup_shadow", "bool"), none);
    l.toggle("effects.shadow-bar", "Ombre de la barre", "", "false", x("xfwm4", "/general/show_dock_shadow", "bool"), none);
    l.choice("effects.speed", "Vitesse des animations", "", "1", none, k("kdeglobals", "KDE", "AnimationDurationFactor"), {{"0", "Aucune animation"}, {"0.25", "Très rapide"}, {"0.5", "Rapide"}, {"1", "Normale"}, {"2", "Lente"}}, "rapide lent");
    l.toggle("effects.blur", "Flou derrière la transparence", "", "true", none, k("kwinrc", "Plugins", "blurEnabled"));
    l.number("effects.blur-strength", "Force du flou", "", "8", none, k("kwinrc", "Effect-blur", "BlurStrength"), 1, 15);
    l.toggle("effects.lamp", "Lampe magique en réduisant", "", "true", none, k("kwinrc", "Plugins", "magiclampEnabled"));
    l.toggle("effects.wobbly", "Fenêtres en gelée", "", "false", none, k("kwinrc", "Plugins", "wobblywindowsEnabled"), "molles");
    l.toggle("effects.slide", "Glisser entre les bureaux", "", "true", none, k("kwinrc", "Plugins", "slideEnabled"));
    l.toggle("effects.dim", "Assombrir les fenêtres inactives", "", "false", none, k("kwinrc", "Plugins", "diminactiveEnabled"));
    l.toggle("effects.shake", "Agrandir le pointeur en secouant la souris", "", "true", none, k("kwinrc", "Plugins", "shakecursorEnabled"), "curseur");
    l.section = "Transparence";
    l.number("effects.opacity-move", "Fenêtre qu'on déplace", "", "92", x("xfwm4", "/general/move_opacity", "int"), none, 10, 100, "%", "opacité");
    l.number("effects.opacity-idle", "Fenêtres inactives", "", "100", x("xfwm4", "/general/inactive_opacity", "int"), none, 10, 100, "%", "opacité");
    l.number("effects.opacity-frame", "Bords des fenêtres", "", "100", x("xfwm4", "/general/frame_opacity", "int"), none, 10, 100, "%", "opacité");
    l.number("effects.opacity-menu", "Menus", "", "100", x("xfwm4", "/general/popup_opacity", "int"), none, 10, 100, "%", "opacité");
    l.toggle("effects.translucent", "Transparence en déplaçant une fenêtre", "", "false", none, k("kwinrc", "Plugins", "translucencyEnabled"), "opacité");

    l.page = "desktop";
    l.section = "Icônes du bureau";
    l.choice("desktop.icons", "Montrer", "", "2", x("xfce4-desktop", "/desktop-icons/style", "int"), none, {{"0", "Aucune icône"}, {"1", "Les fenêtres réduites"}, {"2", "Les fichiers du bureau"}}, "cacher");
    l.number("desktop.icon-size", "Taille", "", "48", x("xfce4-desktop", "/desktop-icons/icon-size", "uint"), none, 16, 192, "px");
    l.toggle("desktop.home", "Dossier personnel", "", "true", x("xfce4-desktop", "/desktop-icons/file-icons/show-home", "bool"), none);
    l.toggle("desktop.trash", "Corbeille", "", "true", x("xfce4-desktop", "/desktop-icons/file-icons/show-trash", "bool"), none);
    l.toggle("desktop.disk", "Système de fichiers", "", "true", x("xfce4-desktop", "/desktop-icons/file-icons/show-filesystem", "bool"), none, "disque");
    l.toggle("desktop.usb", "Clés USB et disques", "", "true", x("xfce4-desktop", "/desktop-icons/file-icons/show-removable", "bool"), none);
    l.toggle("desktop.single-click", "Ouvrir avec un seul clic", "", "false", x("xfce4-desktop", "/desktop-icons/single-click", "bool"), k("kdeglobals", "KDE", "SingleClick"), "souris fichiers");
    l.section = "Clic sur le bureau";
    l.toggle("desktop.menu", "Menu du clic droit", "", "true", x("xfce4-desktop", "/desktop-menu/show", "bool"), none);
    l.section = "Fichiers";
    l.toggle("files.hidden", "Montrer les fichiers cachés", "", "false", x("thunar", "/last-show-hidden", "bool"), none, "thunar");
    l.choice("files.view", "Présentation des dossiers", "", "ThunarIconView", x("thunar", "/last-view", "string"), none, {{"ThunarIconView", "Icônes"}, {"ThunarDetailsView", "Détails"}, {"ThunarCompactView", "Compacte"}}, "thunar liste");
    l.toggle("files.single-click", "Ouvrir les dossiers avec un seul clic", "", "false", x("thunar", "/misc-single-click", "bool"), none, "thunar souris");

    l.page = "input";
    l.section = "Clavier";
    l.toggle("keyboard.repeat", "Répéter une touche maintenue", "", "true", x("keyboards", "/Default/KeyRepeat", "bool"), none);
    l.number("keyboard.delay", "Attente avant de répéter", "", "500", x("keyboards", "/Default/KeyRepeat/Delay", "int"), k("kcminputrc", "Keyboard", "RepeatDelay"), 100, 2000, "ms");
    l.number("keyboard.rate", "Vitesse de répétition", "", "20", x("keyboards", "/Default/KeyRepeat/Rate", "int"), k("kcminputrc", "Keyboard", "RepeatRate"), 1, 100, "/s");
    l.toggle("keyboard.numlock", "Allumer Verr. Num. au démarrage", "", "true", x("keyboards", "/Default/Numlock", "bool"), none, "pavé numérique chiffres");
    l.choice("keyboard.numlock-kde", "Verr. Num. au démarrage", "", "2", none, k("kcminputrc", "Keyboard", "NumLock"), {{"0", "Allumé"}, {"1", "Éteint"}, {"2", "Comme avant"}}, "pavé numérique chiffres");
    l.toggle("keyboard.blink", "Curseur de texte clignotant", "", "true", x("xsettings", "/Net/CursorBlink", "bool"), none);
    l.section = "Souris";
    l.number("mouse.double-click", "Temps du double-clic", "", "400", x("xsettings", "/Net/DoubleClickTime", "int"), k("kdeglobals", "KDE", "DoubleClickInterval"), 100, 2000, "ms");
    l.number("mouse.drag", "Distance avant de glisser", "", "8", x("xsettings", "/Net/DndDragThreshold", "int"), k("kdeglobals", "KDE", "StartDragDist"), 1, 50, "px");

    l.page = "network";
    l.section = "Sans fil";
    l.toggle("network.wifi", "Wi-Fi", "", "true", f("wifi"), f("wifi"), "internet");
    l.here_only();
    l.toggle("network.bluetooth", "Bluetooth", "", "false", f("bluetooth"), f("bluetooth"), "casque manette");
    l.here_only();

    l.page = "apps";
    l.section = "Programmes par défaut";
    const auto program = [&](const char *id, const char *title, const char *types) {
        l.pick(id, title, "", f("program"), f("program"), types, "ouvrir avec défaut");
        l.here_only();
    };
    program("apps.web", "Pages web", "open:x-scheme-handler/http,x-scheme-handler/https,text/html");
    program("apps.mail", "Courrier", "open:x-scheme-handler/mailto");
    program("apps.files", "Dossiers", "open:inode/directory");
    program("apps.text", "Textes", "open:text/plain");
    program("apps.pictures", "Images", "open:image/png,image/jpeg,image/webp,image/gif,image/bmp");
    program("apps.video", "Vidéos", "open:video/mp4,video/x-matroska,video/webm,video/quicktime,video/x-msvideo");
    program("apps.music", "Musique", "open:audio/mpeg,audio/flac,audio/ogg,audio/x-wav,audio/mp4");
    program("apps.pdf", "PDF", "open:application/pdf");

    l.page = "time";
    l.section = "Date et heure";
    l.toggle("time.network", "Régler l'heure par Internet", "Demande le mot de passe", "true", f("command", "timedatectl"), f("command", "timedatectl"), "ntp");
    l.here_only();
    l.pick("time.zone", "Fuseau horaire", "Demande le mot de passe", f("command", "timedatectl"), f("command", "timedatectl"), "zones", "pays ville");
    l.here_only();

    l.page = "security";
    l.section = "Verrouillage";
    l.toggle("lock.saver", "Économiseur d'écran", "", "true", x("xfce4-screensaver", "/saver/enabled", "bool"), none, "veille");
    l.number("lock.delay", "Attente avant l'économiseur", "", "5", x("xfce4-screensaver", "/saver/idle-activation/delay", "int"), k("kscreenlockerrc", "Daemon", "Timeout"), 1, 120, "min", "verrouiller");
    l.toggle("lock.on", "Demander le mot de passe au retour", "", "true", x("xfce4-screensaver", "/lock/enabled", "bool"), k("kscreenlockerrc", "Daemon", "Autolock"), "verrouiller écran");
    l.toggle("lock.sleep", "Verrouiller en sortant de veille", "", "true", x("xfce4-power-manager", "/xfce4-power-manager/lock-screen-suspend-hibernate", "bool"), k("kscreenlockerrc", "Daemon", "LockOnResume"), "mot de passe");

    l.page = "login";
    l.section = "Fond";
    // For the whole PC: never part of somebody's saved profile.
    const std::size_t first = l.all.size();
    l.add("login.wallpaper", Kind::picture, "Image", "JPEG ou PNG, 25 Mo au maximum. Demande le mot de passe, comme toute cette page.", "", f("login", "wallpaper"), f("login", "wallpaper"), "fond écran connexion photo");
    l.add("login.color", Kind::color, "Couleur unie", "À la place de l'image", "", f("login", "color"), f("login", "color"), "fond écran connexion");
    l.section = "Présentation";
    l.choice("login.theme", "Couleurs", "", "dark", f("login", "theme"), none, {{"dark", "Sombres"}, {"light", "Claires"}}, "connexion thème mode");
    l.choice("login.place", "Place de la fenêtre", "", "center", f("login", "place"), none, {{"left", "À gauche"}, {"center", "Au milieu"}, {"right", "À droite"}}, "connexion position");
    l.choice("login.bar", "Barre de l'écran de connexion", "Heure, arrêt et choix de la session", "top", f("login", "bar"), none, {{"top", "En haut"}, {"bottom", "En bas"}}, "position");
    l.choice("login.format", "Horloge", "", "time", f("login", "format"), none, {{"time", "14:05"}, {"seconds", "14:05:30"}, {"date", "vendredi 25 décembre, 14:05"}}, "connexion heure date");
    l.toggle("login.clock", "Montrer l'horloge", "", "true", none, f("login", "clock"), "connexion heure date");
    l.toggle("login.photo", "Montrer la photo du compte", "", "true", f("login", "photo"), none, "connexion avatar image");
    l.number("login.size", "Taille du texte", "", "11", f("login", "size"), f("login", "size"), 8, 20, "", "connexion police");
    for (std::size_t i = first; i < l.all.size(); i++) l.all[i].personal = false;

    l.page = "access";
    l.section = "Clavier";
    l.toggle("access.sticky", "Touches rémanentes", "Maj, Ctrl et Alt restent enfoncées : une touche à la fois suffit", "false", x("accessibility", "/StickyKeys", "bool"), none, "handicap accessibilité");
    l.toggle("access.slow", "Touches lentes", "Ignore les appuis trop courts", "false", x("accessibility", "/SlowKeys", "bool"), none, "handicap accessibilité");
    l.toggle("access.bounce", "Ignorer les doubles frappes", "", "false", x("accessibility", "/BounceKeys", "bool"), none, "handicap accessibilité rebond");
    l.toggle("access.mouse", "Souris au pavé numérique", "", "false", x("accessibility", "/MouseKeys", "bool"), none, "handicap accessibilité");
    return l.all;
}

}

const std::vector<Page> &pages()
{
    static const std::vector<Page> list = {
        {"system", "Système", "computer"}, {"look", "Apparence", "preferences-desktop-theme"}, {"display", "Écran", "video-display"},
        {"bar", "Barre et menu", "preferences-desktop"}, {"windows", "Fenêtres", "preferences-system-windows"}, {"effects", "Effets", "preferences-desktop-effects"},
        {"desktop", "Bureau et fichiers", "user-desktop"}, {"input", "Clavier et souris", "input-keyboard"}, {"network", "Réseau et Bluetooth", "network-wireless"},
        {"apps", "Applications", "applications-other"}, {"time", "Heure et langue", "preferences-system-time"}, {"security", "Sécurité", "security-high"},
        {"login", "Écran de connexion", "system-users"}, {"access", "Accessibilité", "preferences-desktop-accessibility"}, {"update", "Mises à jour", "system-software-update"}, {"profile", "Sauvegarde des réglages", "document-save"},
        {"more", "Tous les détails", "preferences-system"}};
    return list;
}

const std::vector<Setting> &catalog()
{
    static const std::vector<Setting> list = build();
    return list;
}

const std::vector<Tool> &tools()
{
    static const std::string terminal = "/usr/local/lib/nexora/run-in-terminal";
    static const std::vector<Tool> list = {
        {"system", "Énergie en détail", "Veille, batterie, boutons", "batterie veille", {{"systemsettings", "kcm_powerdevilprofilesconfig"}, {"xfce4-power-manager-settings"}}},
        {"system", "Son en détail", "Sorties, micro, volume de chaque programme", "micro casque haut-parleur", {{"systemsettings", "kcm_pulseaudio"}, {"pavucontrol"}}},
        {"system", "Notifications en détail", "Choisir programme par programme", "", {{"systemsettings", "kcm_notifications"}, {"xfce4-notifyd-config"}}},
        {"system", "Informations sur ce PC", "", "matériel version", {{"kinfocenter"}, {"xfce4-about"}}},
        {"system", "Imprimantes", "", "imprimer scanner", {{"systemsettings", "kcm_printer_manager"}, {"system-config-printer"}, {"xdg-open", "http://localhost:631/admin"}}},
        {"look", "Installer d'autres thèmes", "Couleurs, icônes, pointeurs", "télécharger", {{"systemsettings", "kcm_lookandfeel"}, {"xfce4-appearance-settings"}}},
        {"display", "Résolution et plusieurs écrans", "Fréquence, rotation, écran principal", "moniteur hz", {{"systemsettings", "kcm_kscreen"}, {"xfce4-display-settings"}}},
        {"bar", "Ajouter ou retirer des éléments", "Boutons, raccourcis, moniteurs, ordre", "plugin widget icônes panneau", {{"xfce4-panel", "--preferences"}}},
        {"windows", "Fenêtres en détail", "", "", {{"systemsettings", "kcm_kwinoptions"}, {"xfwm4-settings"}}},
        {"windows", "Autres comportements des fenêtres", "", "", {{"systemsettings", "kcm_kwinrules"}, {"xfwm4-tweaks-settings"}}},
        {"effects", "Tous les effets", "", "", {{"systemsettings", "kcm_kwin_effects"}, {"xfwm4-tweaks-settings"}}},
        {"desktop", "Bureau en détail", "Un fond par écran ou par bureau, diaporama", "fond écran", {{"xfdesktop-settings"}}},
        {"desktop", "Fichiers en détail", "", "", {{"thunar-settings"}, {"systemsettings", "kcm_workspace"}}},
        {"input", "Raccourcis clavier", "Choisir la touche de chaque action", "raccourcis touches", {{"systemsettings", "kcm_keys"}, {"xfce4-keyboard-settings"}}},
        {"input", "Souris et pavé tactile", "Vitesse, sens du défilement, tape pour cliquer", "touchpad", {{"systemsettings", "kcm_mouse"}, {"xfce4-mouse-settings"}}},
        {"network", "Connexions", "Wi-Fi, câble, adresses", "internet ip dns", {{"systemsettings", "kcm_networkmanagement"}, {"nm-connection-editor"}}},
        {"network", "Appareils Bluetooth", "Associer, connecter, voir la batterie", "casque manette souris", {{"systemsettings", "kcm_bluetooth"}, {"nexora-bluetooth-center"}}},
        {"network", "VPN", "", "", {{"nexora-vpn-center"}}},
        {"apps", "Tous les types de fichiers", "", "ouvrir avec extension", {{"systemsettings", "kcm_filetypes"}, {"xfce4-mime-settings"}}},
        {"apps", "Ajouter un programme au démarrage", "", "autostart", {{"systemsettings", "kcm_autostart"}, {"xfce4-session-settings"}}},
        {"time", "Langue et clavier", "Tout le système. Demande le mot de passe.", "azerty qwerty français", {{"nexora-welcome", "--language"}}},
        {"security", "NEXORA Security", "Pare-feu, clés USB, alertes", "firewall", {{"nexora-security-center"}}},
        {"security", "NEXORA Antivirus", "Analyser, mettre en quarantaine, surveiller les téléchargements", "virus malware clamav", {{"nexora-antivirus-center"}}},
        {"security", "Écran de verrouillage", "", "économiseur", {{"systemsettings", "kcm_screenlocker"}, {"xfce4-screensaver-preferences"}}},
        {"security", "Comptes et mot de passe", "", "utilisateur photo", {{"systemsettings", "kcm_users"}, {terminal, "passwd"}}},
        {"access", "Accessibilité en détail", "", "handicap", {{"systemsettings", "kcm_access"}, {"xfce4-accessibility-settings"}}},
        {"update", "Mettre le système à jour", "Un point de retour est créé avant", "", {{terminal, "nexora-update"}}},
        {"update", "Points de retour", "Revenir à un état précédent du système", "restaurer annuler timeshift", {{"nexora-snapshots-center"}}},
        {"update", "Sauvegarde des documents", "Une copie de tes fichiers sur un autre disque", "restaurer copie clé usb disque externe", {{"nexora-backup-center"}}},
        {"update", "Pilote NVIDIA", "", "carte graphique driver", {{terminal, "nexora-drivers"}}},
        {"update", "Firmware du PC", "BIOS, SSD, station d'accueil", "bios", {{terminal, "nexora-firmware"}}},
        {"more", "Réglages du bureau", "Toutes les fenêtres de réglages fournies avec le bureau", "", {{"systemsettings"}, {"xfce4-settings-manager"}}},
        {"more", "Éditeur de réglages", "Chaque valeur du bureau, une par une. Pour les connaisseurs.", "xfconf avancé", {{"xfce4-settings-editor"}}},
    };
    return list;
}

}
