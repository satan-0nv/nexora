#pragma once

#include <filesystem>
#include <string>
#include <vector>

namespace nexora::security {

// The tests use folders of their own instead of the real ones.
struct UsbPlaces {
    std::filesystem::path devices = "/sys/bus/usb/devices", probe = "/sys/bus/usb/drivers_probe", settings = "/etc/nexora";
};

// A USB stick, a USB disk, or the storage part of another device.
struct Stick {
    std::string key, name;
    std::vector<std::string> interfaces;
    bool plugged = false, blocked = false, allowed = false;
};

class UsbGuard {
public:
    explicit UsbGuard(UsbPlaces places = {}) : places_(std::move(places)) {}

    bool enabled() const;
    std::vector<Stick> sticks() const;

    std::vector<Stick> turn_on();
    void turn_off();
    Stick allow(const std::string &key);
    // Says whether the stick is still in use, and so stays reachable for now.
    bool forget(const std::string &key);
    // Called by udev for each new storage interface. Gives the name of what was
    // blocked, or nothing.
    std::string plugged(const std::string &interface);

private:
    UsbPlaces places_;

    std::string attribute(const std::string &device, const char *name) const;
    bool storage(const std::string &interface) const;
    bool in_use(const std::string &interface) const;
    void authorize(const std::string &interface, bool yes) const;
    std::vector<Stick> present() const;
    std::vector<Stick> remembered() const;
    void remember(const std::vector<Stick> &list) const;
};

// Names come from the device itself, which can say anything it likes.
std::string harmless(const std::string &text, std::size_t limit = 48);
std::string sticks_to_machine(bool enabled, const std::vector<Stick> &sticks);
std::vector<Stick> sticks_from_machine(const std::string &text, bool &enabled);

}
