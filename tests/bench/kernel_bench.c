/* Small loads and measures used to compare two kernels in the same machine.
 *   frames SECONDS   a program that draws 60 pictures a second, 4 ms of work each
 *   hog COUNT        COUNT processes that never stop computing
 *   pipe SECONDS     two processes that wake each other up
 *   spawn SECONDS    programs started one after the other
 *   mem MB PASSES    memory that is written, then read again
 */
#define _GNU_SOURCE
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

#define PERIOD 16666667LL
#define WORK 4000000LL

static long long now(clockid_t clock)
{
    struct timespec t;
    clock_gettime(clock, &t);
    return t.tv_sec * 1000000000LL + t.tv_nsec;
}

static int by_value(const void *a, const void *b)
{
    const long long x = *(const long long *)a, y = *(const long long *)b;
    return (x > y) - (x < y);
}

static int frames(double seconds)
{
    const long long total = (long long)(seconds * 1e9) / PERIOD;
    long long *delay = calloc((size_t)total + 1, sizeof(*delay));
    long long bad = 0, drawn = 0;
    if (!delay) return 1;
    const long long origin = now(CLOCK_MONOTONIC) + PERIOD;
    for (long long k = 0; k < total;) {
        const long long due = origin + k * PERIOD;
        const struct timespec at = { due / 1000000000LL, due % 1000000000LL };
        while (clock_nanosleep(CLOCK_MONOTONIC, TIMER_ABSTIME, &at, NULL) != 0) { }
        delay[drawn++] = now(CLOCK_MONOTONIC) - due;
        const long long stop = now(CLOCK_THREAD_CPUTIME_ID) + WORK;
        while (now(CLOCK_THREAD_CPUTIME_ID) < stop) { }
        const long long end = now(CLOCK_MONOTONIC);
        long long next = k + 1;
        if (end > due + PERIOD) {
            /* This picture is late, and those that were due meanwhile are lost. */
            next = (end - origin) / PERIOD + 1;
            if (next > total) next = total;
            bad += next - k;
        }
        k = next;
    }
    qsort(delay, (size_t)drawn, sizeof(*delay), by_value);
    printf("late_pct=%.3f wake_p50_us=%.1f wake_p99_us=%.1f wake_max_us=%.1f\n", 100.0 * (double)bad / (double)total,
           (double)delay[drawn / 2] / 1e3, (double)delay[drawn * 99 / 100] / 1e3, (double)delay[drawn - 1] / 1e3);
    free(delay);
    return 0;
}

static int hog(int count)
{
    for (int i = 1; i < count; i++)
        if (fork() == 0) break;
    for (;;) __asm__ volatile("" ::: "memory");
    return 0;
}

static int ping(double seconds)
{
    int go[2], back[2];
    char c = 0;
    long long turns = 0;
    if (pipe(go) || pipe(back)) return 1;
    const pid_t child = fork();
    if (child < 0) return 1;
    if (child == 0) {
        close(go[1]);
        while (read(go[0], &c, 1) == 1)
            if (write(back[1], &c, 1) != 1) break;
        _exit(0);
    }
    const long long start = now(CLOCK_MONOTONIC), stop = start + (long long)(seconds * 1e9);
    long long end = start;
    while (end < stop) {
        for (int i = 0; i < 100; i++, turns++)
            if (write(go[1], &c, 1) != 1 || read(back[0], &c, 1) != 1) return 1;
        end = now(CLOCK_MONOTONIC);
    }
    close(go[1]);
    waitpid(child, NULL, 0);
    printf("per_s=%.0f\n", (double)turns * 1e9 / (double)(end - start));
    return 0;
}

static int spawn(double seconds)
{
    const long long start = now(CLOCK_MONOTONIC), stop = start + (long long)(seconds * 1e9);
    long long count = 0, end = start;
    for (; end < stop; count++, end = now(CLOCK_MONOTONIC)) {
        int status = 0;
        const pid_t child = fork();
        if (child < 0) return 1;
        if (child == 0) {
            execl("/usr/bin/true", "true", (char *)NULL);
            _exit(127);
        }
        if (waitpid(child, &status, 0) != child || status != 0) return 1;
    }
    printf("per_s=%.0f\n", (double)count * 1e9 / (double)(end - start));
    return 0;
}

static int mem(size_t megabytes, int passes)
{
    const size_t size = megabytes << 20;
    uint64_t seed = 88172645463325252ULL, sum = 0;
    unsigned char *data = mmap(NULL, size, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    if (data == MAP_FAILED) return 1;
    const long long start = now(CLOCK_MONOTONIC);
    for (size_t page = 0; page < size; page += 4096)
        /* A third of each page is random: about what programs have in memory. */
        for (size_t i = 0; i < 1360; i += 8) {
            seed ^= seed << 13; seed ^= seed >> 7; seed ^= seed << 17;
            memcpy(data + page + i, &seed, sizeof(seed));
        }
    for (int pass = 0; pass < passes; pass++)
        for (size_t page = 0; page < size; page += 4096) sum += data[page + 8]++;
    printf("s=%.3f sum=%llu\n", (double)(now(CLOCK_MONOTONIC) - start) / 1e9, (unsigned long long)sum);
    return 0;
}

int main(int argc, char **argv)
{
    if (argc >= 3) {
        const double value = atof(argv[2]);
        if (!strcmp(argv[1], "frames")) return frames(value);
        if (!strcmp(argv[1], "hog")) return hog((int)value);
        if (!strcmp(argv[1], "pipe")) return ping(value);
        if (!strcmp(argv[1], "spawn")) return spawn(value);
        if (!strcmp(argv[1], "mem") && argc >= 4) return mem((size_t)value, atoi(argv[3]));
    }
    fprintf(stderr, "usage: kernel_bench frames|hog|pipe|spawn|mem VALUE [PASSES]\n");
    return 2;
}
