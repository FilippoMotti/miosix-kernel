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
#include "arch/cpu/i686/interfaces-impl/ioapic.h"
#include "arch/cpu/i686/interfaces-impl/lapic.h"
#include "filesystem/ioctl.h"
#include "interfaces/interrupts.h"
#include "kernel/thread.h"
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <errno.h>
#include <termios.h>

namespace miosix {
#define COLOR8_BLACK 0
#define COLOR8_LIGHT_GREY 7

#define WIDTH 80
#define HEIGHT 25
#define QUEUE_CAPACITY 128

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

static inline void outb(uint16_t port, uint8_t val) {
  __asm__ volatile("outb %0, %1" : : "a"(val), "Nd"(port) : "memory");
}

static inline uint8_t inb(uint16_t port) {
  uint8_t ret;
  __asm__ volatile("inb %1, %0" : "=a"(ret) : "Nd"(port) : "memory");
  return ret;
}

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
struct ExtKey {
  uint8_t code;
  const char *seq;
};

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
VGAConsole::VGAConsole()
    : Device(Device::TTY), rxQueue(QUEUE_CAPACITY),
      vga(reinterpret_cast<volatile unsigned short *>(0x800B8000)) {
  defaultColor = (COLOR8_LIGHT_GREY << 8) | (COLOR8_BLACK << 12);
  currenctColor = defaultColor;
  Reset();

  GlobalIrqLock dLock;
  IRQregisterIrq(dLock, 1, &VGAConsole::IRQKeyboardHandler, this);
  enableIrqIOAPIC(1, 33, APICGetID());
  setMaskIOAPIC(1, false);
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
    print(buf[i]);
  return size;
}
static const char *translateExtended(uint8_t scanCode) {
  for (const ExtKey &k : extKeys)
    if (k.code == scanCode)
      return k.seq;
  return nullptr;
}
static uint8_t altGrChar(uint8_t scanCode, bool shift) {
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
    print(*str++);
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

void VGAConsole::print(char s) {
  switch (s) {
  case '\n':
    newLine();
    break;
  case '\r':
    column = 0;
    break;
  case '\b':
    if (column == 0) {
      if (line == 0)
        break;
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
    vga[line * WIDTH + (column++)] = static_cast<uint8_t>(s) | currenctColor;
    break;
  }
}

void VGAConsole::scrollUp() {
  for (uint16_t y = 1; y < HEIGHT; y++) {
    for (uint16_t x = 0; x < WIDTH; x++) {
      vga[(y - 1) * WIDTH + x] = vga[y * WIDTH + x];
    }
  }

  for (uint16_t x = 0; x < WIDTH; x++) {
    vga[(HEIGHT - 1) * WIDTH + x] = ' ' | currenctColor;
  }
}

void VGAConsole::Reset() {
  line = 0;
  column = 0;
  for (uint16_t y = 0; y < HEIGHT; y++) {
    for (uint16_t x = 0; x < WIDTH; x++) {
      vga[y * WIDTH + x] = ' ' | defaultColor;
    }
  }
}

void VGAConsole::newLine() {
  if (line < HEIGHT - 1) {
    line++;
    column = 0;
  } else {
    scrollUp();
    column = 0;
  }
}
} // namespace miosix
