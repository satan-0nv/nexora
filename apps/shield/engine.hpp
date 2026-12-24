#pragma once

#include "shield/judge.hpp"
#include "shield/words.hpp"

#include <string>
#include <vector>

// NEXORA Shield: a small service that watches what programs do. The kernel part
// sees, the judge decides, this one acts: it can put a program on pause, and only
// the person lets it go on or ends it. No file is ever deleted.
namespace nexora::shield {

constexpr const char *socket_path = "/run/nexora-shield/socket";
constexpr const char *state_folder = "/var/lib/nexora-shield";
constexpr const char *kernel_part = "/usr/lib/nexora/shield.bpf";

// Exit codes that other programs rely on.
constexpr int off = 3, refused = 4;

// What the engine reads on a real machine.
class Machine : public Eyes {
public:
    std::optional<Program> program(const Who &who) override;
    std::optional<Sample> sample(const std::string &path) override;
    bool exists(const std::string &path) override;
    bool allowed(const Program &program, Kind kind) override;

    void load(const std::string &folder);
    void allow(const std::string &program, Kind kind);

private:
    struct Seen { long long when; std::optional<Program> program; };
    struct Yes { Kind kind; std::string path, hash; };
    std::map<Who, Seen> seen_;
    std::vector<Yes> yes_;
    std::string file_;
};

// Whether this process is still the same one, and not a new one with its number.
bool alive(const Who &who);
// The process and everything that it started.
void signal_tree(const Who &who, int signal);
std::string hash_of(const std::string &path);

int serve();
// Sends one order to the service. Throws when it is off or when it refuses.
std::string ask(const std::string &order);
bool running();

}
