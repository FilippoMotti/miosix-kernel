/***************************************************************************
 *   Copyright (C) 2026 by Motti Filippo                                   *
 *                                                                         *
 *   This program is free software; you can redistribute it and/or modify  *
 *   it under the terms of the GNU General Public License as published by  *
 *   the Free Software Foundation; either version 2 of the License, or     *
 *   (at your option) any later version.                                   *
 *                                                                         *
 *   This program is distributed in the hope that it will be useful,       *
 *   but WITHOUT ANY WARRANTY; without even the implied warranty of        *
 *   MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the         *
 *   GNU General Public License for more details.                          *
 *                                                                         *
 *   As a special exception, if other files instantiate templates or use   *
 *   macros or inline functions from this file, or you compile this file   *
 *   and link it with other works to produce a work based on this file,    *
 *   this file does not by itself cause the resulting work to be covered   *
 *   by the GNU General Public License. However the source code for this   *
 *   file must still be made available in accordance with the GNU General  *
 *   Public License. This exception does not invalidate any other reasons  *
 *   why a work based on this file might be covered by the GNU General     *
 *   Public License.                                                       *
 *                                                                         *
 *   You should have received a copy of the GNU General Public License     *
 *   along with this program; if not, see <http://www.gnu.org/licenses/>   *
 ***************************************************************************/

#pragma once
#include "vga.h"
#include <cstdint>
#include <sys/types.h>
namespace miosix {

uint16_t column = 0;
uint16_t line = 0;
uint16_t *const vga = (uint16_t *const)0x800B8000;
const uint16_t defaultColor = (COLOR8_LIGHT_GREY << 8) | (COLOR8_BLACK << 12);
const uint16_t currenctColor = defaultColor;

void print(char s) {

  switch (s) {
  case '\n':
    newLine();
    break;
  case '\r':
    column = 0;
    break;
  case '\b':
    if (column == 0 && line != 0) {
      line--;
      column = WIDTH;
    }
    vga[line * WIDTH + (--column)] = ' ' | currenctColor;
    break;
  case '\t': {
    if (column == WIDTH) {
      newLine();
    }
    uint16_t tabLen = 4 - (column % 4);
    while (tabLen != 0) {
      vga[line * WIDTH + (column++)] = ' ' | currenctColor;
    }
    break;
  }
  default:
    if (column == WIDTH) {
      newLine();
    }
    vga[line * WIDTH + (column++)] = s | currenctColor;
    break;
  }
}
void scrollUp() {
  for (uint16_t y = 0; y < HEIGHT; y++) {
    for (uint16_t x = 0; x < WIDTH; x++) {
      vga[(y - 1) * WIDTH + x] = vga[y * WIDTH + x];
    }
  }

  for (uint16_t x = 0; x < WIDTH; x++) {
    vga[(HEIGHT - 1) * WIDTH + x] = ' ' | currenctColor;
  }
}
void newLine() {
  if (line < HEIGHT - 1) {
    line++;
    column = 0;
  } else {
    scrollUp();
    column = 0;
  }
}
void Reset() {
  line = 0;
  column = 0;
  for (uint16_t y = 0; y < HEIGHT; y++) {
    for (uint16_t x = 0; x < WIDTH; x++) {
      vga[y * WIDTH + x] = ' ' | defaultColor;
    }
  }
}

} // namespace miosix
