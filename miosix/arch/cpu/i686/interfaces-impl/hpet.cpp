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

#include "hpet.h"
#include "mmu.h"
#include <cstdint>

namespace miosix {
static constexpr uintptr_t HPET_BASE = 0xFED00000;
static volatile HPETEntryStruct *hpet;
static unsigned int periodFs;

// since we can read 32 bit at time, as suggested in the intel hpet
// documentation, we read first the high 32 bits, then the low 32 bits, then the
// high 32 bits again. If the high 32 bits have not changed between the two
// reads, then a rollover has not happened and the low 32 bits are valid. If the
// high 32 bits have changed between reads, then the multiple reads are repeated
// until a valid read is performed.
unsigned long long HPETRead() {
  uint32_t hi, lo, hi2;
  do {
    hi = hpet->counter.hi;
    lo = hpet->counter.lo;
    hi2 = hpet->counter.hi;
  } while (hi != hi2);
  unsigned long long res = (static_cast<unsigned long long>(hi) << 32) | lo;
  return res;
}

unsigned int HPETgetPeriod() { return periodFs; }

bool HPETArmComparator(unsigned long long target, int number) {
  hpet->timer[number].comparator.hi = static_cast<uint32_t>(target >> 32);
  hpet->timer[number].comparator.lo = static_cast<uint32_t>(target);
  if (target <= HPETRead())
    return false;
  return true;
}

int HPETChoosePin(int number) {
  // first determine allowed IO APIC routing
  uint32_t allowed_routes = hpet->timer[number].config.hi;
  for (int used_route = 3; used_route < 16; used_route++)
    if ((allowed_routes & 1) == 0) {
      allowed_routes >>= 1;
      return used_route;
    }
  return -1; // no usable pin
}

void HPETStop() { hpet->config.lo = 0; }

void HPETStart() { hpet->config.lo = 1; }

void HPETSetTimer(long long time) {
  hpet->counter.hi = time >> 32;
  hpet->counter.lo = time;
}

void HPETEnableComparator(int number, int pin) {
  // set route and enable interrupts
  hpet->timer[number].config.lo = (static_cast<uint32_t>(pin) << 9) | (1 << 2);
}
void setupHPET() {

  // #TODO: read real address from ACPI, since it isn't always the default
  // Mapping the address
  map_page(HPET_BASE, HPET_BASE, PAGE_FLAG_WRITE | 0x10);

  hpet = (HPETEntryStruct *)HPET_BASE;
  periodFs = hpet->capabilities.hi;

  hpet->config.lo = 0; // Stop and zeroed the counter
  hpet->counter.lo = 0;
  hpet->counter.hi = 0;

  hpet->config.lo = 1; // start the counter
}
} // namespace miosix
