#pragma once
#include "../platform/include/decimal.h"
#include "../platform/include/math_x87.h"

namespace calc {
struct Parser {
  const char* p;
  const char* error=nullptr;
  const char* reason=nullptr;

  void spaces() { while (*p==' ' || *p=='\t') ++p; }
  bool take(char c) {
    spaces();
    if (*p!=c) return false;
    ++p;
    return true;
  }
  double fail(const char* at,const char* why) {
    if (!error) { error=at; reason=why; }
    return 0;
  }
  static bool name(const char* start,const char* end,const char* token) {
    while (start!=end && *token && *token==*start) { ++start; ++token; }
    return start==end && !*token;
  }
  double atom(int depth) {
    if (take('+')) return expression(3,depth+1);
    if (take('-')) return -expression(3,depth+1);
    if (take('(')) {
      double v=expression(1,depth+1);
      return take(')')?v:fail(p,"expected ')'");
    }
    const char* start=p;
    if (*p>='a' && *p<='z') {
      while ((*p>='a' && *p<='z') || (*p>='0' && *p<='9')) ++p;
      const char* end=p;
      if (name(start,end,"pi")) return pavonis::math::pi;
      if (!take('(')) return fail(p,"expected '('");
      double x=expression(1,depth+1);
      if (name(start,end,"pow") || name(start,end,"atan2")) {
        if (!take(',')) return fail(p,"expected ','");
        double y=expression(1,depth+1);
        if (!take(')')) return fail(p,"expected ')'");
        return name(start,end,"pow")?pavonis::math::pow(x,y):pavonis::math::atan2(x,y);
      }
      if (!take(')')) return fail(p,"expected ')'");
      using namespace pavonis::math;
      static const struct { const char* id; double (*fn)(double); } functions[]={
        {"sqrt",sqrt},{"sin",sin},{"cos",cos},{"tan",tan},{"atan",atan},
        {"asin",asin},{"acos",acos},{"exp",exp},{"exp2",exp2},
        {"log",log},{"ln",log},{"log2",log2},{"log10",log10}
      };
      for (auto& f:functions) if (name(start,end,f.id)) return f.fn(x);
      return fail(start,"unknown function");
    }
    double value;
    const auto status=pavonis::decimal::parse(start,value,&p);
    if (status==pavonis::decimal::Status::Invalid) return fail(p,"expected number");
    if (status!=pavonis::decimal::Status::Ok) return fail(start,"number out of range");
    return value;
  }
  // Right-associative exponentiation binds more tightly than unary minus.
  double expression(int minPriority=1,int depth=0) {
    if (depth>=24) return fail(p,"expression too deep");
    double x=atom(depth);
    while (!error) {
      spaces();
      char op=*p;
      int priority=op=='^'?3:(op=='*'||op=='/')?2:(op=='+'||op=='-')?1:0;
      if (priority<minPriority) break;
      ++p;
      double y=expression(priority+(op!='^'),depth+1);
      if (op=='+') x+=y;
      else if (op=='-') x-=y;
      else if (op=='*') x*=y;
      else if (op=='/') x/=y;
      else x=pavonis::math::pow(x,y);
    }
    return x;
  }
};

inline int execute(u32 argc,char** argv) {
  if (argc<2) { diagnostic("usage: calc 'expression'"); return 2; }
  static char input[1024];
  u32 used=0;
  for (u32 i=1;i<argc;++i) {
    u32 n=strlen(argv[i]);
    if (n>=sizeof(input)-used-(i>1)) { diagnostic("calc: expression too long"); return 2; }
    if (i>1) input[used++]=' ';
    memcpy(input+used,argv[i],n);
    used+=n;
  }
  input[used]=0;
  Parser parser{input};
  double value=parser.expression();
  if (*parser.p) parser.fail(parser.p,"unexpected token");
  char text[32];
  if (parser.error) {
    number((u32)(parser.error-input)+1,text);
    diagnostic("calc: column ",text,": ",parser.reason);
    return 2;
  }
  if (pavonis::decimal::format(value,text,sizeof(text),15)!=pavonis::decimal::Status::Ok) return 1;
  return put(text)<0 || put("\n")<0;
}
} // namespace calc

