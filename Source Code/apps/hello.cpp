#include "sdk.h"

extern "C" int main() {
  constexpr char text[] = "Hello, Pavonis!\n";
  const auto* startup = StartupVector();
  if (!startup) return 1;
  return StreamWriteAll(startup->out, text, sizeof(text)-1) == S_OK ? 0 : 1;
}
