// The kernel side of the NEXORA shield. Linux checks this program before it
// accepts it: it cannot crash the machine, loop for ever or read what it should
// not. That is why it is not a kernel module.
//
// It decides nothing by itself. It tells the engine what happens, and refuses
// what the engine asked to refuse.
#include <linux/bpf.h>
#include <linux/errno.h>
#include <bpf/bpf_helpers.h>
#include <bpf/bpf_tracing.h>
#include <bpf/bpf_core_read.h>

#include "event.h"

// Only the fields that are read here. The loader moves them to where they really
// are in the running kernel, so one build works with every kernel of Arch.
#pragma clang attribute push(__attribute__((preserve_access_index)), apply_to = record)
struct super_block { __u32 s_dev; unsigned long s_magic; };
typedef struct { __u32 val; } kuid_t;
struct inode { unsigned short i_mode; kuid_t i_uid; struct super_block *i_sb; unsigned long i_ino; const unsigned int i_nlink; long long i_size; __u32 i_generation; };
struct qstr { const unsigned char *name; };
struct dentry { struct qstr d_name; struct inode *d_inode; };
struct path { struct dentry *dentry; };
struct file { __u32 f_mode; struct inode *f_inode; struct path f_path; void *private_data; };
struct fdtable { unsigned int max_fds; struct file **fd; };
struct files_struct { struct fdtable *fdt; };
struct task_struct { int tgid; struct task_struct *real_parent; struct task_struct *group_leader; __u64 start_boottime; struct files_struct *files; };
struct linux_binprm { struct file *file; };
struct sock_common { unsigned short skc_family; };
struct sock { struct sock_common __sk_common; };
struct socket { struct sock *sk; };
#pragma clang attribute pop
enum kernel_read_file_id { READING_MODULE = 2 };

#define REGULAR 0100000
#define SOCKET 0140000
#define KIND 0170000
#define WRITING 2
#define IN_MEMORY 0x01021994
// Behind these disks there is another program or another machine. If it does not
// answer, the engine would wait for ever.
#define FUSE 0x65735546
#define NFS 0x6969
#define SMB 0xFF534D42
#define SMB2 0xFE534D42
#define INTERNET 2
#define INTERNET6 10
#define PEOPLE 1000

char LICENSE[] SEC("license") = "Dual MIT/GPL";

// The only global variable: the engine finds it at the beginning of its section.
volatile struct shield_control control;

struct { __uint(type, BPF_MAP_TYPE_RINGBUF); __uint(max_entries, 4 << 20); } events SEC(".maps");
struct { __uint(type, BPF_MAP_TYPE_HASH); __uint(max_entries, 1024); __type(key, __u32); __type(value, __u64); } stopped SEC(".maps");
struct { __uint(type, BPF_MAP_TYPE_LRU_HASH); __uint(max_entries, 4096); __type(key, __u32); __type(value, struct shield_watch); } watched SEC(".maps");
struct { __uint(type, BPF_MAP_TYPE_HASH); __uint(max_entries, 4096); __type(key, struct shield_file); __type(value, __u32); } forbidden SEC(".maps");
struct { __uint(type, BPF_MAP_TYPE_HASH); __uint(max_entries, 64); __type(key, char[SHIELD_KEY]); __type(value, __u32); } secrets SEC(".maps");

static __always_inline __u32 me(void) { return bpf_get_current_pid_tgid() >> 32; }

// Whether this process, or one that started it, was stopped by the engine.
static __always_inline int halted(void)
{
    if (!control.stopped_count) return 0;
    struct task_struct *task = (void *)bpf_get_current_task();
    for (int i = 0; i < SHIELD_FAMILY; i++) {
        __u32 pid = BPF_CORE_READ(task, tgid);
        if (pid <= 1) break;
        __u64 *began = bpf_map_lookup_elem(&stopped, &pid);
        if (began && *began == BPF_CORE_READ(task, group_leader, start_boottime)) return 1;
        task = BPF_CORE_READ(task, real_parent);
    }
    return 0;
}

static __always_inline struct shield_event *begin(__u32 kind, __u32 flags)
{
    struct shield_event *event = bpf_ringbuf_reserve(&events, sizeof(*event), 0);
    if (!event) {
        __sync_fetch_and_add(&control.lost, 1);
        return 0;
    }
    __sync_fetch_and_add(&control.seen, 1);
    event->when = bpf_ktime_get_boot_ns();
    event->kind = kind;
    event->flags = flags;
    event->user = bpf_get_current_uid_gid();
    event->pad = 0;
    event->path[0] = event->name[0] = event->other[0] = 0;
    bpf_get_current_comm(event->program, sizeof(event->program));
    struct task_struct *task = (void *)bpf_get_current_task();
    for (int i = 0; i < SHIELD_FAMILY; i++) {
        event->family[i].pid = BPF_CORE_READ(task, tgid);
        event->family[i].began = BPF_CORE_READ(task, group_leader, start_boottime);
        event->family[i].pad = 0;
        if (event->family[i].pid > 1) task = BPF_CORE_READ(task, real_parent);
    }
    return event;
}

