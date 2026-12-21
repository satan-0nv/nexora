/* SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef NEXORA_CLI_H
#define NEXORA_CLI_H

/* Sub-commands of the `nexora` tool. Each returns a process exit status. */

int cmd_hardware(int argc, char **argv);
int cmd_system(int argc, char **argv);
int cmd_performance(int argc, char **argv);

/* Prints text as a JSON string literal, escaping control characters. */
void cli_json_string(const char *text);

#endif /* NEXORA_CLI_H */
