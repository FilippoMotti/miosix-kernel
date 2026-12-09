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

#include "filesystem/console/console_device.h"
#include "interfaces/arch_registers.h"
#include "kernel/queue.h"
#include "kernel/sync.h"
#include "stdint.h"
#include <cstdint>
#include <type_traits>

namespace miosix {
typedef struct {
  uint8_t *addr;
  uint32_t pitch, width, height;
  uint8_t bpp;
  uint8_t rpos, rsize, gpos, gsize, bpos, bsize;
} framebuffer_t;

struct ExtKey {
  uint8_t code;
  const char *seq;
};

/**
 * Output-only console on the VGA text mode buffer (80x25 at 0xB8000).
 * Meant for PCs without a usable UART. Input is not supported (no keyboard
 * driver yet): readBlock() blocks forever.
 * Classes of this type are reference counted, must be allocated on the heap
 * and managed through intrusive_ref_ptr<Device>
 */
class VGAConsole : public Device {
public:
  VGAConsole(uint32_t multiboot_addr);

  ssize_t readBlock(void *buffer, size_t size, off_t where);

  ssize_t writeBlock(const void *buffer, size_t size, off_t where);

  /**
   * Write a string without taking any lock. Used before the kernel is
   * started or for fatal errors.
   */
  void IRQwrite(const char *str);

  int ioctl(int cmd, void *arg);

private:
  void IRQKeyboardHandler() noexcept;
  void console_scroll(void);
  int videoSetup(uint32_t multiboot_addr);
  void console_putchar(char c);
  inline uint32_t fb_color(uint8_t r, uint8_t g, uint8_t b);
  inline void fb_putpixel(uint32_t x, uint32_t y, uint32_t color);
  void fb_fillrect32(uint32_t x, uint32_t y, uint32_t w, uint32_t h,
                     uint32_t color);
  void fb_fillrect24(uint32_t x, uint32_t y, uint32_t w, uint32_t h,
                     uint32_t color);
  void fb_fillrect16(uint32_t x, uint32_t y, uint32_t w, uint32_t h,
                     uint32_t color);
  void fb_draw_char32(uint32_t c, uint32_t px, uint32_t py, uint32_t fg,
                      uint32_t bg);
  void fb_draw_char24(uint32_t c, uint32_t px, uint32_t py, uint32_t fg,
                      uint32_t bg);
  void fb_draw_char16(uint32_t c, uint32_t px, uint32_t py, uint32_t fg,
                      uint32_t bg);
  void fb_clear();
  void console_newline();

  uint32_t row = 0, column = 0;
  uint32_t cursor_x, cursor_y;
  uint32_t fg_color, bg_color;
  KernelMutex mutex;

  KernelMutex txMutex; ///< Mutex locked during transmission
  KernelMutex rxMutex; ///< Mutex locked during reception
  /// Semaphore flagged when the hardware TX FIFO is ready to receive bytes
  Semaphore txLowWaterFlag;
  /// Software queue used for buffering bytes from the hardware RX FIFO
  DynUnsyncQueue<char> rxQueue;

  Thread *rxWaiting; ///< Thread waiting for rx, or 0
  bool capsOn = false;
  bool capsLock = false;
  bool extended = false;
  int pauseSkip = 0;
  bool lshift = false;
  bool rshift = false;
  bool ctrl = false;
  bool alt = false;
  bool altGr = false;
  framebuffer_t fb;
  uint8_t pixelwidth;
  int escState = 0;
};

} // namespace miosix
