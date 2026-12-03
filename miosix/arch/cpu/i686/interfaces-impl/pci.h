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
#include "kernel/logging.h"
#include "stdint.h"
#include <cstddef>
#include <cstdint>

namespace miosix {

#define CONFIG_ADDRESS 0xCF8
#define CONFIG_DATA 0xCFC
#define PCI_CMD_IO (1 << 0)
#define PCI_CMD_MEM (1 << 1)
#define PCI_CMD_MASTER (1 << 2)
#define PCI_CMD_INIT_DISABLE (1 << 10)
#define PCI_MAX_DEVICES 64

/* Common Header Fields
 * ---------------------------------------------------------------------------
 * |Register |Offset |Bits 31-24 |Bits 23-16 |Bits 15-8      |Bits 7-0        |
 * |---------|-------|-----------------------|--------------------------------|
 * |0x0      |0x0    |Device ID              |Vendor ID                       |
 * |---------|-------|-----------------------|--------------------------------|
 * |0x1      |0x4    |Status                 |Command                         |
 * |---------|-------|-----------------------|--------------------------------|
 * |0x2      |0x8    |Class code |Subclass   |Prog IF        |Revision ID     |
 * |---------|-------|-----------|-----------|---------------|----------------|
 * |0x3      |0xC    |BIST       |Header type|Latency Timer  |Cache Line Size |
 * ----------------------------------------------------------------------------
 */
// NOTE: I prefer to have a struct, for better clarity instead of raw
// exadecimal, to represent sections, but here since it is not associated with
// an address, this struct needs to be refreshed every times the real value is
// modified.
struct pci_common {
  uint16_t vendor_id;
  uint16_t device_id;
  uint16_t command;
  uint16_t status;
  uint8_t revision_id;
  uint8_t prog_if;
  uint8_t subclass;
  uint8_t class_code;
  uint8_t cache_line_size;
  uint8_t latency_timer;
  uint8_t header_type;
  uint8_t bist;
} __attribute__((packed));

struct pci_header0 {
  struct pci_common common;
  uint32_t bar[6];
  uint32_t cardbus_cis;
  uint16_t subsystem_vendor_id;
  uint16_t subsystem_id;
  uint32_t rom_base_addr;
  uint8_t capabilities_ptr;
  uint8_t reserved[7];
  uint8_t interrupt_line;
  uint8_t interrupt_pin;
  uint8_t min_grant;
  uint8_t max_latency;
} __attribute__((packed));

struct pci_header1 { // PCI-to-PCI bridge
  struct pci_common common;
  uint32_t bar[2];
  uint8_t primary_bus;
  uint8_t secondary_bus;
  uint8_t subordinate_bus;
  uint8_t secondary_latency_timer;
  uint8_t io_base;
  uint8_t io_limit;
  uint16_t secondary_status;
  uint16_t memory_base;
  uint16_t memory_limit;
  uint16_t prefetchable_base;
  uint16_t prefetchable_limit;
  uint32_t prefetchable_base_upper;
  uint32_t prefetchable_limit_upper;
  uint16_t io_base_upper;
  uint16_t io_limit_upper;
  uint8_t capabilities_ptr;
  uint8_t reserved[3];
  uint32_t expansion_rom_base_addr;
  uint8_t interrupt_line;
  uint8_t interrupt_pin;
  uint16_t bridge_control;
} __attribute__((packed));

union pci_header {
  struct pci_common common;
  struct pci_header0 header0;
  struct pci_header1 header1;
  uint32_t raw[16]; // 64 byte
};

struct pci_bar {
  uint64_t address;
  size_t len;
  bool is_io;
};

struct pci_device {
  uint8_t bus, device, function;
  union pci_header header;
};

void checkAllBuses(void);
void checkDevice(uint8_t bus, uint8_t device);
struct pci_device *pciFind(uint16_t vendor, uint16_t device);
int pciReadBar(uint8_t bus, uint8_t device, uint8_t function, int index,
               struct pci_bar *out);
void pciEnableBusMaster(struct pci_device *device);
uint16_t pciConfigReadWord(uint8_t bus, uint8_t slot, uint8_t func,
                           uint8_t offset);
uint32_t pciConfigReadDword(uint8_t bus, uint8_t slot, uint8_t func,
                            uint8_t offset);
struct pci_device *pciFindClass(uint8_t class_code, uint8_t subclass);

// Helper functions for reading and writing in the bus
static inline void outl(uint16_t port, uint32_t val) {
  __asm__ volatile("outl %0, %1" : : "a"(val), "Nd"(port) : "memory");
}

static inline uint32_t inl(uint16_t port) {
  uint32_t ret;
  __asm__ volatile("inl %1, %0" : "=a"(ret) : "Nd"(port) : "memory");
  return ret;
}
static inline void outb(uint16_t port, uint8_t val) {
  __asm__ volatile("outb %0, %1" : : "a"(val), "Nd"(port) : "memory");
}

static inline uint8_t inb(uint16_t port) {
  uint8_t ret;
  __asm__ volatile("inb %1, %0" : "=a"(ret) : "Nd"(port) : "memory");
  return ret;
}

static inline void outw(uint16_t port, uint16_t val) {
  __asm__ volatile("outw %0, %1" : : "a"(val), "Nd"(port) : "memory");
}

static inline uint16_t inw(uint16_t port) {
  uint16_t ret;
  __asm__ volatile("inw %1, %0" : "=a"(ret) : "Nd"(port) : "memory");
  return ret;
}

} // namespace miosix
