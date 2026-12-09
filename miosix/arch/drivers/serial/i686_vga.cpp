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

#include "i686_vga.h"
#include "arch/cpu/i686/font8x8_basic.h"
#include "arch/cpu/i686/interfaces-impl/ioapic.h"
#include "arch/cpu/i686/interfaces-impl/lapic.h"
#include "arch/cpu/i686/interfaces-impl/mmu.h"
#include "arch/cpu/i686/interfaces-impl/multiboot2.h"
#include "filesystem/ioctl.h"
#include "interfaces/interrupts.h"
#include "kernel/thread.h"
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <errno.h>
#include <termios.h>

namespace miosix {
#define KBASE 0x80000000

#define QUEUE_CAPACITY 128

#define FONT_W 8
#define FONT_H 8
/* Codepage 437 (VGA text mode) */
#define C_AGRAVE 0x85 /* à */
#define C_EGRAVE 0x8A /* è */
#define C_EACUTE 0x82 /* é */
#define C_IGRAVE 0x8D /* ì */
#define C_OGRAVE 0x95 /* ò */
#define C_UGRAVE 0x97 /* ù */
#define C_CCEDIL 0x87 /* ç */
#define C_POUND 0x9C  /* £ */
#define C_DEG 0xF8    /* ° */
#define C_SECT 0x15   /* § */

#define KEYMAP_SIZE 0x3A /* scancode 0x00..0x39 */

// Scan code set 1, italian keyboard
static const uint8_t lowercase[KEYMAP_SIZE] = {
    /*00*/ 0,        27,
    /*02*/ '1',      '2',      '3',  '4',  '5', '6', '7', '8', '9', '0',
    /*0C*/ '\'',     C_IGRAVE, '\b', '\t',
    /*10*/ 'q',      'w',      'e',  'r',  't', 'y', 'u', 'i', 'o', 'p',
    /*1A*/ C_EGRAVE, '+',      '\n',
    /*1D*/ 0, /* ctrl */
    /*1E*/ 'a',      's',      'd',  'f',  'g', 'h', 'j', 'k', 'l',
    /*27*/ C_OGRAVE, C_AGRAVE, '\\',
    /*2A*/ 0, /* shift sx */
    /*2B*/ C_UGRAVE,
    /*2C*/ 'z',      'x',      'c',  'v',  'b', 'n', 'm',
    /*33*/ ',',      '.',      '-',
    /*36*/ 0, /* shift dx */
    /*37*/ '*',
    /*38*/ 0, /* alt */
    /*39*/ ' '};

static const uint8_t uppercase[KEYMAP_SIZE] = {
    /*00*/ 0,        27,
    /*02*/ '!',      '"',   C_POUND, '$',  '%', '&', '/', '(', ')', '=',
    /*0C*/ '?',      '^',   '\b',    '\t',
    /*10*/ 'Q',      'W',   'E',     'R',  'T', 'Y', 'U', 'I', 'O', 'P',
    /*1A*/ C_EACUTE, '*',   '\n',
    /*1D*/ 0,
    /*1E*/ 'A',      'S',   'D',     'F',  'G', 'H', 'J', 'K', 'L',
    /*27*/ C_CCEDIL, C_DEG, '|',
    /*2A*/ 0,
    /*2B*/ C_SECT,
    /*2C*/ 'Z',      'X',   'C',     'V',  'B', 'N', 'M',
    /*33*/ ';',      ':',   '_',
    /*36*/ 0,
    /*37*/ '*',
    /*38*/ 0,
    /*39*/ ' '};

// This is a series of codes that are sent as two codes: they are all in the
// form 0xE0, 0xXX(where XX is the number in this array)
static const ExtKey extKeys[] = {
    {0x4D, "\x1b[C"},  // Arrow up
    {0x4B, "\x1b[D"},  // Arrow down
    {0x47, "\x1b[H"},  // Home
    {0x4F, "\x1b[F"},  // End
    {0x49, "\x1b[5~"}, // Page Up
    {0x51, "\x1b[6~"}, // Page Down
    {0x52, "\x1b[2~"}, // Insert
    {0x53, "\x1b[3~"}, // Canc (Delete)
    {0x1C, "\n"},      // Numpad enter
    {0x35, "/"},       // Numpad "/"
};

static inline const char *translateExtended(uint8_t scanCode) {
  for (const ExtKey &k : extKeys)
    if (k.code == scanCode)
      return k.seq;
  return nullptr;
}
static inline uint8_t altGrChar(uint8_t scanCode, bool shift) {
  switch (scanCode) {
  case 0x0C:
    return '`';
  case 0x0D:
    return '~';
  case 0x1A:
    return shift ? '{' : '[';
  case 0x1B:
    return shift ? '}' : ']';
  case 0x27:
    return '@';
  case 0x28:
    return '#';
  }
  return 0;
}

static inline void outb(uint16_t port, uint8_t val) {
  __asm__ volatile("outb %0, %1" : : "a"(val), "Nd"(port) : "memory");
}

static inline uint8_t inb(uint16_t port) {
  uint8_t ret;
  __asm__ volatile("inb %1, %0" : "=a"(ret) : "Nd"(port) : "memory");
  return ret;
}

VGAConsole::VGAConsole(uint32_t multiboot_addr)
    : Device(Device::TTY), rxQueue(QUEUE_CAPACITY) {
  videoSetup(multiboot_addr + KBASE);
  GlobalIrqLock dLock;
  IRQregisterIrq(dLock, 1, &VGAConsole::IRQKeyboardHandler, this);
  enableIrqIOAPIC(1, 33, APICGetID());
  setMaskIOAPIC(1, false);
}

int VGAConsole::videoSetup(uint32_t multiboot_addr) {
  uint32_t total_size = *(uint32_t *)multiboot_addr;
  uint32_t end_addr = multiboot_addr + total_size;

  struct multiboot_tag *tag = (struct multiboot_tag *)(multiboot_addr + 8);
  struct multiboot_tag_framebuffer *framebuffer_tag = nullptr;

  // Find tag framebuffer
  while ((uint32_t)tag < end_addr && tag->type != MULTIBOOT_TAG_TYPE_END) {
    if (tag->type == MULTIBOOT_TAG_TYPE_FRAMEBUFFER) {
      framebuffer_tag = (struct multiboot_tag_framebuffer *)tag;
      // check if is rgb frambuffer
      if (framebuffer_tag->common.framebuffer_type !=
          MULTIBOOT_FRAMEBUFFER_TYPE_RGB)
        return -1;
      if (framebuffer_tag->common.framebuffer_addr >> 32)
        return -2;
      // save tag information
      fb.addr = (uint8_t *)(uint32_t)framebuffer_tag->common.framebuffer_addr;
      fb.pitch = framebuffer_tag->common.framebuffer_pitch;
      fb.width = framebuffer_tag->common.framebuffer_width;
      fb.height = framebuffer_tag->common.framebuffer_height;
      fb.bpp = framebuffer_tag->common.framebuffer_bpp;
      fb.rpos = framebuffer_tag->framebuffer_red_field_position;
      fb.rsize = framebuffer_tag->framebuffer_red_mask_size;
      fb.gpos = framebuffer_tag->framebuffer_green_field_position;
      fb.gsize = framebuffer_tag->framebuffer_green_mask_size;
      fb.bpos = framebuffer_tag->framebuffer_blue_field_position;
      fb.bsize = framebuffer_tag->framebuffer_blue_mask_size;
      // map all the pages of the linear frame buffer
      uint32_t start = (uint32_t)framebuffer_tag->common.framebuffer_addr;
      uint32_t end = (uint32_t)(fb.addr + fb.pitch * fb.height + 0xFFF);
      for (uint32_t a = start; a < end; a += 0x1000)
        map_page(a, a, 0x10);
      break;
    }

    // Align the size to 8 bytes.
    uint32_t tag_size = tag->size;
    if ((tag_size % 8) != 0)
      tag_size += (8 - tag_size % 8);

    tag = (struct multiboot_tag *)((uint32_t)tag + tag_size);
  }

  if (!framebuffer_tag)
    return -3;
  // determine the sizes of a line, a column
  column = fb.width / FONT_W;
  row = fb.height / FONT_H;
  cursor_x = cursor_y = 0;
  pixelwidth = fb.bpp / 8;
  fg_color = fb_color(0xFF, 0xFF, 0xFF);
  bg_color = fb_color(0x00, 0x00, 0x00);
  switch (fb.bpp) {
  case 32:
    fb_fillrect32(0, 0, fb.width, fb.height, bg_color);
    break;
  case 24:
    fb_fillrect24(0, 0, fb.width, fb.height, bg_color);
    break;
  case 16:
    fb_fillrect16(0, 0, fb.width, fb.height, bg_color);
    break;
  }
  return 0;
}
inline uint32_t VGAConsole::fb_color(uint8_t r, uint8_t g, uint8_t b) {
  return ((uint32_t)(r >> (8 - fb.rsize)) << fb.rpos) |
         ((uint32_t)(g >> (8 - fb.gsize)) << fb.gpos) |
         ((uint32_t)(b >> (8 - fb.bsize)) << fb.bpos);
}

inline void VGAConsole::fb_putpixel(uint32_t x, uint32_t y, uint32_t color) {
  uint8_t *pixel = fb.addr + y * fb.pitch + x * pixelwidth;
  // switch based on how many bits per pixel is configured the vga
  switch (fb.bpp) {
  case 32:
    *(volatile uint32_t *)pixel = color;
    break;
  case 24:
    pixel[0] = color & 255;
    pixel[1] = (color >> 8) & 255;
    pixel[2] = (color >> 16) & 255;
    break;
  case 16:
    *(volatile uint16_t *)pixel = color;
    break;
  }
}

void VGAConsole::fb_fillrect32(uint32_t x, uint32_t y, uint32_t w, uint32_t h,
                               uint32_t color) {
  if (x >= fb.width || y >= fb.height)
    return;

  if (w > fb.width - x)
    w = fb.width - x;

  if (h > fb.height - y)
    h = fb.height - y;

  uint8_t *screen = fb.addr + y * fb.pitch + x * pixelwidth;

  // Optimizing the putpixel calls
  for (uint32_t i = 0; i < h; i++) {
    for (uint32_t j = 0; j < w; j++) {
      *(volatile uint32_t *)(screen + j * pixelwidth) = color;
    }
    screen += fb.pitch;
  }
}
void VGAConsole::fb_fillrect24(uint32_t x, uint32_t y, uint32_t w, uint32_t h,
                               uint32_t color) {
  if (x >= fb.width || y >= fb.height)
    return;

  if (w > fb.width - x)
    w = fb.width - x;

  if (h > fb.height - y)
    h = fb.height - y;

  uint8_t *screen = fb.addr + y * fb.pitch + x * pixelwidth;

  uint8_t red = color & 255;
  uint8_t green = (color >> 8) & 255;
  uint8_t blue = (color >> 16) & 255;

  // Optimizing the putpixel calls
  for (uint32_t i = 0; i < h; i++) {
    for (uint32_t j = 0; j < w; j++) {
      screen[j * pixelwidth] = red;
      screen[j * pixelwidth + 1] = green;
      screen[j * pixelwidth + 2] = blue;
    }
    screen += fb.pitch;
  }
}

void VGAConsole::fb_fillrect16(uint32_t x, uint32_t y, uint32_t w, uint32_t h,
                               uint32_t color) {
  if (x >= fb.width || y >= fb.height)
    return;

  if (w > fb.width - x)
    w = fb.width - x;

  if (h > fb.height - y)
    h = fb.height - y;

  uint8_t *screen = fb.addr + y * fb.pitch + x * pixelwidth;

  // Optimizing the putpixel calls
  for (uint32_t i = 0; i < h; i++) {
    for (uint32_t j = 0; j < w; j++) {
      *(volatile uint16_t *)(screen + j * pixelwidth) = (uint16_t)color;
    }
  }
  screen += fb.pitch;
}

void VGAConsole::fb_draw_char32(uint32_t character, uint32_t x, uint32_t y,
                                uint32_t fg, uint32_t bg) {
  if (x >= fb.width || y >= fb.height)
    return;

  uint32_t w = FONT_W;
  if (FONT_W > fb.width - x)
    w = fb.width - x;

  uint32_t h = FONT_H;
  if (FONT_H > fb.height - y)
    h = fb.height - y;

  // because we use ascii font
  if (character >= 128)
    character = '?';

  uint8_t *screen = fb.addr + y * fb.pitch + x * pixelwidth;
  const uint8_t *c = (const uint8_t *)font8x8_basic[character];

  for (uint32_t i = 0; i < h; i++) {
    uint8_t bits = c[i];
    for (uint32_t j = 0; j < w; j++) {
      // the font is LSB
      uint32_t color = (bits & (1 << j)) ? fg : bg;
      *(volatile uint32_t *)(screen + j * pixelwidth) = color;
    }
    screen += fb.pitch;
  }
}
void VGAConsole::fb_draw_char24(uint32_t character, uint32_t x, uint32_t y,
                                uint32_t fg, uint32_t bg) {

  if (x >= fb.width || y >= fb.height)
    return;

  uint32_t w = FONT_W;
  if (FONT_W > fb.width - x)
    w = fb.width - x;

  uint32_t h = FONT_H;
  if (FONT_H > fb.height - y)
    h = fb.height - y;
  // because we use ascii font
  if (character >= 128)
    character = '?';

  uint8_t *screen = fb.addr + y * fb.pitch + x * pixelwidth;

  const uint8_t *c = (const uint8_t *)font8x8_basic[character];

  for (uint32_t i = 0; i < h; i++) {
    uint8_t bits = c[i];
    for (uint32_t j = 0; j < w; j++) {
      // the font is LSB
      uint32_t color = (bits & (1 << j)) ? fg : bg;
      screen[j * pixelwidth] = color & 255;
      screen[j * pixelwidth + 1] = (color >> 8) & 255;
      screen[j * pixelwidth + 2] = (color >> 16) & 255;
    }
    screen += fb.pitch;
  }
}
void VGAConsole::fb_draw_char16(uint32_t character, uint32_t x, uint32_t y,
                                uint32_t fg, uint32_t bg) {

  if (x >= fb.width || y >= fb.height)
    return;

  uint32_t w = FONT_W;
  if (FONT_W > fb.width - x)
    w = fb.width - x;

  uint32_t h = FONT_H;
  if (FONT_H > fb.height - y)
    h = fb.height - y;
  // because we use ascii font
  if (character >= 128)
    character = '?';

  uint8_t *screen = fb.addr + y * fb.pitch + x * pixelwidth;

  const uint8_t *c = (const uint8_t *)font8x8_basic[character];

  for (uint32_t i = 0; i < h; i++) {
    uint8_t bits = c[i];
    for (uint32_t j = 0; j < w; j++) {
      // the font is LSB
      uint32_t color = (bits & (1 << j)) ? fg : bg;
      *(volatile uint16_t *)(screen + j * pixelwidth) = (uint16_t)color;
    }
    screen += fb.pitch;
  }
}

void VGAConsole::console_scroll(void) {
  uint32_t line_bytes = FONT_H * fb.pitch;

  memmove(fb.addr, fb.addr + line_bytes, (row - 1) * line_bytes);
  switch (fb.bpp) {
  case 32:
    fb_fillrect32(0, (row - 1) * FONT_H, fb.width, FONT_H, bg_color);
    break;
  case 24:
    fb_fillrect24(0, (row - 1) * FONT_H, fb.width, FONT_H, bg_color);
    break;
  case 16:
    fb_fillrect16(0, (row - 1) * FONT_H, fb.width, FONT_H, bg_color);
    break;
  }
}
void VGAConsole::console_newline() {
  cursor_x = 0;
  cursor_y++;
  if (cursor_y >= row) {
    cursor_y = row - 1;
    console_scroll();
  }
}
void VGAConsole::fb_clear() {
  switch (fb.bpp) {
  case 32:
    fb_fillrect32(0, 0, fb.width, FONT_H, bg_color);
    break;
  case 24:
    fb_fillrect24(0, 0, fb.width, FONT_H, bg_color);
    break;
  case 16:
    fb_fillrect16(0, 0, fb.width, FONT_H, bg_color);
    break;
  }
}
void VGAConsole::console_putchar(char c) {
  // very simple and unoptimazed state machine for reading \033[1D \033[1D that
  // console_device emits when a backspace is sent via the keyboard
  // TODO: optimize and make it general
  switch (escState) {
  case 1:
    if (c == '[')
      escState = 2;
    else
      escState = 0;
    return;
  case 2:
    if (c == '1')
      escState = 3;
    else
      escState = 0;
    return;
  case 3:
    if (c == 'D')
      escState = 4;
    else
      escState = 0;
    return;
  case 4:
    if (c == ' ')
      escState = 5;
    else
      escState = 0;
    return;
  case 5:
    if (c == '\e')
      escState = 6;
    else
      escState = 0;
    return;
  case 6:
    if (c == '[')
      escState = 7;
    else
      escState = 0;
    return;
  case 7:
    if (c == '1')
      escState = 8;
    else
      escState = 0;
    return;
  case 8:
    if (c == 'D')
      c = '\b';
    escState = 0;
  }
  switch (c) {
  case '\b':
  case '\x7f':
    // move back one character (rubout previous character)
    if (cursor_x == 0) {
      if (cursor_y == 0) {
        break;
      } else {
        cursor_y--;
        cursor_x = column - 1;
      }
    } else {
      cursor_x--;
    }
    switch (fb.bpp) {
    case 32:
      fb_draw_char32(' ', cursor_x * FONT_W, cursor_y * FONT_H, fg_color,
                     bg_color);
      break;
    case 24:
      fb_draw_char24(' ', cursor_x * FONT_W, cursor_y * FONT_H, fg_color,
                     bg_color);
      break;
    case 16:
      fb_draw_char16(' ', cursor_x * FONT_W, cursor_y * FONT_H, fg_color,
                     bg_color);
      break;
    }

    break;

  case '\t':
    // move to next column divisible by 8
    cursor_x += 8 - (cursor_x % 8);
    if (cursor_x >= column) {
      console_newline();
    }
    break;

  case '\f':
    // clear screen
    fb_clear();
    cursor_y = 0;
    cursor_x = 0;
    break;

  case '\r':
    // back to the start of the current line
    cursor_x = 0;
    break;

  case '\n':
    // move down to next line, back to left side
    console_newline();
    break;

  case '\e':
    // escape character, change character attributes
    escState = 1;
    break;

  default:
    switch (fb.bpp) {
    case 32:
      fb_draw_char32((uint8_t)c, cursor_x * FONT_W, cursor_y * FONT_H, fg_color,
                     bg_color);
      break;
    case 24:
      fb_draw_char24((uint8_t)c, cursor_x * FONT_W, cursor_y * FONT_H, fg_color,
                     bg_color);
      break;
    case 16:
      fb_draw_char16((uint8_t)c, cursor_x * FONT_W, cursor_y * FONT_H, fg_color,
                     bg_color);
      break;
    }
    cursor_x++;
    if (cursor_x >= column) {
      console_newline();
    }
    break;
  }
}

ssize_t VGAConsole::readBlock(void *buffer, size_t size, off_t where) {
  Lock<KernelMutex> l(rxMutex);
  char *buf = reinterpret_cast<char *>(buffer);
  size_t result = 0;
  FastGlobalIrqLock dLock;
  DeepSleepLock dpLock;
  for (;;) {
    // Try to get data from the queue
    for (; result < size; result++) {
      if (rxQueue.tryGet(buf[result]) == false)
        break;
      // This is here just not to keep IRQ disabled for the whole loop
      FastGlobalIrqUnlock eLock(dLock);
    }
    if (result > 0)
      break;
    // Wait for data in the queue
    rxWaiting = Thread::IRQgetCurrentThread();
    do
      Thread::IRQglobalIrqUnlockAndWait(dLock);
    while (rxWaiting);
  }
  return result;
}

ssize_t VGAConsole::writeBlock(const void *buffer, size_t size, off_t where) {
  Lock<KernelMutex> l(mutex);
  const char *buf = reinterpret_cast<const char *>(buffer);
  for (size_t i = 0; i < size; i++)
    console_putchar(buf[i]);
  return size;
}
void VGAConsole::IRQKeyboardHandler() noexcept {

  uint8_t raw = inb(0x60);
  if (raw == 0xE0) { // Extended keyboard
    extended = true;
    return;
  }
  if (raw == 0xE1) { // Pause is the series code 0xE1, 0x1D, 0x45, 0xE1, 0x9D,
                     // 0xC5, so when we read the first we skip the next 5
    pauseSkip = 5;
    return;
  }
  if (pauseSkip) {
    pauseSkip--;
    return;
  }
  // Note that scancodes with extended byte (E0) generates two different
  // interrupts: the first containing the E0 byte, the second containing the
  // scancode
  bool ext = extended;
  extended = false;
  uint8_t scanCode = raw & 0x7F; // What key is pressed
  bool released = raw & 0x80;    // Press down, or released

  bool queued = false;
  switch (scanCode) {
  case 0x2A: // left shift
    if (!ext)
      lshift = !released;
    break;
  case 0x36: // right shift
    if (!ext)
      rshift = !released;
    break;
  case 0x1D: // control
    ctrl = !released;
    break;
  case 0x38: // alt and alt Gr
    if (ext) // alt Gr is 0xE0, 0x38
      altGr = !released;
    else
      alt = !released;
    break;
  case 0x3A: // caps lock
    if (!released && !ext)
      capsLock = !capsLock;
    break;
  default: {
    if (released)
      break;
    if (ext) {
      const char *seq = translateExtended(scanCode);
      if (!seq)
        break;
      size_t n = strlen(seq);
      // size check because this code is longer than a char
      if (rxQueue.size() + n > QUEUE_CAPACITY)
        break;
      for (size_t i = 0; i < n; i++) {
        rxQueue.tryPut(seq[i]);
      }
      queued = true;
      break;
    }
    uint8_t code;
    bool shift = lshift || rshift;

    // < and >
    // doing this, because ot of the keymap space, between 0x3a and 0x56 there
    // would be basically a hole
    if (scanCode == 0x56) {
      code = shift ? '>' : '<';
    } else {
      if (scanCode >= KEYMAP_SIZE)
        break;
      uint8_t base = lowercase[scanCode];
      code = shift ? uppercase[scanCode] : base;

      if (altGr) {
        code = altGrChar(scanCode, shift);
        if (code == 0) // Undefined
          break;
      }

      // Only letters have the caps
      if (capsLock && base >= 'a' && base <= 'z')
        code = shift ? base : uppercase[scanCode];

      if (ctrl && base >= 'a' && base <= 'z')
        code = base - 'a' + 1;
    }
    if (code != 0)
      queued = rxQueue.tryPut(static_cast<char>(code));
  }
  }
  if (rxWaiting) {
    rxWaiting->IRQwakeup();
    rxWaiting = nullptr;
  }
}
void VGAConsole::IRQwrite(const char *str) {
  while (*str)
    console_putchar(*str++);
}

int VGAConsole::ioctl(int cmd, void *arg) {
  if (reinterpret_cast<unsigned>(arg) & 0b11)
    return -EFAULT; // Unaligned
  termios *t = reinterpret_cast<termios *>(arg);
  switch (cmd) {
  case IOCTL_SYNC:
    return 0;
  case IOCTL_TCGETATTR:
    t->c_iflag = IGNBRK | IGNPAR;
    t->c_oflag = 0;
    t->c_cflag = CS8;
    t->c_lflag = 0;
    return 0;
  case IOCTL_TCSETATTR_NOW:
  case IOCTL_TCSETATTR_DRAIN:
  case IOCTL_TCSETATTR_FLUSH:
    // Changing things at runtime unsupported, so do nothing, but don't
    // return error as console_device.h implements some attribute changes
    return 0;
  default:
    return -ENOTTY;
  }
}

} // namespace miosix
