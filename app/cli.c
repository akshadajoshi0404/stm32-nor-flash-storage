#include "cli.h"
#include <string.h>
#include "console.h"
#include "uart.h"

#define CLI_LINE_MAX  128U
#define CLI_ARGS_MAX  12

static const cli_cmd_t *s_cmds;
static size_t           s_count;
static char             s_line[CLI_LINE_MAX];
static size_t           s_len;
static int              s_esc;   /* >0 while swallowing an ANSI escape sequence */

static void prompt(void)
{
    con_printf("nor> ");
}

static int cmd_help(void)
{
    con_printf("Commands:\n");
    for (size_t i = 0; i < s_count; i++) {
        con_printf("  %-34s %s\n", s_cmds[i].usage, s_cmds[i].help);
    }
    return 0;
}

void cli_init(const cli_cmd_t *cmds, size_t count)
{
    s_cmds  = cmds;
    s_count = count;
    s_len   = 0U;
    prompt();
}

bool cli_parse_u32(const char *s, uint32_t *out)
{
    uint32_t base = 10U;
    uint32_t v = 0U;
    if (s == NULL || *s == '\0') {
        return false;
    }
    if (s[0] == '0' && (s[1] == 'x' || s[1] == 'X')) {
        base = 16U;
        s += 2;
        if (*s == '\0') {
            return false;
        }
    }
    for (; *s != '\0'; s++) {
        uint32_t d;
        if (*s >= '0' && *s <= '9')                     d = (uint32_t)(*s - '0');
        else if (base == 16U && *s >= 'a' && *s <= 'f') d = (uint32_t)(*s - 'a' + 10);
        else if (base == 16U && *s >= 'A' && *s <= 'F') d = (uint32_t)(*s - 'A' + 10);
        else                                            return false;
        if (v > (0xFFFFFFFFUL - d) / base) {
            return false;                               /* overflow */
        }
        v = v * base + d;
    }
    *out = v;
    return true;
}

int cli_execute(char *line)
{
    char *argv[CLI_ARGS_MAX];
    int   argc = 0;
    char *p = line;

    /* Split on spaces, in place. */
    while (*p != '\0' && argc < CLI_ARGS_MAX) {
        while (*p == ' ') {
            *p++ = '\0';
        }
        if (*p == '\0') {
            break;
        }
        argv[argc++] = p;
        while (*p != '\0' && *p != ' ') {
            p++;
        }
    }
    if (argc == 0) {
        return 0;
    }
    if (strcmp(argv[0], "help") == 0 || strcmp(argv[0], "?") == 0) {
        return cmd_help();
    }
    for (size_t i = 0; i < s_count; i++) {
        if (strcmp(argv[0], s_cmds[i].name) == 0) {
            return s_cmds[i].fn(argc, argv);
        }
    }
    con_printf("Unknown command '%s'. Type 'help'.\n", argv[0]);
    return -1;
}

void cli_poll(void)
{
    int c;
    while ((c = uart_getc()) >= 0) {
        if (s_esc > 0) {                 /* arrow keys send ESC [ X: ignore */
            s_esc--;
            continue;
        }
        if (c == 0x1B) {
            s_esc = 2;
            continue;
        }
        if (c == '\r' || c == '\n') {
            if (c == '\n' && s_len == 0U) {
                continue;                /* second half of a CR LF pair */
            }
            con_printf("\n");
            s_line[s_len] = '\0';
            (void)cli_execute(s_line);
            s_len = 0U;
            prompt();
        } else if (c == 0x08 || c == 0x7F) {   /* backspace / delete */
            if (s_len > 0U) {
                s_len--;
                con_printf("\b \b");
            }
        } else if (c == 0x03) {                /* Ctrl-C: discard line */
            s_len = 0U;
            con_printf("^C\n");
            prompt();
        } else if (c >= 0x20 && c < 0x7F && s_len < CLI_LINE_MAX - 1U) {
            s_line[s_len++] = (char)c;
            uart_putc((char)c);                /* echo */
        }
    }
}
