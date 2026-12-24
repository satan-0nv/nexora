#include "shield/engine.hpp"

#include "common/text.hpp"

#include <cerrno>
#include <cstring>
#include <sys/socket.h>
#include <sys/time.h>
#include <sys/un.h>
#include <unistd.h>

namespace nexora::shield {

namespace {

int reach()
{
    sockaddr_un address {};
    address.sun_family = AF_UNIX;
    std::strncpy(address.sun_path, socket_path, sizeof(address.sun_path) - 1);
    const int file = socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0);
    if (file < 0) return -1;
    const timeval patience {10, 0};
    setsockopt(file, SOL_SOCKET, SO_RCVTIMEO, &patience, sizeof(patience));
    setsockopt(file, SOL_SOCKET, SO_SNDTIMEO, &patience, sizeof(patience));
    if (connect(file, reinterpret_cast<sockaddr *>(&address), sizeof(address)) == 0) return file;
    close(file);
    return -1;
}

}

bool running()
{
    const int file = reach();
    if (file >= 0) close(file);
    return file >= 0;
}

std::string ask(const std::string &order)
{
    const int file = reach();
    if (file < 0) throw Error("Le bouclier est éteint. Pour l'allumer : sudo nexora-shield on", off);
    std::string text;
    char part[4096];
    ssize_t got = send(file, order.data(), order.size(), MSG_NOSIGNAL);
    while (got > 0 && (got = recv(file, part, sizeof(part), 0)) > 0) text.append(part, static_cast<std::size_t>(got));
    close(file);
    if (text.rfind("ok\n", 0) == 0) return text.substr(3);
    const auto parts = split(trim(text), '\t');
    if (parts.size() == 3 && parts[0] == "error") throw Error(parts[2], std::max(1, std::atoi(parts[1].c_str())));
    throw Error("Le bouclier n'a pas répondu.");
}

}
