#pragma once

#include "common/json.hpp"

#include <string>
#include <vector>

// The part of NEXORA Sauvegarde that only thinks: which drives can be used, what
// is left out, what to tell a person. It touches nothing, so every case is tested.
namespace nexora::backup {

struct Drive {
    std::string device, uuid, label, kind, place;
    long long size = 0, free = -1;
    bool removable = false;
};

// Reads the answer of lsblk. The disk of the system is never proposed: a copy that
// dies with the original is not a copy.
std::vector<Drive> read_drives(const Json &answer, const std::string &home);

struct Settings {
    std::string uuid, label, folder;
    bool secret = false, automatic = false;
    std::vector<std::string> keep, leave;
};

Settings read_settings(const std::string &text);
std::string write_settings(const Settings &settings);

struct Last {
    long long when = 0, bytes = 0, added = 0;
    long files = 0, skipped = 0;
    std::string problem;
};

Last read_last(const std::string &text);
std::string write_last(const Last &last);

struct Step {
    int percent = 0;
    long long files = 0, all_files = 0, bytes = 0, all_bytes = 0;
};

// One line of restic. False when it is not about the progress.
bool read_step(const Json &line, Step &step);

struct Version {
    std::string id;
    long long when = 0, bytes = 0;
    std::vector<std::string> folders;
};

struct Entry {
    std::string name;
    bool folder = false;
    long long size = 0, when = 0;
};

// What can always be made again, below the folder of a person.
std::vector<std::string> left_out(const std::string &home, const std::vector<std::string> &chosen);
// restic reads stars and brackets in what it leaves out: a real name must not be one.
std::string literal(const std::string &path);
// The name that systemd gives to a drive, so that plugging it starts the backup.
std::string unit_of(const std::string &uuid);
// A folder of the drive for each PC and each person.
std::string folder_of(const std::string &computer, const std::string &person);

std::string explain(int code, const std::string &messages);
std::string size_text(long long bytes);
std::string when_text(long long when, long long now);

// One value on one line, whatever a file is called.
std::string escape(const std::string &text);
std::string unescape(const std::string &text);

}
