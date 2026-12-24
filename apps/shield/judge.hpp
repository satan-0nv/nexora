#pragma once

#include "shield/event.h"

#include <cstdint>
#include <deque>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <utility>
#include <vector>

// Decides whether what a program does looks like an attack. It only sees what the
// kernel tells and what "Eyes" reads, so the tests can invent any situation.
namespace nexora::shield {

enum class Kind { ransom, passwords, remote, hidden, startup, driver, known };

const char *word(Kind kind);
std::optional<Kind> kind_of(const std::string &word);

struct Who {
    std::uint32_t pid = 0;
    std::uint64_t began = 0;
    bool operator<(const Who &other) const { return pid != other.pid ? pid < other.pid : began < other.began; }
    bool operator==(const Who &other) const { return pid == other.pid && began == other.began; }
};

struct Program {
    std::string path;     // the program, or the script that it reads
    bool system = false;  // it belongs to the administrator: installed by pacman
    bool host = false;    // the desktop, a terminal...: it starts the programs of the person
    bool hidden = false;  // it is not on the disk
};

struct Sample {
    std::string head; // the first bytes
    unsigned long long size = 0;
};

class Eyes {
public:
    virtual ~Eyes() = default;
    virtual std::optional<Program> program(const Who &who) = 0;
    virtual std::optional<Sample> sample(const std::string &path) = 0;
    virtual bool exists(const std::string &path) = 0;
    // The person already said that this program may do this.
    virtual bool allowed(const Program &program, Kind kind) = 0;
};

struct Finding {
    Kind kind = Kind::known;
    Who who;
    unsigned user = 0;
    std::string program, about;
    unsigned files = 0;
    bool pause = false, kept = false; // kept: refused before anything left
};

// What a file name promises. "none" when the name says nothing.
enum class Type { none, text, picture, document, media, archive };
Type type_of(const std::string &name);
// Whether the content became unreadable: not what the name promises, and as
// random as only an encrypted file is.
bool spoiled(const std::string &name, const Sample &sample);

class Judge {
public:
    explicit Judge(Eyes &eyes) : eyes_(eyes) {}
    std::vector<Finding> see(const shield_event &event);
    // Files are read a moment after they were opened: call this often while busy().
    std::vector<Finding> tick(std::uint64_t now);
    bool busy() const { return !waiting_.empty(); }
    // The person said yes: do not stop this one again for the same thing.
    void forgive(const Who &who, Kind kind) { told_.insert({who, kind}); }

    // Programs that must not contact another machine for now, or that may again.
    std::vector<std::pair<Who, bool>> holds() { return std::exchange(holds_, {}); }

    // The names of the files that the kernel must watch.
    static std::vector<std::string> secrets();

private:
    struct File {
        std::string path, name, before; // name: what tells the type; before: the readable original
        std::uint64_t since = 0;
        int looks = 0;
        Who who;
    };
    struct Suspect {
        // When, and which file: one that is opened ten times counts once.
        // spoiled: a document that became unreadable. copies: an unreadable copy of
        // a document that is still there. strange: unreadable, and nothing says of
        // what. deleted: a document that was removed.
        std::map<std::string, std::uint64_t> spoiled, copies, strange, deleted;
        Program program; // it may be over when its files are looked at
        std::uint64_t secret = 0, hidden = 0, last = 0;
        std::string about;
        unsigned user = 0;
    };
    struct Chain {
        Who root;
        Program program;
        bool foreign = false, remote = false, suspicious = false;
    };

    using Suspects = std::map<Who, Suspect>;

    Chain follow(const shield_event &event);
    Suspects::iterator suspect_of(const shield_event &event);
    void change(const shield_event &event, const Chain &chain, const std::string &path, const std::string &name, const std::string &before, std::vector<Finding> &found);
    void ransom(const Who &who, std::uint64_t now, std::vector<Finding> &found);
    void tell(std::vector<Finding> &found, const Who &who, Kind kind, unsigned user, const Program &program, const std::string &about, unsigned files, bool pause, bool kept = false);

    Eyes &eyes_;
    Suspects suspects_;
    std::deque<File> waiting_;
    std::set<std::pair<Who, Kind>> told_;
    std::vector<std::pair<Who, bool>> holds_;
};

}
