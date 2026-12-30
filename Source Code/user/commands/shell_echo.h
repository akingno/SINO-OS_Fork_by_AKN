#ifndef PAVONIS_SHELL_ECHO_H
#define PAVONIS_SHELL_ECHO_H
#include "shell_commands.h"
#ifdef __cplusplus
extern "C" {
#endif

/* Format completely before writing to a stream or publishing a file. */
static int shell_echo(const char* const* argv, u32 count,
                      char* output, u32 capacity) {
    u32 first = 0, used = 0;
    int newline = 1, escapes = 0;
    while (first < count) {
        const char* arg = argv[first];
        if (shell_equal(arg, "-n"))
            newline = 0;
        else if (shell_equal(arg, "-e"))
            escapes = 1;
        else
            break;
        first++;
    }
    for (u32 i = first; i < count; i++) {
        if (i > first) {
            if (used == capacity) return -1;
            if (output) output[used] = ' ';
            ++used;
        }
        for (const char* p = argv[i]; *p; p++) {
            char c = *p;
            if (escapes && c == '\\') {
                c = *++p;
                if (c == 'n') c = '\n';
                else if (c == 't') c = '\t';
                else if (c != '\\') return -1;
            }
            if (used == capacity) return -1;
            if (output) output[used] = c;
            ++used;
        }
    }
    if (newline) {
        if (used == capacity) return -1;
        if (output) output[used] = '\n';
        ++used;
    }
    return (int)used;
}
#ifdef __cplusplus
}
#endif
#endif
