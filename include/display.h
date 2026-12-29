#ifndef DISPLAY_H
#define DISPLAY_H

#include "globals.h"

#ifdef SHOW_PLAYER_LIST
  // Colors are RGB565 with swapped bytes, as that's how they're sent
  #define RGB(r, g, b) (uint16_t)__builtin_bswap16(((r) >> 3) << 11 | ((g) >> 2) << 5 | (b) >> 3)
  #define COLOR_TEXT RGB(230, 230, 230)
  #define COLOR_DIM RGB(130, 130, 130)
  #define COLOR_GOOD RGB(90, 220, 90)
  #define COLOR_BAD RGB(255, 90, 70)

  void clearLines ();
  void addLine (short y, uint8_t scale, uint16_t color, const char *text);
  void showLines ();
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
