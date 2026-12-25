#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "../../user/line_edit.h"
#include "../../user/gsh_parse.h"
int main(void){LineEditor e={0};
#ifdef SINO_EXT2_CANDIDATE
 static_assert(LINE_EDIT_BYTES==1024 && SHELL_LINE==1024,"B line capacity is an explicit contract");
 char boundary[1025];memset(boundary,'x',1024);boundary[1024]=0;
 assert(line_insert(&e,boundary,1023)==1&&e.length==1023);assert(line_insert(&e,"y",1)<0&&e.length==1023);
 ShellWords words{};assert(shell_parse(boundary,1023,&words)==0&&words.argc==1&&words.used==1024);
 assert(shell_parse(boundary,1024,&words)<0&&words.argc==0&&words.used==0);line_set(&e,"");
#endif
 assert(line_insert(&e,"ab",2)==1);assert(line_key(&e,331)==1);
 assert(line_insert(&e,"\xe4\xbd\xa0",3)==1);assert(!strcmp(e.text,"a你b"));
 assert(line_key(&e,8)==1&&!strcmp(e.text,"ab"));
 line_key(&e,327);line_key(&e,339);assert(!strcmp(e.text,"b"));
 line_key(&e,335);assert(line_insert(&e,"\xe5\xa5\xbd",3)==1);
 line_key(&e,331);line_key(&e,339);assert(!strcmp(e.text,"b"));
 char full[LINE_EDIT_BYTES];memset(full,'x',LINE_EDIT_BYTES-1);full[LINE_EDIT_BYTES-1]=0;line_set(&e,full);
 assert(line_insert(&e,"y",1)<0&&e.length==LINE_EDIT_BYTES-1&&e.cursor==LINE_EDIT_BYTES-1);
 assert(line_insert(&e,"\xc0\x80",2)<0);
 line_set(&e,"");assert(!line_key(&e,8)&&!line_key(&e,339));
 puts("LINE EDIT PASS");return 0;}
