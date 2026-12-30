#pragma once
#include "../../src32/types.h"
#include "../../src32/product-version.h"

namespace branding {
constexpr char product[]="PAVONIS " PAVONIS_VERSION;
constexpr char arch[]="x86";
constexpr char shell[]="PavoShell";
constexpr u8 ansi[]={0,4,2,6,1,5,3,7};
constexpr u8 ink(char ring,u8 background) {
  return ring=='#' ? (background==2 ? 10 : 2) : ring=='O' ? 10 : 9;
}

// Start-up lettering of the Shell. Every mark is shown as '#': '#' and '+' are
// the outer and inner ring of a letter, 'O' and 'o' those of the peacock's eye.
static constexpr u32 BANNER_WIDTH=79;
static constexpr char banner[][BANNER_WIDTH+1]={
  "######     ##    ##    ##    OOOOOO     ###### ##    ## ####### ##      ##",
  "#+   +#   #++#   #+    +#   OOooooOO   #+      #+    +# #+      #+      #+",
  "#+   +#  #+  +#  #+    +#  OOoo  ooOO  #+      #++++++# #++++   #+      #+",
  "#++++#  #+    +#  #+  +#   OOoo  ooOO   +++++  #+    +# #+      #+      #+",
  "#+      #++++++#   #++#     OOooooOO        +# #+    +# #+      #+      #+",
  "##      ##    ##    ##       OOOOOO    ######  ##    ## ####### ####### #######"
};
// A view into the wordmark, including the spaces at the rounded corners.
constexpr u32 eyeWidth=10, eyeHeight=sizeof(banner)/sizeof(banner[0]);
constexpr const char* eye(u32 y) { return banner[y]+27; }
static_assert(eye(2)[0]=='O' && eye(2)[eyeWidth-1]=='O');
}
