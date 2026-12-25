#pragma once

#include "snapshots/plan.hpp"

#include <functional>
#include <set>
#include <string>
#include <vector>

// The states of the system on a real Btrfs disk. Everything here needs root, except
// where() and shown().
//
//   @                         the system that starts every day
//   @snapshots/ID/system      a state, that nothing can change
//   @snapshots/ID/trial       its copy, on which the boot menu starts the PC
//   /boot/nexora/HASH/...     the kernels of the states: the boot partition is not Btrfs
namespace nexora::snapshots {

enum class Mode {
    none,     // this PC does not use Btrfs, or not in a way we know
    normal,
    trial,    // started on a state, from the boot menu
    replaced, // went back to a state, and has not started again since
};

struct Place {
    Mode mode = Mode::none;
    std::string device;  // /dev/mapper/nexora-root
    std::string running; // the volume of the running system
    std::string state;   // in a trial: which one
    bool boot = false;   // the kernels are in a partition of their own, with GRUB
};
Place where();

// The list that every program may read, without the rights to open the volumes.
std::vector<State> shown();

using Say = std::function<void(const std::string &)>;

class Store {
public:
    explicit Store(Say say); // throws nexora::Error when there is nothing to work with
    ~Store();
    Store(const Store &) = delete;
    Store &operator=(const Store &) = delete;

    const Place &place() const { return place_; }
    std::vector<State> states() const;
    State create(const std::string &why, bool automatic);
    void remove(const std::string &id);
    // Makes a state the system that starts every day. The one it replaces becomes a
    // state too: this can be undone like the rest.
    void go_back(const std::string &id);
    // At startup: a trial leaves marks on its copy, which is made again after.
    void tidy();

private:
    std::string top(const std::string &path) const;
    std::string main_volume() const;
    State make(const std::string &volume, const std::string &why, bool automatic);
    void ask_tidy() const;
    void copy_boot_files(State &state);
    void write_menu();
    void prune();
    void discard(const std::string &volume);
    void open_system(const std::string &volume, const std::string &boot);
    void close_system();
    void inside(std::vector<std::string> command, const std::string &failure) const;
    std::set<std::string> prepare_kernels(const std::string &volume);
    void install_kernels(const std::set<std::string> &kernels);
    void save(const State &state) const;

    Place place_;
    Say say_;
    int lock_ = -1;
};

} // namespace nexora::snapshots
