#pragma once

// What the kernel part (C) tells the engine (C++). Both read this file, so that
// they always agree on the size of everything.

typedef unsigned int shield_u32;
typedef unsigned long long shield_u64;

#define SHIELD_FAMILY 5
#define SHIELD_PATH 384
#define SHIELD_NAME 64
#define SHIELD_KEY 32

enum shield_kind {
    SHIELD_RUN = 1, // a program that does not belong to the system starts
    SHIELD_SHELL,   // a program starts with an Internet connection as its keyboard
    SHIELD_CHANGE,  // a personal file is opened to be written
    SHIELD_RENAME,  // path: the new folder, name: the new name, other: the old one
    SHIELD_DELETE,  // only the name
    SHIELD_SECRET,  // saved passwords, cookies or keys are opened
    SHIELD_CONNECT, // a watched program contacts another machine
    SHIELD_MODULE,  // a driver enters the kernel
    SHIELD_REFUSED, // a file known as a virus was started, and did not start
};

enum shield_flags {
    SHIELD_NEW = 1,    // the file was empty or did not exist
    SHIELD_HIDDEN = 2, // the program only exists in memory
    SHIELD_KEPT = 4,   // the connection was refused
};

// A process number is used again after a while. With its start time it is unique.
struct shield_who {
    shield_u64 began;
    shield_u32 pid;
    shield_u32 pad;
};

struct shield_event {
    shield_u64 when;
    shield_u32 kind;
    shield_u32 flags;
    shield_u32 user;
    shield_u32 pad;
    struct shield_who family[SHIELD_FAMILY]; // the process, its parent, and so on
    char program[16];
    char name[SHIELD_NAME];
    char other[SHIELD_NAME];
    char path[SHIELD_PATH];
};

// Memory that both sides see.
struct shield_control {
    shield_u32 engine;        // the engine itself is never judged
    shield_u32 marking;       // the file that it opens now must never start again
    shield_u32 stopped_count; // spares a search when nothing is stopped
    shield_u32 pad;
    shield_u64 seen, lost;
};

// A process whose next connection matters, and whether to refuse it.
struct shield_watch {
    shield_u64 began;
    shield_u32 refuse;
    shield_u32 pad;
};

// A file, as the kernel knows it. The generation changes when a deleted file
// leaves its number to a new one.
struct shield_file {
    shield_u64 number;
    shield_u32 disk;
    shield_u32 generation;
};
