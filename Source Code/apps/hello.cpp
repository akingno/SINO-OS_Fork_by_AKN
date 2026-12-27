#include "sdk.h"

extern "C" int main() {
  constexpr char text[] = "Hello, Pavonis!\n";
  const auto* startup = StartupVector();
  if (!startup) return 1;
  return StreamWrite(startup->out, text, sizeof(text)-1) == sizeof(text)-1 ? 0 : 1;
}
