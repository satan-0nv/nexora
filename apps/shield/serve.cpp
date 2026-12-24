#include "shield/engine.hpp"

#include "common/text.hpp"

#include <algorithm>
#include <bpf/bpf.h>
#include <bpf/libbpf.h>
#include <cerrno>
#include <csignal>
#include <cstring>
#include <ctime>
#include <fcntl.h>
#include <filesystem>
#include <fstream>
#include <functional>
#include <gio/gio.h>
#include <gio/gunixsocketaddress.h>
#include <glib-unix.h>
#include <grp.h>
#include <iostream>
#include <sstream>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/un.h>
#include <unistd.h>

namespace nexora::shield {

namespace fs = std::filesystem;

namespace {

enum class State { seen, paused, stopped, allowed, over };
const std::vector<std::pair<State, const char *>> states = {{State::seen, "seen"}, {State::paused, "paused"}, {State::stopped, "stopped"}, {State::allowed, "allowed"}, {State::over, "over"}};

struct Record {
    unsigned id = 0;
    long long when = 0;
    State state = State::seen;
    Finding finding;
};

const char *word(State state)
{
    for (const auto &[item, text] : states) if (item == state) return text;
    return "?";
}

void save(const std::string &path, const std::string &text)
{
    // Written beside, then put in place: a power cut leaves the old one.
    const std::string part = path + ".part";
    {
        std::ofstream file(part, std::ios::binary | std::ios::trunc);
        file << text;
        if (!file.flush()) return;
    }
    std::error_code problem;
    fs::rename(part, path, problem);
}

class Service {
public:
    ~Service()
    {
        ring_buffer__free(ring_);
        for (auto *link : links_) bpf_link__destroy(link);
        bpf_object__close(object_);
    }

    void start()
    {
        libbpf_set_print(+[](enum libbpf_print_level level, const char *format, va_list values) { return level == LIBBPF_WARN ? vfprintf(stderr, format, values) : 0; });
        std::ifstream list("/sys/kernel/security/lsm");
        std::string active;
        std::getline(list, active);
        const auto parts = split(active, ',');
        if (std::find(parts.begin(), parts.end(), "bpf") == parts.end())
            throw Error("Ce noyau a démarré sans la sécurité « bpf » (actives : " + (active.empty() ? "aucune" : active) + "). Le bouclier ne peut pas fonctionner.", off);

        object_ = bpf_object__open_file(kernel_part, nullptr);
        if (!object_ || bpf_object__load(object_)) throw Error("Le noyau a refusé la partie noyau du bouclier.");
        std::size_t size = 0;
        bpf_map *memory = bpf_object__find_map_by_name(object_, ".bss");
        control_ = memory ? static_cast<volatile shield_control *>(bpf_map__initial_value(memory, &size)) : nullptr;
        if (!control_ || size < sizeof(shield_control)) throw Error("La partie noyau du bouclier ne va pas avec ce moteur.");
        control_->engine = static_cast<shield_u32>(getpid());
        stopped_ = map("stopped");
        watched_ = map("watched");
        forbidden_ = map("forbidden");
        const int secrets = map("secrets");
        for (const auto &name : Judge::secrets()) {
            char key[SHIELD_KEY] = {};
            const shield_u32 yes = 1;
            name.copy(key, sizeof(key) - 1);
            bpf_map_update_elem(secrets, key, &yes, BPF_ANY);
        }
        load();

        bpf_program *program = nullptr;
        bpf_object__for_each_program(program, object_) {
            bpf_link *link = bpf_program__attach(program);
            if (!link) throw Error(std::string("Surveillance impossible : ") + bpf_program__name(program));
            links_.push_back(link);
        }
        load_viruses();
        ring_ = ring_buffer__new(map("events"), +[](void *self, void *data, std::size_t length) -> int {
            if (length >= sizeof(shield_event)) static_cast<Service *>(self)->event(*static_cast<const shield_event *>(data));
            return 0;
        }, this, nullptr);
        if (!ring_) throw Error("Le noyau ne donne pas ses événements.");
        g_unix_fd_add(ring_buffer__epoll_fd(ring_), G_IO_IN, +[](int, GIOCondition, gpointer self) -> gboolean {
            // Not everything at once: under a flood of events, the files that wait
            // and the person who answers must still have their turn.
            ring_buffer__consume_n(static_cast<Service *>(self)->ring_, 2000);
            static_cast<Service *>(self)->look();
            return G_SOURCE_CONTINUE;
        }, this);
        g_timeout_add_seconds(20, +[](gpointer self) -> gboolean { static_cast<Service *>(self)->tidy(); return G_SOURCE_CONTINUE; }, this);
        listen();
    }

private:
    int map(const char *name)
    {
        const int file = bpf_object__find_map_fd_by_name(object_, name);
        if (file < 0) throw Error(std::string("Partie noyau incomplète : ") + name);
        return file;
    }

