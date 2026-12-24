#include "common/async.hpp"

#include <gio/gio.h>
#include <memory>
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

namespace {

struct Stream {
    GSubprocess *process;
    GDataInputStream *input;
    Line line;
    Done done;
};

void read_next(Stream *stream)
{
    g_data_input_stream_read_line_async(stream->input, G_PRIORITY_DEFAULT, nullptr, +[](GObject *source, GAsyncResult *result, gpointer data) {
        auto *open = static_cast<Stream *>(data);
        if (char *text = g_data_input_stream_read_line_finish(G_DATA_INPUT_STREAM(source), result, nullptr, nullptr)) {
            open->line(text);
            g_free(text);
            return read_next(open);
        }
        // No more lines: the program ends, and only its errors are left to read.
        g_subprocess_communicate_utf8_async(open->process, nullptr, nullptr, +[](GObject *ended, GAsyncResult *last, gpointer rest) {
            const std::unique_ptr<Stream> closing(static_cast<Stream *>(rest));
            char *err = nullptr;
            const bool good = g_subprocess_communicate_utf8_finish(G_SUBPROCESS(ended), last, nullptr, &err, nullptr);
            const int code = good && g_subprocess_get_if_exited(closing->process) ? g_subprocess_get_exit_status(closing->process) : 128;
            closing->done(code, "", err ? err : "");
            g_free(err);
            g_object_unref(closing->input);
            g_object_unref(closing->process);
        }, open);
    }, stream);
}

}

GSubprocess *follow(const std::vector<std::string> &command, Line line, Done done)
{
    std::vector<const char *> arguments;
    for (const auto &word : command) arguments.push_back(word.c_str());
    arguments.push_back(nullptr);
    GError *error = nullptr;
    GSubprocess *process = g_subprocess_newv(arguments.data(), static_cast<GSubprocessFlags>(G_SUBPROCESS_FLAGS_STDOUT_PIPE | G_SUBPROCESS_FLAGS_STDERR_PIPE), &error);
    if (!process) {
        done(127, "", error->message);
        g_error_free(error);
        return nullptr;
    }
    read_next(new Stream {process, g_data_input_stream_new(g_subprocess_get_stdout_pipe(process)), std::move(line), std::move(done)});
    return process;
}

}
