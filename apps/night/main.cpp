#include "night/light.hpp"

#include <algorithm>
#include <X11/extensions/Xrandr.h>
#include <cmath>
#include <csignal>
#include <ctime>
#include <gio/gio.h>
#include <glib-unix.h>
#include <iostream>
#include <string>
#include <vector>

// The night mode of the XFCE editions; Plasma has its own. It only runs while the
// night mode is on, and sleeps almost all the time.

namespace {

using namespace nexora::night;

constexpr const char *channel = "nexora-night";

struct State {
    GMainLoop *loop = nullptr;
    GDBusConnection *bus = nullptr;
    Display *display = nullptr;
    bool on = false;
    double night = 4500, now = noon, wanted = noon;
    Hours hours;
    guint wake = 0, step = 0, again = 0;
};

State state;

GVariant *property(const char *name)
{
    GVariant *answer = g_dbus_connection_call_sync(state.bus, "org.xfce.Xfconf", "/org/xfce/Xfconf", "org.xfce.Xfconf", "GetProperty",
        g_variant_new("(ss)", channel, name), G_VARIANT_TYPE("(v)"), G_DBUS_CALL_FLAGS_NONE, 5000, nullptr, nullptr);
    if (!answer) return nullptr;
    GVariant *value = nullptr;
    g_variant_get(answer, "(v)", &value);
    g_variant_unref(answer);
    return value;
}

int number(const char *name, int standard, int low, int high)
{
    GVariant *value = property(name);
    if (!value) return standard;
    gint64 result = standard;
    if (g_variant_is_of_type(value, G_VARIANT_TYPE_UINT32)) result = g_variant_get_uint32(value);
    else if (g_variant_is_of_type(value, G_VARIANT_TYPE_INT32)) result = g_variant_get_int32(value);
    g_variant_unref(value);
    return static_cast<int>(std::clamp<gint64>(result, low, high));
}

void read_settings()
{
    GVariant *value = property("/on");
    state.on = value && g_variant_is_of_type(value, G_VARIANT_TYPE_BOOLEAN) && g_variant_get_boolean(value);
    if (value) g_variant_unref(value);
    state.night = number("/warmth", 4500, 1000, 6500);
    state.hours = {number("/from", 21, 0, 23) * 60, number("/to", 7, 0, 23) * 60};
}

int second_of_day()
{
    const std::time_t now = std::time(nullptr);
    std::tm local {};
    localtime_r(&now, &local);
    return local.tm_hour * 3600 + local.tm_min * 60 + local.tm_sec;
}

// Each screen output has a table that says how bright each step of a colour is.
void paint(double kelvin)
{
    const Light mix = light(kelvin);
    XRRScreenResources *screen = XRRGetScreenResourcesCurrent(state.display, DefaultRootWindow(state.display));
    if (!screen) return;
    for (int i = 0; i < screen->ncrtc; i++) {
        const int size = XRRGetCrtcGammaSize(state.display, screen->crtcs[i]);
        if (size < 2) continue;
        XRRCrtcGamma *table = XRRAllocGamma(size);
        if (!table) continue;
        for (int step = 0; step < size; step++) {
            const double value = 65535.0 * step / (size - 1);
            table->red[step] = static_cast<unsigned short>(std::lround(value * mix.red));
            table->green[step] = static_cast<unsigned short>(std::lround(value * mix.green));
            table->blue[step] = static_cast<unsigned short>(std::lround(value * mix.blue));
        }
        XRRSetCrtcGamma(state.display, screen->crtcs[i], table);
        XRRFreeGamma(table);
    }
    XRRFreeScreenResources(screen);
    XSync(state.display, False);
}

gboolean glide(gpointer)
{
    const double left = state.wanted - state.now;
    state.now = std::abs(left) < 25 ? state.wanted : state.now + left / 5;
    paint(state.now);
    if (state.now != state.wanted) return G_SOURCE_CONTINUE;
    state.step = 0;
    if (!state.on) g_main_loop_quit(state.loop);
    return G_SOURCE_REMOVE;
}

gboolean update(gpointer)
{
    if (state.wake) g_source_remove(state.wake);
    const int second = second_of_day();
    state.wanted = state.on ? warmth(second, state.hours, state.night) : noon;
    if (!state.step) state.step = g_timeout_add(40, glide, nullptr);
    // At most a quarter of an hour: the clock of the PC may be changed meanwhile.
    state.wake = g_timeout_add_seconds(static_cast<guint>(std::clamp(calm(second, state.hours), 30, 900)), +[](gpointer) -> gboolean {
        state.wake = 0;
        return update(nullptr);
    }, nullptr);
    return G_SOURCE_REMOVE;
}

// The colours are lost when a screen is plugged, or when its size changes.
void soon()
{
    if (state.again) g_source_remove(state.again);
    state.again = g_timeout_add(400, +[](gpointer) -> gboolean {
        state.again = 0;
        paint(state.now);
        return update(nullptr);
    }, nullptr);
}

gboolean screen_changed(gint, GIOCondition condition, gpointer)
{
    if (condition & (G_IO_HUP | G_IO_ERR)) {
        g_main_loop_quit(state.loop);
        return G_SOURCE_REMOVE;
    }
    while (XPending(state.display)) {
        XEvent event;
        XNextEvent(state.display, &event);
        XRRUpdateConfiguration(&event);
        soon();
    }
    return G_SOURCE_CONTINUE;
}

int status()
{
    read_settings();
    std::cout << "réglage " << (state.on ? "oui" : "non") << "  chaleur " << state.night << " K  de " << state.hours.from / 60 << " h à " << state.hours.to / 60 << " h\n";
    XRRScreenResources *screen = XRRGetScreenResourcesCurrent(state.display, DefaultRootWindow(state.display));
    if (!screen) return 1;
    for (int i = 0; i < screen->ncrtc; i++) {
        XRRCrtcGamma *table = XRRGetCrtcGammaSize(state.display, screen->crtcs[i]) > 1 ? XRRGetCrtcGamma(state.display, screen->crtcs[i]) : nullptr;
        if (!table) continue;
        const int last = table->size - 1;
        const auto part = [](unsigned short value) { return std::to_string(std::lround(value / 655.35)) + " %"; };
        std::cout << "écran " << i + 1 << "  rouge " << part(table->red[last]) << "  vert " << part(table->green[last]) << "  bleu " << part(table->blue[last]) << '\n';
        XRRFreeGamma(table);
    }
    XRRFreeScreenResources(screen);
    return 0;
}

}

