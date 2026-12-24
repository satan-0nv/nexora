#pragma once

#include <functional>
#include <set>
#include <string>
#include <vector>

// NEXORA Antivirus. ClamAV recognises the viruses; this decides what to look at
// and what to do next. Nothing is ever deleted without the person asking.
//
// Paths are kept as the raw bytes the disk gives: an old file name in another
// encoding must still be found, moved and put back.
namespace nexora::antivirus {

struct Find {
    std::string path, name;
};

struct Report {
    std::vector<Find> found;   // files that ClamAV recognises
    std::vector<Find> strange; // start-up commands worth a look, and why
    unsigned long files = 0, skipped = 0;
};

struct Kept {
    std::string id, path, name, hash;
    long long when = 0;
    unsigned mode = 0600;
};

struct Signatures {
    bool program = false, present = false, daily = false;
    long days = 0;
};

struct Visit {
    long long when = 0;
    std::string kind;
    unsigned long files = 0, found = 0, skipped = 0;
};

// Exit codes that other programs rely on.
constexpr int missing = 3, suspicious = 6, no_memory = 7;

// done, total, and the file being read. Returning false stops the scan.
using Progress = std::function<void(unsigned long, unsigned long)>;

Signatures signatures();
std::vector<std::string> quick_places();
std::vector<std::string> everything();
// Every ordinary file below the targets. "skipped" counts what cannot be read.
std::vector<std::string> files_below(const std::vector<std::string> &targets, unsigned long &skipped);
Report scan(const std::vector<std::string> &targets, const Progress &progress = {});
// One line of clamscan. False when it is not about an infected file.
bool read_verdict(const std::string &line, Find &found);

// Why a command that runs by itself looks wrong, or nothing.
std::string strange_command(const std::string &command);
std::vector<Find> strange_starts();

std::string quarantine_folder();
std::vector<Kept> kept();
Kept keep(const std::string &path, const std::string &name);
// Puts the file back where it was, and stops reporting it.
Kept restore(const std::string &id);
Kept erase(const std::string &id);

std::set<std::string> ignored();
void ignore(const std::string &path);
std::string fingerprint(const std::string &path);

void remember(const std::string &kind, const Report &report);
std::vector<Visit> history();

bool guarding();
void set_guard(bool on);
std::string downloads();
// Whether a file that just arrived is worth reading: not half downloaded, and
// not a photo, a song or a film.
bool worth_reading(const std::string &path);
int guard();

// A path that survives a pipe and a command line, and back.
std::string to_uri(const std::string &path);
std::string from_uri(const std::string &text);

}
