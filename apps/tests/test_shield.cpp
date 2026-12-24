#include "shield/judge.hpp"

#include <cstdio>
#include <cstring>
#include <iostream>
#include <random>

using namespace nexora::shield;

namespace {

int failed = 0;

void check(const std::string &name, bool good)
{
    std::cout << (good ? "ok   " : "FAIL ") << name << '\n';
    failed += !good;
}

constexpr std::uint64_t second = 1000000000ull;

// A machine that only exists here.
struct Machine : Eyes {
    std::map<std::uint32_t, Program> programs;
    std::map<std::string, std::string> files;
    std::set<std::string> yes;

    std::optional<Program> program(const Who &who) override
    {
        const auto found = programs.find(who.pid);
        return found == programs.end() ? std::nullopt : std::optional<Program>(found->second);
    }
    std::optional<Sample> sample(const std::string &path) override
    {
        const auto found = files.find(path);
        if (found == files.end()) return std::nullopt;
        return Sample {found->second.substr(0, 4096), found->second.size()};
    }
    bool exists(const std::string &path) override { return files.count(path) != 0; }
    bool allowed(const Program &program, Kind) override { return yes.count(program.path) != 0; }
};

std::string noise(std::size_t size, unsigned seed = 1)
{
    std::mt19937 random(seed);
    std::string text(size, 0);
    for (char &c : text) c = static_cast<char>(random() & 0xff);
    return text;
}

std::string words(std::size_t size)
{
    std::string text;
    while (text.size() < size) text += "Cher voisin, merci pour les tomates de dimanche. ";
    return text;
}

struct Scene {
    Machine machine;
    Judge judge {machine};
    std::uint64_t now = 1000 * second;
    std::vector<Finding> found;

    Scene()
    {
        machine.programs[10] = {"/usr/bin/plasmashell", true, true, false};
        machine.programs[20] = {"/usr/bin/bash", true, true, false}; // a terminal
    }