    static std::uint64_t now()
    {
        timespec time {};
        clock_gettime(CLOCK_BOOTTIME, &time);
        return static_cast<std::uint64_t>(time.tv_sec) * 1000000000ull + static_cast<std::uint64_t>(time.tv_nsec);
    }

    void event(const shield_event &event)
    {
        act(judge_.see(event));
        hold();
    }

    void look()
    {
        act(judge_.tick(now()));
        hold();
        // Awake only while files wait to be looked at.
        if (judge_.busy() && !timer_) timer_ = g_timeout_add(50, +[](gpointer data) -> gboolean {
            auto *self = static_cast<Service *>(data);
            self->timer_ = 0;
            self->look();
            return G_SOURCE_REMOVE;
        }, this);
    }

    void hold()
    {
        for (const auto &[who, yes] : judge_.holds()) {
            const shield_watch watch {who.began, 1, 0};
            if (yes) bpf_map_update_elem(watched_, &who.pid, &watch, BPF_ANY);
            else bpf_map_delete_elem(watched_, &who.pid);
        }
    }

    void count()
    {
        control_->stopped_count = static_cast<shield_u32>(std::count_if(records_.begin(), records_.end(), [](const Record &item) { return item.state == State::paused; }));
    }

    void act(const std::vector<Finding> &found)
    {
        for (const auto &finding : found) {
            Record record {next_++, g_get_real_time() / G_USEC_PER_SEC, State::seen, finding};
            if (finding.pause) {
                // The kernel first: from this instant it can change nothing more.
                bpf_map_update_elem(stopped_, &finding.who.pid, &finding.who.began, BPF_ANY);
                control_->stopped_count = control_->stopped_count + 1;
                signal_tree(finding.who, SIGSTOP);
                record.state = alive(finding.who) ? State::paused : State::over;
            }
            records_.push_back(record);
            const auto old = std::find_if(records_.begin(), records_.end(), [](const Record &item) { return item.state != State::paused; });
            if (records_.size() > 200 && old != records_.end()) records_.erase(old);
            count();
            store();
            // The session of the person reads this line and shows it.
            std::cerr << "shield-alert: id=" << record.id << " user=" << finding.user << " kind=" << shield::word(finding.kind) << " state=" << word(record.state)
                      << " files=" << finding.files << " kept=" << finding.kept << " program=" << to_uri(finding.program) << " about=" << to_uri(finding.about) << std::endl;
        }
    }

    void release(Record &record, State state)
    {
        bpf_map_delete_elem(stopped_, &record.finding.who.pid);
        bpf_map_delete_elem(watched_, &record.finding.who.pid);
        record.state = state;
        count();
        store();
    }

    void tidy()
    {
        look();
        for (auto &record : records_) if (record.state == State::paused && !alive(record.finding.who)) release(record, State::over);
    }

    void store()
    {
        std::ostringstream text;
        for (const auto &item : records_) {
            const auto &f = item.finding;
            // The ":" keeps the place of a word that is empty.
            text << item.id << '\t' << item.when << '\t' << word(item.state) << '\t' << shield::word(f.kind) << '\t' << f.user << '\t' << f.who.pid << '\t' << f.who.began << '\t' << f.files << '\t' << f.kept << '\t'
                 << ':' << to_uri(f.program) << "\t:" << to_uri(f.about) << '\n';
        }
        save(std::string(state_folder) + "/findings", text.str());
    }

