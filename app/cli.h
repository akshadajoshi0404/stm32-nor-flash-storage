/**
 * @file    cli.h
 * @brief   Tiny non-blocking command line: line editing + table-driven dispatch.
 */
#ifndef CLI_H
#define CLI_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

typedef int (*cli_handler_t)(int argc, char **argv);

typedef struct {
    const char   *name;
    const char   *usage;
    const char   *help;
    cli_handler_t fn;
} cli_cmd_t;

void cli_init(const cli_cmd_t *cmds, size_t count);
void cli_poll(void);                  /* call from the main loop; never blocks */
int  cli_execute(char *line);         /* parse + run one line (modifies it) */

/* Accepts decimal ("4096") or hex ("0x1000"). Strict: rejects trailing junk. */
bool cli_parse_u32(const char *s, uint32_t *out);

#endif /* CLI_H */
