#ifndef PAVONIS_SHELL_COMMANDS_H
#define PAVONIS_SHELL_COMMANDS_H
#include "../../src32/types.h"
#ifdef __cplusplus
extern "C" {
#endif
typedef struct {
  const char *name;
  u32 kind;
  const char *usage;
  const char *details;
} ShellCommand;
static const ShellCommand shell_commands[] = {
{"edit",6,"edit [+line] [--] FILE",
 "Edit one file, up to 8 MiB. Long lines wrap.\n"
 "Example: edit +12 notes.txt   Start at line 12. Use -- before +names.\n"
 "A new file is created on save. Exit prompt: Y save, N discard, Ctrl+C stay.\n"
 "Backspace deletes before cursor   Del or Ctrl+D deletes after\n"
 "Ctrl+K cut line   Alt+6 copy line   Ctrl+U paste\n"
 "Alt+U undo   Alt+E redo\n"
 "Ctrl+S save   Ctrl+O save as (Ctrl+U clears name)\n"
 "Arrows move   Home/End line ends   PgUp/PgDn page\n"
 "Alt+\\ first   Alt+/ last   Alt+G go to line (-1 is last)\n"
 "Ctrl+W search   Alt+W next   Alt+Q previous\n"
 "Ctrl+G help   Ctrl+L redraw   Ctrl+C cancel prompt\n"
 "Ctrl+Z suspend (fg to resume)   Ctrl+X exit"},
{"export", 0, "export NAME=value", "Set an environment variable for this Shell and future children."},
{"unset", 0, "unset NAME", "Remove an exported variable."},
{"env", 0, "env", "Print the exported environment. Expand $NAME or ${NAME} outside single quotes."},
{"date", 1, "date [+FORMAT]", "RTC calendar YYYY-MM-DD HH:MM:SS. Format fields: %Y %m %d %H %M %S %%."},
{"cal", 1, "cal [MONTH YEAR]", "Gregorian calendar, Sunday first, years 1900..9999."},
{"sleep", 1, "sleep SECONDS", "Wait for a whole number of seconds within the u32 tick range."},
{"seq", 1, "seq [FIRST [STEP]] LAST", "Print signed 32-bit integers. FIRST and STEP default to 1."},
{"basename", 1, "basename PATH", "Print the last path component without opening it."},
{"dirname", 1, "dirname PATH", "Print the parent path without opening it."},
{"which", 0, "which NAME", "Show alias, registered command or first executable PATH candidate."},
{"time", 0, "time PIPELINE", "Report foreground elapsed time to Shell stderr until completion or stop."},
{"pavofetch", 1, "pavofetch", "Show OS, CPU, uptime, managed memory and terminal size. Plain text in pipes and files."},
{"uptime", 1, "uptime", "Print elapsed kernel timer time as up Nd HH:MM:SS. Independent of the RTC."},
{"free", 1, "free", "Print total, used and free managed memory in KiB. Used includes cached pages."},
{"dmesg", 1, "dmesg [lines]", "Print recent kernel log lines (default 20, 16 KiB retained)."},
{"calc", 1, "calc 'expression'", "Evaluate + - * / ^, parentheses, pi and scientific notation. Quote *.\n  sqrt sin cos tan asin acos atan atan2 exp exp2 log ln log2 log10 pow. Angles in radians."},
{"ps", 1, "ps", "List processes in this session, including CPU time and resident memory."},
{"aliases", 0, "aliases [init|reload|reset]",
     "List active aliases. Defaults include DIR=ls, cls=clear and md=mkdir.\n"
     "  aliases init  Create a commented template once.\n"
     "  edit ~/config/aliases.conf  Example: ll=ls -l or pf=pavofetch\n"
     "  aliases reload  Validate the entire file before switching.\n"
     "  aliases reset   Restore compatibility aliases for this session only.\n"
     "Use a command from help or another alias. No scripts or variables."},
{"colors", 0, "colors [init|reload|reset]",
     "colors lists active settings and samples. Only the Shell uses these colors.\n"
     "  1. colors init                Create the file once. Never overwrites it.\n"
     "  2. edit ~/config/colors.conf  Change a line, e.g. prompt=yellow\n"
     "     Use lowercase key=value. # starts a comment. File limit: 4096 bytes.\n"
     "     Press Ctrl+S to save, then Ctrl+X to exit.\n"
     "  3. colors reload              Apply and clear. Errors keep current colors.\n"
     "  colors reset restores defaults and clears for this session only.\n"
     "  The next Shell reads the saved file automatically."},
{"clear", 0, "clear",
     "Clear the display history and redraw the prompt.\n  No arguments. Shortcut: Ctrl+L."},
{"pavoshell", 0, "pavoshell",
     "Clear the display and show the PavoShell welcome screen again.\n"
     "  Keep the current directory, colors, history and jobs. Interactive only."},
{"touch", 5, "touch [--] path [path ...]",
     "Create missing files without truncating existing files.\n  Continue after errors and report each failed path."},
{"mkdir", 5, "mkdir [-p] [--] path [path ...]",
     "Create directories in order. -p: create missing parents and accept\n  existing directories. Continue after a failed path."},
{"rm", 5, "rm [-r] [--] path [path ...]",
     "Remove files. -r: remove subtrees, stopping on a volume conflict.\n  Use -- before a name starting with a dash."},
{"rmdir", 5, "rmdir [--] path [path ...]",
     "Remove empty directories in order. List children before parents.\n  A failed path does not stop later removals."},
{"cp", 5, "cp [-r] [--] source target",
     "Copy via replacement. -r: copy trees on the writable volume.\n  source: workspace file, or a read-only /boot file.\n  target: file path or existing directory; may replace a file."},
{"mv", 5, "mv source target",
     "Rename or move a workspace file or directory.\n  source: existing path. target: new path or existing directory.\n  An existing destination file is not overwritten."},
{"help", 0, "help [command]",
     "List all recognized commands by category.\n  command: optional name or alias for purpose and parameter details.\n  [] means optional; ... means more arguments."},
{"pwd", 0, "pwd",
     "Print this Shell's current workspace directory. No arguments."},
{"cd", 0, "cd [path]",
     "Change the current workspace directory.\n  path: relative or absolute path; omitted means ~ (/home/user).\n  ..: parent directory. -: previous directory. / is the filesystem root."},
{"history", 0, "history [on|off|clear|save]",
     "Recall 64 lines. Local disk history is opt-in (~/.pvsh_history).\n  Prefix private input with a space. off erases disk records.\n  clear resets both histories. save merges this session now."},
{"status", 0, "status",
     "Show the result retained from the previous command.\n  code: exit/result code; 0 usually means success.\n  reason: 0=no worker result, 1=exited, 2=faulted,\n          3=canceled, 4=killed, 7=stopped.\n  start: 0=no startup error; negative values explain rejection.\n  status itself preserves this result; builtins can update it."},
{"jobs", 0, "jobs", "List running and stopped jobs. Start a worker with cmd &."},
{"kill", 0, "kill PID", "Request cancellation of one process by decimal PID from ps.\n  Success means the request was accepted. Other job members continue."},
{"fg", 0, "fg [id]", "Move a job to the foreground. Default: most recently stopped or backgrounded."},
{"bg", 0, "bg [id]", "Resume a stopped job in background. Default: most recently stopped or backgrounded."},
{"exit", 0, "exit [0..255]",
     "Exit the Shell.\n  code: optional integer 0..255; omitted uses the retained code.\n  The text console starts a fresh Shell after exit."},
{"echo", 1, "echo [-n] [-e] [text...]",
     "Print text arguments separated by spaces.\n  -n: do not append a newline.\n  -e: interpret \\n (newline), \\t (tab) and \\\\ (backslash).\n  Options may be combined as separate arguments: -n -e, not -ne.\n  Use single quotes to preserve backslashes through Shell parsing.\n  Example: echo -e 'first\\nsecond'\n  > truncates in place before writing. >> appends."},
{"find", 2, "find [path] [-type f|d] [-name pattern] [-maxdepth N]",
     "Visit the starting path (default .) and its descendants. Quote the name pattern.\n  Example: find logs -type f -name '*.txt'"},
{"du", 2, "du [-b] [--] [path ...]",
     "Sum allocated bytes per path, including directories. Count hard links per name.\n  -b: use logical bytes instead. Print directories after their children."},
{"ls", 2, "ls [-RalhSr] [--] [path ...]",
     "List files or directories (default: current). -R: recurse.\n  -a: include hidden names. -l: show kind and byte length.\n  -h with -l: show binary units. -S: largest first, then name.\n  -r with -S: reverse the order. Failed entries stay last."},
{"stat", 2, "stat [--] path [path ...]",
     "Show type, length and allocated bytes, mount and object IDs, change and\n  read-only state. Paths only. Use ./- for a file named -."},
{"tee", 2, "tee [-a] [--] file",
     "Copy stdin to stdout and one file. -a: append instead of replacing.\n  A closed stdout does not stop the file copy. Use ./- for a file named -."},
{"uniq", 2, "uniq [-c] [--] [file]",
     "Collapse adjacent equal lines. -c: prefix each group with its count.\n  Use - or omit file for stdin. Maximum 4 MiB per line including LF."},
{"sort", 2, "sort [-r] [--] [file]",
     "Stable bytewise line sort. -r: descending order.\n  Use - or omit file for stdin. 8 MiB budget including line indexes."},
{"head", 2, "head [-n N] [--] [file]", "Print the first N lines (default 10). Use - or omit file for stdin."},
{"tail", 2, "tail [-n N] [--] [file]", "Print the last N lines (default 10). Use - or omit file for stdin.\n  Stdin uses a bounded 4 MiB queue. Specify a file for larger tails."},
{"grep", 2, "grep [-rivnc] [--] text [file ...]",
     "Select literal text. -r: descend into directories (default .), prefix paths.\n  Without -r, use - or omit files for stdin.\n  -i: ignore ASCII case. -v: invert selection.\n  -n: number lines per input. -c: print counts instead.\n  Status: 0 selected, 1 none, 2 error."},
{"wc", 2, "wc [-lwc] [--] [file ...]",
     "Count newlines (-l), words (-w) and bytes (-c), in that order.\n  Default: all three. Multiple inputs include a total. Use - for stdin."},
{"cat", 2, "cat [-n] [--] [file ...]",
     "Copy inputs in order. Use - or omit files for stdin. Use ./- for a file named -.\n  -n: number lines across all inputs. Display control bytes as ? on the terminal."},

};
static int shell_equal(const char *a, const char *b) {
  while (*a && *a == *b) {
    a++;
    b++;
  }
  return *a == *b;
}
static inline const ShellCommand *shell_command(const char *s) {
  for (u32 i = 0; i < sizeof(shell_commands) / sizeof(*shell_commands); i++)
    if (shell_equal(s, shell_commands[i].name))
      return shell_commands + i;
  return 0;
}
#ifdef __cplusplus
}
#endif
#endif