    void load()
    {
        machine_.load(state_folder);
        std::ifstream file(std::string(state_folder) + "/findings");
        for (std::string line; std::getline(file, line);) {
            const auto parts = split(line, '\t');
            if (parts.size() != 11) continue;
            const auto kind = kind_of(parts[3]);
            const auto state = std::find_if(states.begin(), states.end(), [&](const auto &item) { return parts[2] == item.second; });
            if (!kind || state == states.end()) continue;
            Record record;
            record.id = static_cast<unsigned>(std::strtoul(parts[0].c_str(), nullptr, 10));
            record.when = std::strtoll(parts[1].c_str(), nullptr, 10);
            record.state = state->first;
            record.finding = {*kind, {static_cast<std::uint32_t>(std::strtoul(parts[5].c_str(), nullptr, 10)), std::strtoull(parts[6].c_str(), nullptr, 10)},
                static_cast<unsigned>(std::strtoul(parts[4].c_str(), nullptr, 10)), from_uri(parts[9].substr(1)), from_uri(parts[10].substr(1)), static_cast<unsigned>(std::strtoul(parts[7].c_str(), nullptr, 10)), false, parts[8] == "1"};
            next_ = std::max(next_, record.id + 1);
            // An update of the service must not free what waits for an answer.
            if (record.state == State::paused) {
                if (alive(record.finding.who)) bpf_map_update_elem(stopped_, &record.finding.who.pid, &record.finding.who.began, BPF_ANY);
                else record.state = State::over;
            }
            records_.push_back(record);
        }
        count();
    }

    // The kernel part itself notes these files while they are opened: it must
    // already be in place.
    void load_viruses()
    {
        std::ifstream viruses(std::string(state_folder) + "/forbidden");
        for (std::string line; std::getline(viruses, line);) {
            const auto parts = split(line, '\t');
            // Another file may have taken this name since.
            if (parts.size() == 2 && hash_of(from_uri(parts[0])) == parts[1]) mark(from_uri(parts[0]), 0, parts[1]);
        }
    }

    // Tells the kernel that this file must never start. The kernel notes by itself
    // which file it is while this opens it: a number given from here could be wrong
    // on Btrfs.
    void mark(const std::string &path, unsigned user, const std::string &hash)
    {
        const int handle = open(path.c_str(), O_PATH | O_NOFOLLOW | O_CLOEXEC);
        struct stat about {};
        if (handle < 0 || fstat(handle, &about) != 0 || !S_ISREG(about.st_mode)) {
            if (handle >= 0) close(handle);
            throw Error("Ce fichier est introuvable.");
        }
        if (user != 0 && about.st_uid != user) {
            close(handle);
            throw Error("Ce fichier appartient à quelqu'un d'autre.", refused);
        }
        control_->marking = 1;
        const int file = open(("/proc/self/fd/" + std::to_string(handle)).c_str(), O_RDONLY | O_NONBLOCK | O_CLOEXEC);
        control_->marking = 0;
        close(handle);
        if (file < 0) throw Error("Ce fichier ne peut pas être lu.");
        close(file);
        viruses_[path] = hash;
    }

    void forbid(const std::string &path, unsigned user)
    {
        if (viruses_.size() >= 1000) throw Error("Trop de fichiers sont déjà bloqués.");
        // First whether it is theirs: the content of others is not read for them.
        mark(path, user, "");
        const std::string hash = hash_of(path);
        if (hash.empty()) throw Error("Ce fichier ne peut pas être lu.");
        viruses_[path] = hash;
        store_viruses();
    }

    void permit(const std::string &path, unsigned user)
    {
        struct stat about {};
        if (user != 0 && (lstat(path.c_str(), &about) != 0 || about.st_uid != user)) throw Error("Ce fichier appartient à quelqu'un d'autre.", refused);
        if (!viruses_.erase(path)) return;
        // Simpler and surer than finding one of them: empty the list, fill it again.
        shield_file key {}, next {};
        while (bpf_map_get_next_key(forbidden_, nullptr, &next) == 0) { key = next; if (bpf_map_delete_elem(forbidden_, &key) != 0) break; }
        const auto others = viruses_;
        for (const auto &[file, hash] : others) try { mark(file, 0, hash); } catch (const Error &) { viruses_.erase(file); }
        store_viruses();
    }

    void store_viruses()
    {
        std::ostringstream text;
        for (const auto &[path, hash] : viruses_) text << to_uri(path) << '\t' << hash << '\n';
        save(std::string(state_folder) + "/forbidden", text.str());
    }