int main(int argc, char **argv)
{
    const std::string command = argc > 1 ? argv[1] : "";
    if (argc > 2 || (!command.empty() && command != "status")) {
        std::cerr << "Usage : nexora-night [status]\nLe mode nuit se règle dans Paramètres, page Écran.\n";
        return 2;
    }
    state.bus = g_bus_get_sync(G_BUS_TYPE_SESSION, nullptr, nullptr);
    state.display = XOpenDisplay(nullptr);
    int event = 0, error = 0;
    if (!state.bus || !state.display || !XRRQueryExtension(state.display, &event, &error)) {
        std::cerr << "Le mode nuit a besoin d'une session XFCE ouverte.\n";
        return 3;
    }
    // A screen can be unplugged between two questions: that is not a reason to stop.
    XSetErrorHandler(+[](Display *, XErrorEvent *) { return 0; });
    if (!command.empty()) return status();

    // Only one at a time. The one that runs sees the changes by itself.
    GVariant *answer = g_dbus_connection_call_sync(state.bus, "org.freedesktop.DBus", "/org/freedesktop/DBus", "org.freedesktop.DBus", "RequestName",
        g_variant_new("(su)", "org.nexora.Night", 4u), G_VARIANT_TYPE("(u)"), G_DBUS_CALL_FLAGS_NONE, -1, nullptr, nullptr);
    guint32 owner = 0;
    if (answer) {
        g_variant_get(answer, "(u)", &owner);
        g_variant_unref(answer);
    }
    if (owner != 1) return 0;
    read_settings();
    if (!state.on) return 0;

    state.loop = g_main_loop_new(nullptr, FALSE);
    const auto changed = +[](GDBusConnection *, const char *, const char *, const char *, const char *, GVariant *parameters, gpointer) {
        const char *where = nullptr;
        g_variant_get_child(parameters, 0, "&s", &where);
        if (g_strcmp0(where, channel) != 0) return;
        read_settings();
        update(nullptr);
    };
    for (const char *signal : {"PropertyChanged", "PropertyRemoved"})
        g_dbus_connection_signal_subscribe(state.bus, "org.xfce.Xfconf", "org.xfce.Xfconf", signal, "/org/xfce/Xfconf", nullptr, G_DBUS_SIGNAL_FLAGS_NONE, changed, nullptr, nullptr);
    // After a sleep the time is another one, and some drivers forget the colours.
    if (GDBusConnection *system = g_bus_get_sync(G_BUS_TYPE_SYSTEM, nullptr, nullptr))
        g_dbus_connection_signal_subscribe(system, "org.freedesktop.login1", "org.freedesktop.login1.Manager", "PrepareForSleep", "/org/freedesktop/login1", nullptr,
            G_DBUS_SIGNAL_FLAGS_NONE, +[](GDBusConnection *, const char *, const char *, const char *, const char *, GVariant *, gpointer) { soon(); }, nullptr, nullptr);
    XRRSelectInput(state.display, DefaultRootWindow(state.display), RRScreenChangeNotifyMask | RRCrtcChangeNotifyMask | RROutputChangeNotifyMask);
    XFlush(state.display);
    g_unix_fd_add(ConnectionNumber(state.display), static_cast<GIOCondition>(G_IO_IN | G_IO_HUP | G_IO_ERR), screen_changed, nullptr);
    for (const int signal : {SIGTERM, SIGINT})
        g_unix_signal_add(signal, +[](gpointer) -> gboolean {
            paint(noon);
            g_main_loop_quit(state.loop);
            return G_SOURCE_REMOVE;
        }, nullptr);
    update(nullptr);
    g_main_loop_run(state.loop);
    XCloseDisplay(state.display);
    return 0;
}
