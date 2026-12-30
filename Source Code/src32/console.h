#ifndef PAVONIS_CONSOLE_H
#define PAVONIS_CONSOLE_H
#include "api.h"
#ifdef __cplusplus
extern "C" {
#endif
#define CON_COLS 80
#define CON_ROWS 25
void con_init(void);
void console_pixels(void);
void console_rebind(void);
void con_clear(void);
void con_put(char);
void con_write(const char *);
void con_flush(void);
ConsoleView console_viewport(u32 binding);
int console_region(const ConsoleRegion&,const TerminalCell*);
void console_panic(const char*, u32, u32, const u32*, u32);
#ifdef __cplusplus
}
#endif
#endif
