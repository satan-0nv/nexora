#include "common/process.hpp"

#include <gio/gio.h>

namespace nexora {

Result run(const std::vector<std::string> &command, const std::string &input, const std::map<std::string, std::string> &environment)
{
    std::vector<const char *> arguments;
    for (const auto &word : command) arguments.push_back(word.c_str());
    arguments.push_back(nullptr);

    Result result;
    GError *error = nullptr;
    GSubprocessLauncher *launcher = g_subprocess_launcher_new(static_cast<GSubprocessFlags>(
        G_SUBPROCESS_FLAGS_STDIN_PIPE | G_SUBPROCESS_FLAGS_STDOUT_PIPE | G_SUBPROCESS_FLAGS_STDERR_PIPE));
    g_subprocess_launcher_setenv(launcher, "LC_ALL", "C.UTF-8", TRUE);
    for (const auto &[name, value] : environment) g_subprocess_launcher_setenv(launcher, name.c_str(), value.c_str(), TRUE);
    GSubprocess *process = g_subprocess_launcher_spawnv(launcher, arguments.data(), &error);
    g_object_unref(launcher);
    if (!process) {
        result.code = 127;
        result.err = error->message;
        g_error_free(error);
        return result;
    }
    char *out = nullptr, *err = nullptr;
    if (g_subprocess_communicate_utf8(process, input.c_str(), nullptr, &out, &err, &error)) {
        result.code = g_subprocess_get_if_exited(process) ? g_subprocess_get_exit_status(process) : 128;
        result.out = out ? out : "";
        result.err = err ? err : "";
    } else {
        result.err = error->message;
        g_error_free(error);
    }
    g_free(out);
    g_free(err);
    g_object_unref(process);
    return result;
}

}
