#include "common/process.hpp"

#include <gio/gio.h>

namespace nexora {

namespace {

std::string text(GBytes *bytes)
{
    gsize size = 0;
    const void *data = bytes ? g_bytes_get_data(bytes, &size) : nullptr;
    if (!data || !size) return {};
    char *valid = g_utf8_make_valid(static_cast<const char *>(data), static_cast<gssize>(size));
    const std::string result = valid;
    g_free(valid);
    return result;
}

}

// Runs a program directly, without a shell in between: a file name or a VPN name
// with quotes or ";" in it stays plain text and never becomes a command.
Result run(const std::vector<std::string> &command, const std::string &input, const std::map<std::string, std::string> &environment)
{
    std::vector<const char *> arguments;
    for (const auto &word : command) arguments.push_back(word.c_str());
    arguments.push_back(nullptr);

    Result result;
    GError *error = nullptr;
    GSubprocessLauncher *launcher = g_subprocess_launcher_new(static_cast<GSubprocessFlags>(
        G_SUBPROCESS_FLAGS_STDIN_PIPE | G_SUBPROCESS_FLAGS_STDOUT_PIPE | G_SUBPROCESS_FLAGS_STDERR_PIPE));
    // We read what nmcli and ip answer, so they must not answer in French.
    g_subprocess_launcher_setenv(launcher, "LC_ALL", "C.UTF-8", TRUE);
    for (const auto &[name, value] : environment) g_subprocess_launcher_setenv(launcher, name.c_str(), value.c_str(), TRUE);
    GSubprocess *process = g_subprocess_launcher_spawnv(launcher, arguments.data(), &error);
    g_object_unref(launcher);
    if (!process) {
        // Same number as a shell gives for "command not found".
        result.code = 127;
        result.err = error->message;
        g_error_free(error);
        return result;
    }
    // Bytes, not text: a file name can be in any old encoding, and that must not
    // make us lose the whole answer.
    GBytes *given = g_bytes_new(input.data(), input.size()), *out = nullptr, *err = nullptr;
    if (g_subprocess_communicate(process, given, nullptr, &out, &err, &error)) {
        result.code = g_subprocess_get_if_exited(process) ? g_subprocess_get_exit_status(process) : 128;
        result.out = text(out);
        result.err = text(err);
    } else {
        result.err = error->message;
        g_error_free(error);
    }
    g_bytes_unref(given);
    if (out) g_bytes_unref(out);
    if (err) g_bytes_unref(err);
    g_object_unref(process);
    return result;
}

}
