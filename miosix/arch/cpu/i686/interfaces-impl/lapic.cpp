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
#include "lapic.h"
#include "hpet.h"
#include "kernel/timeconversion.h"
#include "mmu.h"
#include "vga.cpp"

namespace miosix {
#define IA32_APIC_BASE_MSR 0x1B
#define IA32_APIC_BASE_MSR_BSP 0x100 // Processor is a BSP
#define IA32_APIC_BASE_MSR_ENABLE 0x800
#define APIC_LVT_TIMER_MODE_PERIODIC 0x20000
#define APIC_LVT_INT_MASKED 0x10000

// Address of the LAPIC
static volatile localAPICStruct *lapic = nullptr;
uint32_t ticks_1ms;
static CoarseTimeConversion ctc;
int timer_vector;

// Functions for reading and writing to the msr
static inline uint64_t rdmsr(uint32_t msr) {
  uint32_t lo;
  uint32_t hi;

  asm volatile("rdmsr" : "=a"(lo), "=d"(hi) : "c"(msr));

  return ((uint64_t)hi << 32) | lo;
}

static inline void wrmsr(uint32_t msr, uint64_t value) {
  uint32_t lo = (uint32_t)value;
  uint32_t hi = (uint32_t)(value >> 32);

  asm volatile("wrmsr" : : "c"(msr), "a"(lo), "d"(hi) : "memory");
}

// Helper functions for pit and pic
static inline uint8_t inb(uint16_t port) {
  uint8_t ret;
  // w i used to indicate that we want 16 bit register, as the PIT is 16 bit. N
  // is forn number 0-255 and d is for dx register
  asm volatile("inb %w1, %0" : "=a"(ret) : "Nd"(port));
  return ret;
}
static inline void outb(uint16_t port, uint8_t val) {
  asm volatile("outb %b0, %w1" : : "a"(val), "Nd"(port));
}

static void PITPrepareSleep(uint32_t microseconds) {
  // since the PIT has a fixed frequency we can calculate the number of PIT
  // ticks we need to sleep
  uint32_t ticks = (microseconds * 1193) / 1000;

  // Set the Timer 2 on Mode 0 with interrupt on terminal count
  outb(0x43, 0xB0);
  // Send the number of ticks in to step since we can send 16 bits at time
  outb(0x42, ticks & 0xFF);
  outb(0x42, (ticks >> 8) & 0xFF);
}

static void PITPerformSleep() {
  // Read on PC speaker
  uint8_t port61 = inb(0x61);
  // initialize PIT Ch 2 in one-shot mode
  //  Turn off the speaker to not emit sound
  outb(0x61, (port61 & 0xFD) | 0x01);

  // wait for the countdown
  while ((inb(0x61) & 0x20) == 0) {
    // Busy wait
    asm volatile("pause");
  }

  // shtudown channel 2
  outb(0x61, port61 & 0xFC);
}

void setSchedulerInterruptPending() {
  // ICR low: idt number 48| fixed(000) | level assert (bit 14) |
  // (01<<18) (this because we want to send the interrupt to itself)
  lapic->icr_low.reg = (1 << 18) | (1 << 14) | 48;
  asm volatile("nop" ::: "memory");
}

void APICSendIPI(uint32_t apicId, uint32_t vector) {
  lapic->icr_high.reg = apicId << 24;
  lapic->icr_low.reg = (1 << 14) | vector;
}

void initLAPIC() {
  // Relocate pic to 0x20 and 0x28
  // set it up and then mask all
  // this is done for cases in which the pic emits a signal before being masked,
  // then when we enable interrupts the pic will have a spurious interrupt
  // causing an isr15
  outb(0x20, 0x11);
  outb(0xA0, 0x11); // starts the initialization sequence (in cascade mode)
  outb(0x21, 0x20);
  outb(0xA1, 0x28); // ICW2: Master (and slave) PIC vector offset
  outb(0x21, 0x04);
  outb(0xA1, 0x02); // ICW3: tell Master PIC that there is a slave PIC at IRQ2
  outb(0x21, 0x01); // ICW3: tell Slave PIC its cascade identity
  outb(0xA1, 0x01); // ICW4: have the PICs use 8086 mode (and not 8080 mode)
  outb(0x21, 0xFF);
  outb(0xA1, 0xFF); // Masked them

  // Activate APIC
  uint64_t apic_msr = rdmsr(IA32_APIC_BASE_MSR);
  apic_msr |= IA32_APIC_BASE_MSR_ENABLE;
  wrmsr(IA32_APIC_BASE_MSR, apic_msr);

  // Mapping the address of the apic, so it can be used
  map_page(apic_msr & 0xFFFFF000, apic_msr & 0xFFFFF000,
           PAGE_FLAG_WRITE | 0x10);
  // Get apic base address
  lapic = (localAPICStruct *)(apic_msr & 0xFFFFF000);
  // The Task Priority Register (TPR) is a 32-bit register used to control the
  // minimum priority an interrupt needs to have for it to be delivered. 0 is
  // lowest, 15 is highest and only higher AND NOT higher or equal is delivered
  lapic->tpr.reg = 0;
  //
  // Masked until set
  lapic->lvt_timer.reg = 0x10000;

  // Set the Spurious Interrupt Vector Register bit 8 to start receiving
  // interrupts
  lapic->sivr.reg = 0x100 | 0xFF;
  const char buf[] = "LAPIC done\r\n";
  for (size_t i = 0; i < 10; i++)
    print(buf[i]);
}

uint32_t APICGetID() { return lapic->id.reg; }

extern "C" {
void sendEOI() {
  // Write 0 in the EOI registers to let the APIC resume sending interrupts to
  // the processors
  lapic->eoi.reg = 0;
}
}
// NOTE: Actually not used, but left here if needed
void initLAPICTimerPIT(uint32_t timer_interrupt_vector) {

  if (!lapic)
    return;
  asm volatile("cli");
  // Tell APIC timer to use divider 16
  lapic->timer_divide.reg = 0x03;

  // Prepare the PIT to sleep for 10ms (10000µs)
  PITPrepareSleep(10000);
  //
  // Set APIC init counter to -1
  lapic->timer_initial.reg = 0xFFFFFFFF;
  //
  // Perform PIT-supported sleep
  PITPerformSleep();
  // Stop the APIC timer
  lapic->lvt_timer.reg = APIC_LVT_INT_MASKED;
  // Now we know how often the APIC timer has ticked in 10ms
  uint32_t ticksIn10ms = 0xFFFFFFFF - lapic->timer_current.reg;

  uint32_t ticks_1ms = ticksIn10ms / 10;

  // Start timer as periodic on requested vector, divider 16, with 1ms ticks
  lapic->lvt_timer.reg = timer_interrupt_vector | APIC_LVT_TIMER_MODE_PERIODIC;

  lapic->timer_divide.reg = 0x03;
  lapic->timer_initial.reg = ticks_1ms;

  timer_vector = timer_interrupt_vector;
}

void initLAPICTimerHPET(uint32_t timer_interrupt_vector) {
  if (!lapic)
    return;
  asm volatile("cli");

  // Tell APIC timer to use divider 16
  lapic->timer_divide.reg = 0x3;
  lapic->timer_initial.reg = 0xFFFFFFFF;
  // Read current hpet timer values, then wait for 10 ms
  unsigned long long t0 = HPETRead();
  // HPET uses femtoseconds, 10^15
  unsigned long long wait = 10000000000000ULL / HPETgetPeriod(); // 10 ms
  while (HPETRead() - t0 < wait) {
  }
  unsigned long long elapsedHpet = HPETRead() - t0;
  // it is still 10 ms, but in ns, but more precise than lapic timer
  unsigned long long elapsedNs = elapsedHpet * HPETgetPeriod() / 1000000ULL;
  // Now we know how often the APIC timer has ticked in 10ms
  uint32_t ticksIn10ms = 0xFFFFFFFF - lapic->timer_current.reg;
  uint32_t ticks_1ms = ticksIn10ms / 10;

  // Start timer as one-shot on requested vector, divider 16, with 1ms ticks
  lapic->lvt_timer.reg = timer_interrupt_vector;

  lapic->timer_initial.reg = ticks_1ms;
  // basically the frequency is calculated as number of ticks *10^9/10ms
  uint32_t hz = static_cast<uint32_t>(
      static_cast<unsigned long long>(ticksIn10ms) * 1000000000ULL / elapsedNs);
  ctc = CoarseTimeConversion(hz);
  timer_vector = timer_interrupt_vector;
}
void APICTimerSetPreemption(unsigned int ns) {
  unsigned int ticks = ctc.ns2tick(ns);
  if (ticks == 0)
    ticks = 1;
  lapic->lvt_timer.reg = timer_vector;
  lapic->timer_initial.reg = ticks;
}

} // namespace miosix
