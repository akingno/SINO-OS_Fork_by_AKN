#pragma once
#include "sdk.h"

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
