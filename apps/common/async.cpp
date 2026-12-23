#include "common/async.hpp"

#include <gio/gio.h>
#include <memory>

namespace nexora {

namespace {

struct Call {
    GSubprocess *process;
    Done done;
};

void finished(GObject *source, GAsyncResult *result, gpointer data)
{
    const std::unique_ptr<Call> call(static_cast<Call *>(data));
    char *out = nullptr, *err = nullptr;
    GError *error = nullptr;
    const bool good = g_subprocess_communicate_utf8_finish(G_SUBPROCESS(source), result, &out, &err, &error);
    const int code = good && g_subprocess_get_if_exited(call->process) ? g_subprocess_get_exit_status(call->process) : 128;
    call->done(code, out ? out : "", good ? (err ? err : "") : error->message);
    g_clear_error(&error);
    g_free(out);
    g_free(err);
    g_object_unref(call->process);
}

}

void start(const std::vector<std::string> &command, const std::string &input, Done done)
{
    std::vector<const char *> arguments;
    for (const auto &word : command) arguments.push_back(word.c_str());
    arguments.push_back(nullptr);
    GError *error = nullptr;
    GSubprocess *process = g_subprocess_newv(arguments.data(), static_cast<GSubprocessFlags>(
        G_SUBPROCESS_FLAGS_STDIN_PIPE | G_SUBPROCESS_FLAGS_STDOUT_PIPE | G_SUBPROCESS_FLAGS_STDERR_PIPE), &error);
    if (!process) {
        done(127, "", error->message);
        g_error_free(error);
        return;
    }
    g_subprocess_communicate_utf8_async(process, input.c_str(), nullptr, finished, new Call {process, std::move(done)});
}

}
