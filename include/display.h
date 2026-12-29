#ifndef DISPLAY_H
#define DISPLAY_H

#include "globals.h"

#ifdef SHOW_PLAYER_LIST
  void initDisplay ();
  void setDisplayAddress (const char *ip);
  void updateDisplay ();
#else
  // Define no-op placeholders for when there's no screen
  #define initDisplay()
  #define setDisplayAddress(a)
  #define updateDisplay()
#endif

#endif
