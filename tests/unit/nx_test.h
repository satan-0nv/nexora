/* SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef NX_TEST_H
#define NX_TEST_H

/* Minimal test harness: no dependencies, one process per test file. */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "nexora/sysfs.h"

static int nx_test_failures;
static int nx_test_checks;

#define CHECK(cond)                                                                     \
    do {                                                                                \
        nx_test_checks++;                                                               \
        if (!(cond)) {                                                                  \
            nx_test_failures++;                                                         \
            fprintf(stderr, "%s:%d: CHECK failed: %s\n", __FILE__, __LINE__, #cond);    \
        }                                                                               \
    } while (0)

#define CHECK_INT(actual, expected)                                                     \
    do {                                                                                \
        long long a_ = (long long)(actual), e_ = (long long)(expected);                 \
        nx_test_checks++;                                                               \
        if (a_ != e_) {                                                                 \
            nx_test_failures++;                                                         \
            fprintf(stderr, "%s:%d: %s: expected %lld, got %lld\n", __FILE__, __LINE__, \
                    #actual, e_, a_);                                                   \
        }                                                                               \
    } while (0)

#define CHECK_STR(actual, expected)                                                     \
    do {                                                                                \
        const char *a_ = (actual), *e_ = (expected);                                    \
        nx_test_checks++;                                                               \
        if (!a_ || strcmp(a_, e_) != 0) {                                               \
            nx_test_failures++;                                                         \
            fprintf(stderr, "%s:%d: %s: expected \"%s\", got \"%s\"\n", __FILE__,       \
                    __LINE__, #actual, e_, a_ ? a_ : "(null)");                         \
        }                                                                               \
    } while (0)

/* Points the library at tests/fixtures/<name>. argv[1] is the fixtures root. */
static const char *nx_test_fixtures_root;

static inline void nx_test_use_fixture(const char *name)
{
    char path[1024];

    snprintf(path, sizeof(path), "%s/%s", nx_test_fixtures_root, name);
    nx_set_root(path);
}

static inline int nx_test_init(int argc, char **argv)
{
    if (argc < 2) {
        fprintf(stderr, "usage: %s <fixtures-dir>\n", argv[0]);
        return 2;
    }
    nx_test_fixtures_root = argv[1];
    return 0;
}

static inline int nx_test_finish(const char *name)
{
    if (nx_test_failures) {
        fprintf(stderr, "%s: %d of %d checks FAILED\n", name, nx_test_failures, nx_test_checks);
        return 1;
    }
    printf("%s: %d checks passed\n", name, nx_test_checks);
    return 0;
}

#endif /* NX_TEST_H */
