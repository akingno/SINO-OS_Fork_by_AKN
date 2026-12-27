#ifndef SINO_GSH_PARSE_H
#define SINO_GSH_PARSE_H
#include "../src32/types.h"
#ifdef __cplusplus
extern "C" {
#endif
#define SHELL_LINE 1024u
// Even the shortest two adjacent words require an intervening separator.
#define SHELL_WORDS (SHELL_LINE / 2 + 1)
struct ShellWords {
  u32 argc, used, offsets[SHELL_WORDS];
  char* bytes;
  char literal[SHELL_LINE]; // unexpanded host/editor input
};
static inline bool shell_name_char(char c, bool first) {
  return (c>='a' && c<='z') || (c>='A' && c<='Z') || c=='_' || (!first && c>='0' && c<='9');
}
/* Explicit input length rejects embedded NUL. Quotes concatenate, and an empty
 * quoted word still has an argv slot. Failed parses never execute a prefix. */
// Parse a single stage after splitting unquoted operators.
static int shell_parse(const char *input, u32 length, ShellWords *words,
                       char* storage=nullptr, u32 capacity=SHELL_LINE,
                       char* (*lookup)(const char*)=nullptr) {
  words->bytes = storage ? storage : words->literal;
  if (!storage) capacity=SHELL_LINE;
  words->argc = words->used = 0;
  if (length >= SHELL_LINE)
    return -1;
  u32 pos = 0;
  while (pos < length) {
    while (pos < length && (input[pos] == ' ' || input[pos] == '\t'))
      pos++;
    if (pos == length)
      break;
    if (words->argc == SHELL_WORDS)
      return -1;
    words->offsets[words->argc++] = words->used;
    char quote = 0;
    while (pos < length) {
      char c = input[pos++];
      if (!quote && (c == ' ' || c == '\t'))
        break;
      if (!c || ((u8)c < 32 && c != '\t'))
        return -1;
      if (c == '\\' && quote != '\'') {
        if (pos == length)
          return -1;
        c = input[pos++];
        if (!c || (u8)c < 32)
          return -1;
      } else if (c == '\'' || c == '"') {
        if (!quote) {
          quote = c;
          continue;
        }
        if (quote == c) {
          quote = 0;
          continue;
        }
      } else if (c=='$' && quote!='\'' && lookup) {
        bool braced=pos<length && input[pos]=='{';
        if (braced) ++pos;
        u32 start=pos;
        while (pos<length && shell_name_char(input[pos],pos==start)) ++pos;
        if (pos==start) return -1;
        char name[SHELL_LINE];
        for (u32 i=start;i<pos;++i) name[i-start]=input[i];
        name[pos-start]=0;
        if (braced && (pos==length || input[pos++]!='}')) return -1;
        for (auto* value=lookup(name);value && *value;++value) {
          if (words->used+1>=capacity) return -2;
          words->bytes[words->used++]=*value;
        }
        continue;
      } else if (!quote &&
                 (c == '|' || c == '&' || c == ';' || c == '<' || c == '>' ||
                  c == '$' || c == '`' || c == '*' || c == '?'))
        return -1;
      if (words->used+1>=capacity) return -2;
      words->bytes[words->used++] = c;
    }
    if (quote)
      return -1;
    if (words->used>=capacity) return -2;
    words->bytes[words->used++] = 0;
  }
  return 0;
}
/* A single unquoted output operator is recognized by the caller. */
static inline u32 shell_output_operator(const char* input, u32 length, char symbol='>') {
  char quote = 0;
  for (u32 i = 0; i < length; i++) {
    char c = input[i];
    if (c == '\\' && quote != '\'') {
      i++;
    } else if (c == quote) {
      quote = 0;
    } else if (!quote && (c == '\'' || c == '"')) {
      quote = c;
    } else if (!quote && c == symbol) {
      return i;
    }
  }
  return length;
}
struct ShellPipeline {
  u32 count, start[8], sizes[8], end;
  bool background;
  const char* error;
};
static inline bool shell_pipeline(const char* text,u32 size,ShellPipeline& p) {
  p={};
  p.end=shell_output_operator(text,size,'&');
  p.background=p.end<size;
  if (p.background)
    for (u32 i=p.end+1;i<size;++i) if (text[i]!=' ' && text[i]!='\t') return false;
  for (u32 pos=0;;) {
    if (p.count==8) { p.error="pipeline limit (8 stages)\n"; return false; }
    u32 n=shell_output_operator(text+pos,p.end-pos,'|');
    u32 first=0;
    while (first<n && (text[pos+first]==' ' || text[pos+first]=='\t')) ++first;
    if (first==n && (p.count || p.background || n!=p.end)) return false;
    p.start[p.count]=pos;
    p.sizes[p.count++]=n;
    pos+=n;
    if (pos==p.end) break;
    ++pos;
  }
  if (p.count>1 && shell_output_operator(text,p.end)!=p.end) {
    p.error="output redirection unavailable in pipelines\n"; return false;
  }
  return true;
}
/* Normalize within an explicit grant root. Absolute syntax denotes that root.
 */
static int shell_path(const char *cwd, const char *path, char out[128]) {
  u32 used = 0, pos = 0;
  if (*path != '/')
    while (cwd[used]) {
      if (used == 127)
        return -1;
      out[used] = cwd[used];
      used++;
    }
  while (path[pos]) {
    while (path[pos] == '/')
      pos++;
    if (!path[pos])
      break;
    u32 start = pos;
    while (path[pos] && path[pos] != '/')
      pos++;
    u32 length = pos - start;
    if (length == 1 && path[start] == '.')
      continue;
    if (length == 2 && path[start] == '.' && path[start + 1] == '.') {
      if (!used)
        return -1;
      while (used && out[used - 1] != '/')
        used--;
      if (used)
        used--;
      continue;
    }
    if (used + (used != 0) + length >= 128)
      return -1;
    if (used)
      out[used++] = '/';
    for (u32 i = 0; i < length; i++)
      out[used++] = path[start + i];
  }
  out[used] = 0;
  return 0;
}
static int shell_integer(const char *text, i32 *out) {
  u32 value = 0, limit = 2147483647u;
  int negative = *text == '-';
  if (negative) {
    text++;
    limit++;
  }
  if (!*text)
    return -1;
  for (; *text; text++) {
    if (*text < '0' || *text > '9')
      return -1;
    u32 digit = (u32)(*text - '0');
    if (value > (limit - digit) / 10)
      return -1;
    value = value * 10 + digit;
  }
  *out = (i32)(negative ? 0u - value : value);
  return 0;
}
#ifdef __cplusplus
}
#endif
#endif