// From now on, tell when this process or its brothers contact another machine.
// One program may read the passwords, and its neighbour send them.
static __always_inline void watch(void)
{
    struct task_struct *task = (void *)bpf_get_current_task();
    for (int i = 0; i < 2; i++) {
        __u32 pid = BPF_CORE_READ(task, tgid);
        struct shield_watch watch = {.began = BPF_CORE_READ(task, group_leader, start_boottime)};
        if (pid <= 1) break;
        struct shield_watch *known = bpf_map_lookup_elem(&watched, &pid);
        if (!known || known->began != watch.began) bpf_map_update_elem(&watched, &pid, &watch, BPF_ANY);
        task = BPF_CORE_READ(task, real_parent);
    }
}

static __always_inline void identify(struct shield_file *file, struct inode *inode)
{
    file->number = BPF_CORE_READ(inode, i_ino);
    file->disk = BPF_CORE_READ(inode, i_sb, s_dev);
    file->generation = BPF_CORE_READ(inode, i_generation);
}

static __always_inline int personal(struct inode *inode)
{
    if ((BPF_CORE_READ(inode, i_mode) & KIND) != REGULAR || BPF_CORE_READ(inode, i_uid.val) < PEOPLE) return 0;
    unsigned long disk = BPF_CORE_READ(inode, i_sb, s_magic);
    return disk != IN_MEMORY && disk != FUSE && disk != NFS && disk != SMB && disk != SMB2;
}

SEC("lsm.s/file_open")
int BPF_PROG(on_open, struct file *file, int before)
{
    if (before) return before;
    struct inode *inode = BPF_CORE_READ(file, f_inode);
    if (me() == control.engine) {
        if (control.marking) {
            struct shield_file key;
            __u32 yes = 1;
            identify(&key, inode);
            bpf_map_update_elem(&forbidden, &key, &yes, BPF_ANY);
        }
        return 0;
    }
    int writing = BPF_CORE_READ(file, f_mode) & WRITING;
    if (writing && halted()) return -EPERM;
    // Nearly every file that opens belongs to the system: this is the way out.
    if (!personal(inode)) return 0;

    char name[SHIELD_KEY] = {};
    bpf_probe_read_kernel_str(name, sizeof(name), BPF_CORE_READ(file, f_path.dentry, d_name.name));
    int secret = bpf_map_lookup_elem(&secrets, name) != 0;
    if (!writing && !secret) return 0;
    if (secret) watch();
    struct shield_event *event = begin(secret ? SHIELD_SECRET : SHIELD_CHANGE, BPF_CORE_READ(inode, i_size) ? 0 : SHIELD_NEW);
    if (!event) return 0;
    if (bpf_d_path(&file->f_path, event->path, sizeof(event->path)) < 0) event->path[0] = 0;
    bpf_ringbuf_submit(event, 0);
    return 0;
}

SEC("lsm.s/path_rename")
int BPF_PROG(on_rename, const struct path *old_folder, struct dentry *old, const struct path *folder, struct dentry *to, unsigned int flags, int before)
{
    if (before) return before;
    if (halted()) return -EPERM;
    struct inode *inode = BPF_CORE_READ(old, d_inode);
    if (!inode || !personal(inode)) return 0;
    struct shield_event *event = begin(SHIELD_RENAME, 0);
    if (!event) return 0;
    bpf_probe_read_kernel_str(event->name, sizeof(event->name), BPF_CORE_READ(to, d_name.name));
    bpf_probe_read_kernel_str(event->other, sizeof(event->other), BPF_CORE_READ(old, d_name.name));
    if (bpf_d_path((struct path *)folder, event->path, sizeof(event->path)) < 0) event->path[0] = 0;
    bpf_ringbuf_submit(event, 0);
    return 0;
}

