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
#include "pci.h"
#include "stdint.h"
#include <cstdint>

namespace miosix {

// Array of all the pci devices that are connected
static struct pci_device pci_devices[PCI_MAX_DEVICES];
// Counter for actual number of pci devices found
static int pci_count = 0;

struct pci_device *pciFindClass(uint8_t class_code, uint8_t subclass) {
  for (int i = 0; i < pci_count; i++) {
    if (pci_devices[i].header.common.class_code == class_code &&
        pci_devices[i].header.common.subclass == subclass)
      return &pci_devices[i];
  }
  return nullptr;
}
struct pci_device *pciFind(uint16_t vendor, uint16_t device) {
  for (int i = 0; i < pci_count; i++) {
    if (pci_devices[i].header.common.vendor_id == vendor &&
        pci_devices[i].header.common.device_id) {
      return &pci_devices[i];
    }
  }
  return nullptr;
}

// Helper that calculate the address of the pci
static inline uint32_t pciAddr(uint8_t bus, uint8_t slot, uint8_t func,
                               uint8_t offset) {
  return ((uint32_t)bus << 16) | ((uint32_t)slot << 11) |
         ((uint32_t)func << 8) | (offset & 0xFC) | 0x80000000;
}
uint16_t pciConfigReadWord(uint8_t bus, uint8_t slot, uint8_t func,
                           uint8_t offset) {
  // Write out the address
  outl(CONFIG_ADDRESS, pciAddr(bus, slot, func, offset));

  // Read in the data
  // (offset & 2) * 8) = 0 will choose the first word of the 32-bit register
  return (uint16_t)((inl(CONFIG_DATA) >> ((offset & 2) * 8)) & 0xFFFF);
}
uint32_t pciConfigReadDword(uint8_t bus, uint8_t slot, uint8_t func,
                            uint8_t offset) {
  outl(CONFIG_ADDRESS, pciAddr(bus, slot, func, offset));
  return inl(CONFIG_DATA);
}
void pciConfigWriteDword(uint8_t bus, uint8_t slot, uint8_t func,
                         uint8_t offset, uint32_t value) {
  outl(CONFIG_ADDRESS, pciAddr(bus, slot, func, offset));
  outl(CONFIG_DATA, value);
}
// Helper that check if exists a pci device in that slot
static inline bool pciExists(uint8_t bus, uint8_t device, uint8_t function) {
  return (pciConfigReadDword(bus, device, function, 0) & 0xFFFF) != 0xFFFF;
}

// Read all the header of a device and save it into the header struct
void pciReadHeader(uint8_t bus, uint8_t device, uint8_t function,
                   union pci_header *header) {
  for (int i = 0; i < 16; i++)
    header->raw[i] = pciConfigReadDword(bus, device, function, i * 4);
}

uint16_t pciCheckVendor(uint8_t bus, uint8_t slot) {
  uint16_t vendor, device;
  /* Try and read the first configuration register. Since there are no
   * vendors that == 0xFFFF, it must be a non-existent device. */
  if ((vendor = pciConfigReadWord(bus, slot, 0, 0)) != 0xFFFF) {
    device = pciConfigReadWord(bus, slot, 0, 2);
  }
  return (vendor);
}

// check all devices on a bus
void checkBus(uint8_t bus) {
  uint8_t device;
  for (device = 0; device < 32; device++) {
    checkDevice(bus, device);
  }
}
// Saves a devices in the pci_devices struct
void checkFunction(uint8_t bus, uint8_t device, uint8_t function,
                   const pci_header *header) {
  if (pci_count < PCI_MAX_DEVICES) {
    pci_devices[pci_count++] =
        (struct pci_device){bus, device, function, *header};
  }

  if ((header->common.header_type & 0x7F) == 1) {
    checkBus(header->header1.secondary_bus);
  }
}
void checkAllBuses(void) {
  uint8_t function;
  uint8_t bus;

  // Temporary header to start reading
  union pci_header header;
  pciReadHeader(0, 0, 0, &header);
  if ((header.common.header_type & 0x80) == 0) {
    // Single PCI host controller
    checkBus(0);
  } else {
    // Multiple PCI host controllers
    for (function = 0; function < 8; function++) {
      if (!pciExists(0, 0, function))
        break;
      bus = function;
      checkBus(bus);
    }
  }
}
void checkDevice(uint8_t bus, uint8_t device) {
  if (!pciExists(bus, device, 0))
    return; // Device doesn't exist
  union pci_header header;
  pciReadHeader(bus, device, 0, &header);
  uint8_t multi = header.common.header_type & 0x80;
  checkFunction(bus, device, 0, &header);
  // Check if multi-function header
  if (multi) {
    for (uint8_t function = 1; function < 8; function++) {
      if (pciExists(bus, device, function)) {
        pciReadHeader(bus, device, function, &header);
        checkFunction(bus, device, function, &header);
      }
    }
  }
}
void pciEnableBusMaster(struct pci_device *device) {
  uint32_t value =
      pciConfigReadDword(device->bus, device->device, device->function, 0x04);
  value &= 0x0000FFFF; // don't touch status bit (W1C)
  value |= PCI_CMD_MASTER | PCI_CMD_IO | PCI_CMD_MEM;
  pciConfigWriteDword(device->bus, device->device, device->function, 0x04,
                      value);

  // Re-read to confirm that the values is being accepted
  value =
      pciConfigReadDword(device->bus, device->device, device->function, 0x04);
  if (!(value & PCI_CMD_MASTER)) {
    // TODO: Device has not accepted the bit.
  }

  // refresh snapshot lists.
  pciReadHeader(device->bus, device->device, device->function, &device->header);
}
int pciReadBar(uint8_t bus, uint8_t device, uint8_t function, int index,
               struct pci_bar *out) {
  uint8_t offset = 0x10 + index * 4;
  uint32_t bar = pciConfigReadDword(bus, device, function, offset);
  if (bar == 0)
    return -1;
  // #TODO: add retrieve size
  if (bar & 1) { // IO Space
    out->is_io = 1;
    out->address = bar & ~0b11;
  } else {
    out->is_io = 0;
    out->address = bar & 0xfffffff0;
  }
  return 0;
}

} // namespace miosix
