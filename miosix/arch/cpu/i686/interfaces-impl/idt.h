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
#include "stdint.h"
namespace miosix {

// DO NOT modify this order, as this mimic the actual order of the entry
//--------------------------------------------------------------|
//|63                       48|47|46 45|44|43     40|39       32|
//|---------------------------|--|-----|--|---------|-----------|
//|Offset                     |P |DPL  |0 |Gate Type|Reserved   |
//|                           |  |     |  |         |           |
//|31                       16|  |1   0|  |3       0|           |
//|-------------------------------------------------------------|
//|31                       16|15                              0|
//|---------------------------|---------------------------------|
//|Segment Selector           |Offset                           |
//|                           |                                 |
//|15                        0|15                              0|
//---------------------------------------------------------------
//
struct IDTEntryStruct {
  volatile uint16_t offset_low;
  volatile uint16_t selector; // code segment selector
  volatile uint8_t zero;
  volatile uint8_t flags; // gate type, dpl, and p fields
  volatile uint16_t offset_high;
} __attribute__((packed));

struct IDTPointerStruct {
  volatile uint16_t limit;
  volatile uint32_t base;
} __attribute__((packed));

typedef enum {
  IDT_FLAG_GATE_TASK = 0x5,
  IDT_FLAG_GATE_16BIT_INT = 0x6,
  IDT_FLAG_GATE_16BIT_TRAP = 0x7,
  IDT_FLAG_GATE_32BIT_INT = 0xE,
  IDT_FLAG_GATE_32BIT_TRAP = 0xF,

  IDT_FLAG_RING0 = (0 << 5),
  IDT_FLAG_RING1 = (1 << 5),
  IDT_FLAG_RING2 = (2 << 5),
  IDT_FLAG_RING3 = (3 << 5),

  IDT_FLAG_PRESENT = 0x80,
} IDT_FLAGS;

struct InterruptRegisters {
  volatile uint32_t cr2;
  volatile uint32_t ds;
  volatile uint32_t edi, esi, ebp, esp, ebx, edx, ecx, eax;
  volatile uint32_t int_no, err_code;
  volatile uint32_t eip, csm, eflags, useresp, ss;
};

void initIDT();
void setIDTGate(uint8_t num, uint32_t offset, uint16_t selector, uint8_t flags);

extern "C" {

void loadIDT(uint32_t);

void isrHandler(struct InterruptRegisters *regs);

void isr0();
void isr1();
void isr2();
void isr3();
void isr4();
void isr5();
void isr6();
void isr7();
void isr8();
void isr9();
void isr10();
void isr11();
void isr12();
void isr13();
void isr14();
void isr15();
void isr16();
void isr17();
void isr18();
void isr19();
void isr20();
void isr21();
void isr22();
void isr23();
void isr24();
void isr25();
void isr26();
void isr27();
void isr28();
void isr29();
void isr30();
void isr31();

void irq0();
void irq1();
void irq2();
void irq3();
void irq4();
void irq5();
void irq6();
void irq7();
void irq8();
void irq9();
void irq10();
void irq11();
void irq12();
void irq13();
void irq13();
void irq14();
void irq15();
void irq17();
void irq21();
void irq22();
void irq23();
void irq24();
void irq28();
void irq29();
void irq30();

void isr_spurious_master();
void isr_spurious_slave();
}
} // namespace miosix