SEC("lsm.s/path_unlink")
int BPF_PROG(on_delete, const struct path *folder, struct dentry *file, int before)
{
    if (before) return before;
    if (halted()) return -EPERM;
    struct inode *inode = BPF_CORE_READ(file, d_inode);
    if (!inode || !personal(inode)) return 0;
    struct shield_event *event = begin(SHIELD_DELETE, 0);
    if (!event) return 0;
    bpf_probe_read_kernel_str(event->name, sizeof(event->name), BPF_CORE_READ(file, d_name.name));
    if (bpf_d_path((struct path *)folder, event->path, sizeof(event->path)) < 0) event->path[0] = 0;
    bpf_ringbuf_submit(event, 0);
    return 0;
}

SEC("lsm/path_truncate")
int BPF_PROG(on_truncate, const struct path *path, int before)
{
    return before ? before : halted() ? -EPERM : 0;
}

// Whether the keyboard of the program that starts is a connection to elsewhere.
static __always_inline int from_internet(void)
{
    struct task_struct *task = (void *)bpf_get_current_task();
    struct file **table = BPF_CORE_READ(task, files, fdt, fd);
    struct file *input = 0;
    if (!table || bpf_probe_read_kernel(&input, sizeof(input), table) || !input) return 0;
    if ((BPF_CORE_READ(input, f_inode, i_mode) & KIND) != SOCKET) return 0;
    struct socket *socket = BPF_CORE_READ(input, private_data);
    unsigned short family = BPF_CORE_READ(socket, sk, __sk_common.skc_family);
    return family == INTERNET || family == INTERNET6;
}

SEC("lsm.s/bprm_check_security")
int BPF_PROG(on_run, struct linux_binprm *start, int before)
{
    if (before) return before;
    struct file *file = start->file;
    struct inode *inode = BPF_CORE_READ(file, f_inode);
    struct shield_file key;
    identify(&key, inode);
    int refused = bpf_map_lookup_elem(&forbidden, &key) != 0;
    if (!refused && halted()) return -EPERM;
    int hidden = BPF_CORE_READ(inode, i_nlink) == 0, shell = !refused && from_internet();
    if (!refused && !shell && !hidden && BPF_CORE_READ(inode, i_uid.val) < PEOPLE) return 0;
    if (hidden) watch();
    struct shield_event *event = begin(refused ? SHIELD_REFUSED : shell ? SHIELD_SHELL : SHIELD_RUN, hidden ? SHIELD_HIDDEN : 0);
    if (event) {
        if (bpf_d_path(&file->f_path, event->path, sizeof(event->path)) < 0) event->path[0] = 0;
        bpf_ringbuf_submit(event, 0);
    }
    return refused ? -EPERM : 0;
}

SEC("lsm/socket_connect")
int BPF_PROG(on_connect, struct socket *socket, void *address, int length, int before)
{
    if (before) return before;
    if (halted()) return -EPERM;
    unsigned short family = 0;
    bpf_probe_read_kernel(&family, sizeof(family), address);
    if (family == INTERNET) {
        __u8 first = 0;
        bpf_probe_read_kernel(&first, sizeof(first), address + 4);
        if (first == 127) return 0;
    } else if (family == INTERNET6) {
        __u64 half[2] = {};
        bpf_probe_read_kernel(half, sizeof(half), address + 8);
        if (!half[0] && half[1] == __builtin_bswap64(1)) return 0;
    } else return 0;

    struct task_struct *task = (void *)bpf_get_current_task();
    for (int i = 0; i < 3; i++) {
        __u32 pid = BPF_CORE_READ(task, tgid);
        if (pid <= 1) break;
        struct shield_watch *watch = bpf_map_lookup_elem(&watched, &pid);
        if (watch && watch->began == BPF_CORE_READ(task, group_leader, start_boottime)) {
            int refuse = watch->refuse;
            // Said once: a browser opens hundreds of connections.
            if (!refuse) bpf_map_delete_elem(&watched, &pid);
            struct shield_event *event = begin(SHIELD_CONNECT, refuse ? SHIELD_KEPT : 0);
            if (event) bpf_ringbuf_submit(event, 0);
            return refuse ? -EPERM : 0;
        }
        task = BPF_CORE_READ(task, real_parent);
    }
    return 0;
}

SEC("lsm.s/kernel_read_file")
int BPF_PROG(on_driver, struct file *file, enum kernel_read_file_id what, _Bool contents, int before)
{
    if (before || !file || what != bpf_core_enum_value(enum kernel_read_file_id, READING_MODULE)) return before;
    struct shield_event *event = begin(SHIELD_MODULE, 0);
    if (!event) return 0;
    if (bpf_d_path(&file->f_path, event->path, sizeof(event->path)) < 0) event->path[0] = 0;
    bpf_ringbuf_submit(event, 0);
    return 0;
}