    Record &waiting(const std::string &text, unsigned user)
    {
        long id = 0;
        if (!number(text, 1, 1000000000, id)) throw Error("Il faut le numéro d'un programme en pause.", 2);
        for (auto &record : records_) {
            if (record.id != static_cast<unsigned>(id)) continue;
            if (user != 0 && user != record.finding.user) throw Error("Ce programme appartient à quelqu'un d'autre.", refused);
            if (record.state != State::paused) throw Error("Ce programme n'est plus en pause.");
            return record;
        }
        throw Error("Aucun programme en pause n'a ce numéro.");
    }

    std::string answer(const std::string &order, unsigned user, bool admin)
    {
        const auto space = order.find(' ');
        const std::string command = order.substr(0, space), value = space == std::string::npos ? "" : order.substr(space + 1);
        std::ostringstream text;
        if (command == "status") {
            text << "paused=" << control_->stopped_count << "\nforbidden=" << viruses_.size() << "\nseen=" << control_->seen << "\nlost=" << control_->lost << '\n';
        } else if (command == "list") {
            for (auto item = records_.rbegin(); item != records_.rend(); ++item) {
                const auto &f = item->finding;
                // What another account did stays between it and the administrator.
                if (!admin && f.user != user) continue;
                text << item->id << '\t' << item->when << '\t' << word(item->state) << '\t' << shield::word(f.kind) << '\t' << to_uri(f.program) << '\t' << shield::title(f.kind) << '\t'
                     << sentence(f.kind, clean(f.program), clean(f.about), f.files, f.kept) << '\n';
            }
        } else if (command == "stop") {
            auto &record = waiting(value, user);
            signal_tree(record.finding.who, SIGKILL);
            release(record, State::stopped);
        } else if (command == "allow") {
            // A program that runs as the person could answer in its place.
            if (user != 0) throw Error("Seul l'administrateur peut laisser repartir un programme.", refused);
            auto &record = waiting(value, user);
            const auto program = machine_.program(record.finding.who);
            // A shell or Python that belongs to the system: this one time only, or
            // every attack that uses it would be allowed too.
            if (program && !program->system) machine_.allow(program->path, record.finding.kind);
            judge_.forgive(record.finding.who, record.finding.kind);
            release(record, State::allowed);
            signal_tree(record.finding.who, SIGCONT);
        } else if (command == "forbid") forbid(from_uri(value), user);
        else if (command == "permit") permit(from_uri(value), user);
        else throw Error("Ordre inconnu.", 2);
        return text.str();
    }

    // For the screen: a name may hide a new line or an order for the terminal.
    static std::string clean(const std::string &path)
    {
        char *valid = g_utf8_make_valid(path.c_str(), -1);
        std::string result = valid;
        g_free(valid);
        for (char &c : result) if (g_ascii_iscntrl(c)) c = '?';
        return result;
    }

    struct Client {
        Service *service;
        GSocketConnection *connection;
        char order[8192];
        std::string answer;
    };

    static void finish(Client *client)
    {
        client->service->clients_--;
        g_object_unref(client->connection);
        delete client;
    }

    static gboolean incoming(GSocketService *, GSocketConnection *connection, GObject *, gpointer data)
    {
        auto *self = static_cast<Service *>(data);
        // Somebody who opens hundreds of them must not blind the shield.
        if (self->clients_ >= 32) return TRUE;
        self->clients_++;
        auto *client = new Client {self, G_SOCKET_CONNECTION(g_object_ref(connection)), {}, {}};
        g_socket_set_timeout(g_socket_connection_get_socket(connection), 5);
        g_input_stream_read_async(g_io_stream_get_input_stream(G_IO_STREAM(connection)), client->order, sizeof(client->order) - 1, G_PRIORITY_DEFAULT, nullptr, received, client);
        return TRUE;
    }

    static void received(GObject *source, GAsyncResult *result, gpointer data)
    {
        auto *client = static_cast<Client *>(data);
        const gssize size = g_input_stream_read_finish(G_INPUT_STREAM(source), result, nullptr);
        if (size <= 0) return finish(client);
        client->answer = client->service->reply(client->connection, trim(std::string(client->order, static_cast<std::size_t>(size))));
        g_output_stream_write_all_async(g_io_stream_get_output_stream(G_IO_STREAM(client->connection)), client->answer.data(), client->answer.size(), G_PRIORITY_DEFAULT, nullptr, sent, client);
    }