    shield_event event(shield_kind kind, std::vector<std::uint32_t> family, const std::string &path = "", unsigned flags = 0, const std::string &name = "", const std::string &other = "")
    {
        shield_event e {};
        e.when = now;
        e.kind = kind;
        e.flags = flags;
        e.user = 1000;
        for (std::size_t i = 0; i < SHIELD_FAMILY; i++) e.family[i] = {i < family.size() ? family[i] * 100ull : 1, i < family.size() ? family[i] : 1, 0};
        std::snprintf(e.path, sizeof(e.path), "%s", path.c_str());
        std::snprintf(e.name, sizeof(e.name), "%s", name.c_str());
        std::snprintf(e.other, sizeof(e.other), "%s", other.c_str());
        std::snprintf(e.program, sizeof(e.program), "program");
        return e;
    }
    void add(std::vector<Finding> more) { found.insert(found.end(), more.begin(), more.end()); }
    void see(const shield_event &e) { add(judge.see(e)); }
    void wait(std::uint64_t time)
    {
        const std::uint64_t end = now + time;
        while (now < end) { now += second / 20; add(judge.tick(now)); }
    }
    bool only(Kind kind) const { return found.size() == 1 && found[0].kind == kind; }
};

std::string doc(int i, const char *end = ".pdf") { return "/home/sam/Documents/lettre " + std::to_string(i) + end; }

void content()
{
    check("content: an encrypted PDF is spoiled, a real one is not", spoiled("a.pdf", {noise(4096), 4096}) && !spoiled("a.pdf", {"%PDF-1.7\n" + noise(4000), 4009}));
    check("content: a real photo, a Word file and an archive are fine", !spoiled("a.jpg", {"\xFF\xD8\xFF\xE0" + noise(4000), 4004}) && !spoiled("a.docx", {"PK\x03\x04" + noise(4000), 4004}) && !spoiled("a.pdf.gz", {"\x1F\x8B\x08" + noise(4000), 4003}));
    std::string film(4, 0);
    film += "ftypisom" + noise(4000);
    check("content: a film says its type a little later", !spoiled("a.mp4", {film, film.size()}));
    check("content: text stays text", !spoiled("a.txt", {words(4096), 4096}) && !spoiled("a.pdf", {words(300), 300}) && spoiled("a.txt", {noise(300), 300}) && spoiled("a.txt", {noise(4096), 4096}));
    std::string base64;
    for (const char c : noise(4096)) base64 += "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/"[static_cast<unsigned char>(c) & 63];
    check("content: a certificate in a text file is not spoiled", !spoiled("a.txt", {base64, base64.size()}));
    check("content: too short to say", !spoiled("a.txt", {noise(40), 40}));
    unsigned wrong = 0;
    for (unsigned seed = 1; seed < 400; seed++) wrong += !spoiled("a.pdf", {noise(128 + seed * 7, seed), 1});
    // By chance, noise may begin like a real file. Rare enough for eight files.
    check("content: encrypted files of any size are recognised (" + std::to_string(wrong) + " missed of 399)", wrong <= 6);
}

void ransom()
{
    {
        Scene s;
        s.machine.programs[50] = {"/home/sam/Downloads/facture", false, false, false};
        for (int i = 0; i < 8; i++) { s.machine.files[doc(i)] = noise(5000, i); s.see(s.event(SHIELD_CHANGE, {50, 20, 10}, doc(i))); }
        s.wait(second);
        check("ransom: files made unreadable in place", s.only(Kind::ransom) && s.found[0].pause && s.found[0].files == 8 && s.found[0].program == "/home/sam/Downloads/facture" && s.found[0].who.pid == 50);
    }
    {
        Scene s;
        s.machine.programs[50] = {"/home/sam/x", false, false, false};
        for (int i = 0; i < 7; i++) { s.machine.files[doc(i)] = noise(5000, i); s.see(s.event(SHIELD_CHANGE, {50, 10}, doc(i))); }
        for (int i = 0; i < 9; i++) s.see(s.event(SHIELD_CHANGE, {50, 10}, doc(1)));
        s.wait(10 * second);
        check("ransom: seven files, one of them opened ten times, are not eight", s.found.empty() && !s.judge.busy());
    }
    {
        // A script that starts one small program per file.
        Scene s;
        s.machine.programs[40] = {"/home/sam/x.sh", false, false, false};
        for (int i = 0; i < 9; i++) {
            const std::uint32_t pid = 100 + i;
            if (i % 2) s.machine.programs[pid] = {"/usr/bin/openssl", true, false, false};
            s.machine.files[doc(i, ".pdf.locked")] = noise(5000, i);
            s.see(s.event(SHIELD_CHANGE, {pid, 40, 20, 10}, doc(i, ".pdf.locked"), SHIELD_NEW));
        }
        s.wait(second);
        check("ransom: one program per file, new names, originals gone", s.only(Kind::ransom) && s.found[0].who.pid == 40 && s.found[0].program == "/home/sam/x.sh");
    }
    {
        Scene s;
        s.machine.programs[50] = {"/home/sam/x", false, false, false};
        for (int i = 0; i < 8; i++) {
            const std::string name = "lettre " + std::to_string(i) + ".pdf";
            s.machine.files["/home/sam/Documents/" + name + ".locked"] = noise(5000, i);
            s.see(s.event(SHIELD_RENAME, {50, 10}, "/home/sam/Documents", 0, name + ".locked", name));
        }
        s.wait(second);
        check("ransom: files renamed after", s.only(Kind::ransom) && s.found[0].files == 8);
    }
    {
        Scene s;
        s.machine.programs[50] = {"/home/sam/x", false, false, false};
        for (int i = 0; i < 9; i++) {
            const std::string path = "/home/sam/Documents/" + std::to_string(i * 7919) + ".zzz";
            s.machine.files[path] = noise(5000, i);
            s.see(s.event(SHIELD_CHANGE, {50, 10}, path, SHIELD_NEW));
        }
        s.wait(second);
        const bool quiet = s.found.empty();
        for (int i = 0; i < 9; i++) s.see(s.event(SHIELD_DELETE, {50, 10}, "/home/sam/Documents", 0, "photo" + std::to_string(i) + ".jpg"));
        check("ransom: names without any sense, then the originals deleted", quiet && s.only(Kind::ransom));
    }
    {
        // Every copy first, every original after.
        Scene s;
        s.machine.programs[50] = {"/home/sam/x", false, false, false};
        for (int i = 0; i < 9; i++) {
            s.machine.files[doc(i, ".pdf")] = "%PDF-1.7" + noise(4000, i);
            s.machine.files[doc(i, ".pdf.locked")] = noise(5000, i);
            s.see(s.event(SHIELD_CHANGE, {50, 10}, doc(i, ".pdf.locked"), SHIELD_NEW));
        }
        s.wait(10 * second);
        const bool quiet = s.found.empty();
        // Over before anybody looks: its name is still known.
        s.machine.programs.erase(50);
        for (int i = 0; i < 9; i++) {
            const std::string path = doc(i, ".pdf");
            s.machine.files.erase(path);
            s.see(s.event(SHIELD_DELETE, {50, 10}, path.substr(0, path.rfind('/')), 0, path.substr(path.rfind('/') + 1)));
        }
        check("ransom: all the copies, then all the originals deleted", quiet && s.only(Kind::ransom) && s.found[0].program == "/home/sam/x");
    }
    {
        // A folder is put in an archive, deleted, opened again, and copied with a password.
        Scene s;
        s.machine.programs[50] = {"/home/sam/save.sh", false, false, false};
        s.machine.files["/home/sam/Documents/notes.txt"] = words(500);
        s.see(s.event(SHIELD_CHANGE, {50, 10}, "/home/sam/Documents/notes.txt"));
        for (int i = 0; i < 40; i++) {
            const std::string path = doc(i, ".pdf");
            s.see(s.event(SHIELD_DELETE, {50, 10}, path.substr(0, path.rfind('/')), 0, path.substr(path.rfind('/') + 1)));
        }
        for (int i = 0; i < 40; i++) {
            s.machine.files[doc(i, ".pdf")] = "%PDF-1.7" + noise(4000, i);
            s.machine.files[doc(i, ".pdf.enc")] = noise(5000, i);
            s.see(s.event(SHIELD_CHANGE, {50, 10}, doc(i, ".pdf.enc"), SHIELD_NEW));
        }
        s.wait(10 * second);
        s.machine.files[doc(41, ".zzz")] = noise(5000, 41);
        s.see(s.event(SHIELD_CHANGE, {50, 10}, doc(41, ".zzz"), SHIELD_NEW));
        s.wait(10 * second);
        check("ordinary: documents that came back from an archive, and copies with a password", s.found.empty());
    }
    {
        Scene s;
        s.machine.programs[50] = {"/home/sam/x", false, false, false};
        for (int i = 0; i < 12; i++) { s.machine.files[doc(i)] = noise(5000, i); s.see(s.event(SHIELD_CHANGE, {50, 10}, doc(i))); s.wait(8 * second); }
        check("ransom: eight files in more than half a minute are not said to be one attack", s.found.empty());
    }
    {
        Scene s;
        s.machine.programs[50] = {"/home/sam/coffre", false, false, false};
        s.machine.yes.insert("/home/sam/coffre");
        for (int i = 0; i < 20; i++) { s.machine.files[doc(i)] = noise(5000, i); s.see(s.event(SHIELD_CHANGE, {50, 10}, doc(i))); }
        s.wait(second);
        check("ransom: a program that the person accepted goes on", s.found.empty());
    }
    {
        Scene s;
        for (int i = 0; i < 20; i++) { s.machine.files[doc(i)] = noise(5000, i); s.see(s.event(SHIELD_CHANGE, {20, 10}, doc(i))); }
        s.wait(second);
        check("ransom: the terminal itself is told, never stopped", s.only(Kind::ransom) && !s.found[0].pause);
    }
}

// Work that touches many files and is not an attack.
void ordinary()
{
    {
        Scene s;
        s.machine.programs[50] = {"/usr/bin/digikam", true, false, false};
        for (int i = 0; i < 300; i++) { s.machine.files[doc(i, ".jpg")] = "\xFF\xD8\xFF\xE1" + noise(4000, i); s.see(s.event(SHIELD_CHANGE, {50, 10}, doc(i, ".jpg"))); }
        s.wait(8 * second);
        check("ordinary: 300 photos edited", s.found.empty() && !s.judge.busy());
    }
    {
        Scene s;
        s.machine.programs[50] = {"/usr/bin/gzip", true, false, false};
        for (int i = 0; i < 40; i++) { s.machine.files[doc(i, ".txt.gz")] = "\x1F\x8B\x08" + noise(4000, i); s.see(s.event(SHIELD_CHANGE, {50, 20}, doc(i, ".txt.gz"), SHIELD_NEW)); s.see(s.event(SHIELD_DELETE, {50, 20}, "", 0, "lettre.txt")); }
        s.wait(8 * second);
        check("ordinary: gzip replaces 40 files", s.found.empty());
    }
    {
        Scene s;
        s.machine.programs[50] = {"/home/sam/chiffre.sh", false, false, false};
        for (int i = 0; i < 40; i++) { s.machine.files[doc(i)] = "%PDF-1.7" + noise(4000, i); s.machine.files[doc(i, ".pdf.gpg")] = noise(4000, i); s.see(s.event(SHIELD_CHANGE, {50, 20}, doc(i, ".pdf.gpg"), SHIELD_NEW)); }
        s.wait(8 * second);
        check("ordinary: encrypted copies next to the originals", s.found.empty());
    }
    {
        Scene s;
        s.machine.programs[50] = {"/usr/bin/node", true, false, false};
        for (int i = 0; i < 60; i++) {
            const std::string font = "/home/sam/site/dist/" + std::to_string(i) + ".woff2", code = "/home/sam/site/dist/" + std::to_string(i) + ".br";
            s.machine.files[font] = "wOF2" + noise(4000, i);
            s.machine.files[code] = noise(4000, i);
            s.see(s.event(SHIELD_CHANGE, {50, 20}, font, SHIELD_NEW));
            s.see(s.event(SHIELD_CHANGE, {50, 20}, code, SHIELD_NEW));
            s.see(s.event(SHIELD_DELETE, {50, 20}, "", 0, std::to_string(i) + ".js"));
        }
        s.wait(8 * second);
        check("ordinary: a web site is built again", s.found.empty());
    }
    {
        Scene s;
        s.machine.programs[50] = {"/home/sam/x", false, false, false};
        for (int i = 0; i < 30; i++) { const std::string path = "/home/sam/.cache/x/" + std::to_string(i) + ".jpg"; s.machine.files[path] = noise(4000, i); s.see(s.event(SHIELD_CHANGE, {50, 10}, path)); }
        s.wait(8 * second);
        check("ordinary: what a program hides for itself", s.found.empty());
    }
    {
        Scene s;
        for (int i = 0; i < 5000; i++) s.see(s.event(SHIELD_CHANGE, {50, 10}, "/home/sam/projet/target/" + std::to_string(i) + ".rmeta", SHIELD_NEW));
        check("ordinary: a big compilation costs nothing", !s.judge.busy());
    }
}

void passwords()
{
    const std::string firefox = "/home/sam/.mozilla/firefox/abc.default/logins.json", chrome = "/home/sam/.config/google-chrome/Default/Login Data";
    {
        Scene s;
        s.machine.programs[50] = {"/home/sam/Downloads/jeu-gratuit", false, false, false};
        s.see(s.event(SHIELD_SECRET, {50, 10}, firefox));
        const bool quiet = s.found.empty();
        const auto holds = s.judge.holds();
        s.now += 5 * second;
        s.see(s.event(SHIELD_CONNECT, {50, 10}, "", SHIELD_KEPT));
        check("passwords: read, then the Internet", quiet && s.only(Kind::passwords) && s.found[0].pause && s.found[0].kept && s.found[0].about == firefox);
        check("passwords: its connections are refused from the first read", holds.size() == 1 && holds[0].second && holds[0].first.pid == 50 && s.judge.holds().empty());
    }
    {
        // tar reads, curl sends, a script started both.
        Scene s;
        s.machine.programs[40] = {"/home/sam/install.sh", false, false, false};
        s.machine.programs[51] = {"/usr/bin/tar", true, false, false};
        s.machine.programs[52] = {"/usr/bin/curl", true, false, false};
        s.see(s.event(SHIELD_SECRET, {51, 40, 20}, chrome));
        s.see(s.event(SHIELD_CONNECT, {52, 40, 20}));
        check("passwords: two programs of one script", s.only(Kind::passwords) && s.found[0].who.pid == 40);
    }
    {
        Scene s;
        s.machine.programs[50] = {"/usr/lib/firefox/firefox", true, false, false};
        s.machine.programs[51] = {"/home/sam/apps/firefox/firefox", false, false, false};
        s.machine.programs[52] = {"/opt/google/chrome/chrome", true, false, false};
        for (const std::uint32_t pid : {50u, 51u}) { s.see(s.event(SHIELD_SECRET, {pid, 10}, firefox)); s.see(s.event(SHIELD_CONNECT, {pid, 10})); }
        s.see(s.event(SHIELD_SECRET, {52, 10}, chrome));
        s.see(s.event(SHIELD_CONNECT, {52, 10}));
        check("passwords: browsers read their own", s.found.empty() && s.judge.holds().empty());
    }
    {
        Scene s;
        s.machine.programs[50] = {"/home/sam/apps/discord/Discord", false, false, false};
        s.see(s.event(SHIELD_SECRET, {50, 10}, "/home/sam/.config/discord/Cookies"));
        s.see(s.event(SHIELD_CONNECT, {50, 10}));
        check("passwords: an application reads its own cookies", s.found.empty());
    }
    {
        Scene s;
        s.machine.programs[40] = {"/home/sam/deploie.sh", false, false, false};
        s.machine.programs[51] = {"/usr/bin/ssh", true, false, false};
        s.see(s.event(SHIELD_SECRET, {51, 40, 20}, "/home/sam/.ssh/id_ed25519"));
        s.see(s.event(SHIELD_CONNECT, {51, 40, 20}));
        check("passwords: ssh reads its key for a script", s.found.empty());
    }
    {
        Scene s;
        s.machine.programs[50] = {"/home/sam/x", false, false, false};
        s.see(s.event(SHIELD_SECRET, {50, 10}, firefox));
        s.now += 1700 * second;
        s.wait(second / 10);
        const bool kept = s.judge.holds().size() == 1;
        s.now += 200 * second;
        s.wait(second / 10);
        const auto freed = s.judge.holds();
        s.see(s.event(SHIELD_CONNECT, {50, 10}));
        check("passwords: after half an hour without any connection, it is free again", kept && s.found.empty() && freed.size() == 1 && !freed[0].second);
    }
    {
        Scene s;
        s.machine.programs[50] = {"/home/sam/sauvegarde", false, false, false};
        s.machine.yes.insert("/home/sam/sauvegarde");
        s.see(s.event(SHIELD_SECRET, {50, 10}, firefox));
        s.see(s.event(SHIELD_CONNECT, {50, 10}));
        check("passwords: a backup that the person accepted is not held", s.found.empty() && s.judge.holds().empty());
    }
}

void others()
{
    {
        Scene s;
        s.machine.programs[50] = {"/usr/bin/nc", true, false, false};
        s.see(s.event(SHIELD_SHELL, {50, 20}, "/usr/bin/bash"));
        check("remote: a shell answers the Internet", s.only(Kind::remote) && s.found[0].pause && s.found[0].who.pid == 50);
    }
    {
        Scene s;
        s.machine.programs[50] = {"/usr/lib/ssh/sshd-session", true, false, false};
        s.see(s.event(SHIELD_SHELL, {50, 10}, "/usr/bin/bash"));
        s.machine.programs[60] = {"/usr/lib/systemd/systemd-executor", true, false, false};
        s.see(s.event(SHIELD_SHELL, {60}, "/usr/bin/bash"));
        s.machine.programs[70] = {"/usr/bin/nc", true, false, false};
        s.see(s.event(SHIELD_SHELL, {70, 20}, "/usr/bin/git"));
        check("remote: SSH, a service of the system and other programs are fine", s.found.empty());
    }
    {
        Scene s;
        s.machine.programs[50] = {"/memfd:x (deleted)", false, false, true};
        s.see(s.event(SHIELD_RUN, {50, 20}, "/memfd:x (deleted)", SHIELD_HIDDEN));
        const bool quiet = s.found.empty();
        s.see(s.event(SHIELD_CONNECT, {50, 20}));
        check("hidden: a program without a file contacts the Internet", quiet && s.only(Kind::hidden) && !s.found[0].pause);
    }
    {
        Scene s;
        s.machine.programs[50] = {"/tmp/x", false, false, false};
        s.machine.programs[51] = {"/usr/bin/xfce4-session-settings", true, false, false};
        s.machine.programs[52] = {"/home/sam/.local/bin/outil", false, false, false};
        s.see(s.event(SHIELD_CHANGE, {51, 10}, "/home/sam/.config/autostart/a.desktop", SHIELD_NEW));
        s.see(s.event(SHIELD_CHANGE, {52, 10}, "/home/sam/.bashrc"));
        const bool quiet = s.found.empty();
        s.see(s.event(SHIELD_CHANGE, {50, 10}, "/home/sam/.config/autostart/x.desktop", SHIELD_NEW));
        check("startup: a passing program wants to come back", quiet && s.only(Kind::startup) && !s.found[0].pause);
    }
    {
        Scene s;
        s.machine.programs[50] = {"/usr/bin/kmod", true, false, false};
        s.see(s.event(SHIELD_MODULE, {50}, "/usr/lib/modules/6.18.2-arch1-1/kernel/fs/xfs/xfs.ko.zst"));
        const bool quiet = s.found.empty();
        s.see(s.event(SHIELD_MODULE, {50, 20}, "/tmp/rootkit.ko"));
        check("driver: only from where the system keeps them", quiet && s.only(Kind::driver) && s.found[0].about == "/tmp/rootkit.ko");
    }
    {
        Scene s;
        s.see(s.event(SHIELD_REFUSED, {50, 20}, "/home/sam/virus"));
        s.see(s.event(SHIELD_REFUSED, {50, 20}, "/home/sam/virus"));
        check("known: said once per try", s.only(Kind::known));
    }
    {
        // Whatever the kernel sends, the engine must not fall.
        Scene s;
        std::mt19937 random(7);
        s.machine.programs[50] = {"/home/sam/x", false, false, false};
        for (int i = 0; i < 20000; i++) {
            shield_event e {};
            for (std::size_t at = 0; at < sizeof(e); at++) reinterpret_cast<char *>(&e)[at] = static_cast<char>(random() & 0xff);
            e.kind = random() % 12;
            e.when = s.now += 1000000;
            s.judge.see(e);
            s.judge.tick(s.now);
        }
        check("strange events do not stop the engine", true);
    }
}

}

int main()
{
    content();
    ransom();
    ordinary();
    passwords();
    others();
    check("words: every kind has its own", kind_of(word(Kind::ransom)) == Kind::ransom && kind_of(word(Kind::known)) == Kind::known && !kind_of("nothing"));
    return failed != 0;
}
