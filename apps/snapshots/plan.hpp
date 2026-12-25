#pragma once

#include <string>
#include <vector>

// What nexora-snapshots decides, apart from what it does to the disk: this part has no
// need for Btrfs, and its tests run anywhere.
namespace nexora::snapshots {

// A state of the system that the PC can go back to.
struct State {
    std::string id;  // 20261225-001530, also the name of its folder
    std::string why; // "avant la mise à jour de 12 logiciels"
    long long when = 0;
    bool automatic = true; // made by pacman: the oldest ones go away by themselves
    bool tried = false;    // the PC has started on it since its trial copy was made
    std::string kernel;    // 7.3.10-arch1-1
    // What the boot menu needs, empty when the PC does not start with GRUB.
    std::vector<std::string> entry;
    std::vector<std::string> files; // copies in the boot partition: hash/vmlinuz-linux
};

State read_about(const std::string &text);
std::string write_about(const State &state);

// "20261225-001530" and nothing else: it ends up in paths and in commands of root.
bool valid(const std::string &id);
std::string id_of(long long when);
std::string date_text(long long when);

// The entry of the boot menu that starts the PC every day: the lines between its
// braces, and the files it reads, relative to the boot partition.
struct Entry {
    std::vector<std::string> lines;
    std::string kernel;
    std::vector<std::string> images;
    bool found() const { return !kernel.empty(); }
};
Entry daily_entry(const std::string &grub);

// The same lines, for a state: its own kernel, its own copy of the system.
//   volume   "@snapshots/ID/trial"
//   copies   where each file of the entry went, in the same order: kernel, then images
std::vector<std::string> entry_for(const Entry &daily, const std::string &volume, const std::string &id, const std::vector<std::string> &copies);

// The file that the menu of GRUB reads. The newest state comes first.
std::string menu(std::vector<State> states);

// Why pacman is about to change the system, from the packages it names.
std::string reason(const std::vector<std::string> &packages, const std::vector<std::string> &installed);

// Which states leave to make room, oldest first: only those made by pacman, and never
// the last one.
std::vector<std::string> outdated(std::vector<State> states, std::size_t keep);

// "/@" out of the options or the root of a mounted file system: "@".
std::string volume_name(std::string root);

} // namespace nexora::snapshots