    static void sent(GObject *stream, GAsyncResult *result, gpointer data)
    {
        g_output_stream_write_all_finish(G_OUTPUT_STREAM(stream), result, nullptr, nullptr);
        finish(static_cast<Client *>(data));
    }

    void listen()
    {
        unlink(socket_path);
        GError *error = nullptr;
        GSocketAddress *address = g_unix_socket_address_new(socket_path);
        GSocketService *service = g_socket_service_new();
        const bool good = g_socket_listener_add_address(G_SOCKET_LISTENER(service), address, G_SOCKET_TYPE_STREAM, G_SOCKET_PROTOCOL_DEFAULT, nullptr, nullptr, &error);
        g_object_unref(address);
        if (!good) {
            const std::string why = error->message;
            g_error_free(error);
            throw Error("Le bouclier ne peut pas recevoir d'ordres : " + why);
        }
        chmod(socket_path, 0666);
        g_signal_connect(service, "incoming", G_CALLBACK(incoming), this);
        g_socket_service_start(service);
    }

    std::string reply(GSocketConnection *connection, const std::string &order)
    {
        // The kernel says who is at the other end; nobody can lie about it.
        const int file = g_socket_get_fd(g_socket_connection_get_socket(connection));
        ucred peer {};
        socklen_t size = sizeof(peer);
        if (getsockopt(file, SOL_SOCKET, SO_PEERCRED, &peer, &size) != 0) return "error\t1\tQui parle ?\n";
        bool admin = peer.uid == 0;
        std::vector<gid_t> groups(256);
        size = static_cast<socklen_t>(groups.size() * sizeof(gid_t));
        const group *wheel = getgrnam("wheel");
        if (!admin && wheel && getsockopt(file, SOL_SOCKET, SO_PEERGROUPS, groups.data(), &size) == 0) {
            groups.resize(size / sizeof(gid_t));
            admin = peer.gid == wheel->gr_gid || std::find(groups.begin(), groups.end(), wheel->gr_gid) != groups.end();
        }
        try {
            return "ok\n" + answer(order, peer.uid, admin);
        } catch (const Error &error) {
            return "error\t" + std::to_string(error.code()) + '\t' + error.what() + '\n';
        }
    }

    Machine machine_;
    Judge judge_ {machine_};
    std::vector<Record> records_;
    std::map<std::string, std::string> viruses_;
    std::vector<bpf_link *> links_;
    bpf_object *object_ = nullptr;
    ring_buffer *ring_ = nullptr;
    volatile shield_control *control_ = nullptr;
    int stopped_ = -1, watched_ = -1, forbidden_ = -1, clients_ = 0;
    unsigned next_ = 1;
    guint timer_ = 0;
};

// systemd waits for this word: "on" then says the truth.
void ready()
{
    const char *path = getenv("NOTIFY_SOCKET");
    if (!path || !*path) return;
    sockaddr_un address {};
    address.sun_family = AF_UNIX;
    const std::size_t length = strnlen(path, sizeof(address.sun_path) - 1);
    std::memcpy(address.sun_path, path, length);
    if (address.sun_path[0] == '@') address.sun_path[0] = 0;
    const int file = socket(AF_UNIX, SOCK_DGRAM | SOCK_CLOEXEC, 0);
    if (file < 0) return;
    sendto(file, "READY=1", 7, MSG_NOSIGNAL, reinterpret_cast<sockaddr *>(&address), static_cast<socklen_t>(offsetof(sockaddr_un, sun_path) + length));
    close(file);
}

}

int serve()
{
    if (geteuid() != 0) throw Error("Le bouclier est un service du système : sudo nexora-shield on");
    umask(077);
    std::error_code problem;
    fs::create_directories(state_folder, problem);
    fs::create_directories(fs::path(socket_path).parent_path(), problem);
    GMainLoop *loop = g_main_loop_new(nullptr, FALSE);
    for (const int signal : {SIGTERM, SIGINT}) g_unix_signal_add(signal, +[](gpointer data) -> gboolean { g_main_loop_quit(static_cast<GMainLoop *>(data)); return G_SOURCE_CONTINUE; }, loop);
    {
        Service service;
        service.start();
        ready();
        g_main_loop_run(loop);
        unlink(socket_path);
    }
    g_main_loop_unref(loop);
    return 0;
}

}
