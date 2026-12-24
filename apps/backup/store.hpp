#pragma once

#include "backup/plan.hpp"

#include <functional>

// The part of NEXORA Sauvegarde that acts, always as the person who uses it and
// never as administrator: opens the drive, runs restic, keeps the settings.
namespace nexora::backup {

// Exit codes of the command, for the window and for systemd.
constexpr int not_ready = 3, no_drive = 4, wrong_password = 5, incomplete = 6, busy = 7;

std::string home();
std::string settings_file();
std::string password_file();
std::string last_file();

std::vector<Drive> drives();
Settings load();
void save(const Settings &settings);
Last load_last();
void save_last(const Last &last);

// The drive of the settings, opened when it was not. Closed again at the end when it
// was opened here, so that it can be unplugged without a question.
class Shelf {
public:
    // "ask": a window is there, so the system may ask for a password.
    Shelf(const std::string &uuid, bool ask);
    ~Shelf();
    Shelf(const Shelf &) = delete;
    Shelf &operator=(const Shelf &) = delete;
    const std::string &place() const { return place_; }
    const std::string &device() const { return device_; }
    bool opened_here() const { return opened_; }
    // Empties the memory of the PC into the drive, and closes it. False when some
    // other program still uses it.
    bool close();

private:
    std::string device_, place_;
    bool opened_ = false;
};

using Watch = std::function<void(const Step &)>;

// Looks for the backups that are already on a drive: "NEXORA-Sauvegarde/pc-sam".
std::vector<std::string> existing(const std::string &place);
void prepare(const std::string &uuid, const std::string &password, const std::string &join);
Last run_backup(const Settings &settings, const Shelf &shelf, const Watch &watch);
std::vector<Version> versions(const Settings &settings, const Shelf &shelf);
std::vector<Entry> files(const Settings &settings, const Shelf &shelf, const std::string &version, const std::string &folder);
// Gives the folder where it was put. Never writes over a file that exists.
std::string restore(const Settings &settings, const Shelf &shelf, const std::string &version, const std::string &path, const std::string &wanted, const Watch &watch);
void verify(const Settings &settings, const Shelf &shelf);

// Plugging the drive starts a backup. Nothing waits for it: systemd does.
void automatic(Settings &settings, bool on);

// Stops the work in progress, from the handler of a signal.
void stop();

}
