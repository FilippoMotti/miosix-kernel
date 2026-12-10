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
#include "kernel/thread.h"
#include "stdint.h"
#include <cstdint>
namespace miosix {
#define ATA_REG_DATA 0x00
#define ATA_REG_ERROR 0x01
#define ATA_REG_FEATURES 0x01
#define ATA_REG_SECCOUNT0 0x02
#define ATA_REG_LBA0 0x03
#define ATA_REG_LBA1 0x04
#define ATA_REG_LBA2 0x05
#define ATA_REG_HDDEVSEL 0x06
#define ATA_REG_COMMAND 0x07
#define ATA_REG_STATUS 0x07
#define ATA_REG_SECCOUNT1 0x08
#define ATA_REG_LBA3 0x09
#define ATA_REG_LBA4 0x0A
#define ATA_REG_LBA5 0x0B
#define ATA_REG_CONTROL 0x0C
#define ATA_REG_ALTSTATUS 0x0C
#define ATA_REG_DEVADDRESS 0x0D

#define ATA_CMD_READ_PIO 0x20
#define ATA_CMD_READ_PIO_EXT 0x24
#define ATA_CMD_READ_DMA 0xC8
#define ATA_CMD_READ_DMA_EXT 0x25
#define ATA_CMD_WRITE_PIO 0x30
#define ATA_CMD_WRITE_PIO_EXT 0x34
#define ATA_CMD_WRITE_DMA 0xCA
#define ATA_CMD_WRITE_DMA_EXT 0x35
#define ATA_CMD_CACHE_FLUSH 0xE7
#define ATA_CMD_CACHE_FLUSH_EXT 0xEA
#define ATA_CMD_PACKET 0xA0
#define ATA_CMD_IDENTIFY_PACKET 0xA1
#define ATA_CMD_IDENTIFY 0xEC

#define ATA_SR_BSY 0x80  // Busy
#define ATA_SR_DRDY 0x40 // Drive ready
#define ATA_SR_DF 0x20   // Drive write fault
#define ATA_SR_DSC 0x10  // Drive seek complete
#define ATA_SR_DRQ 0x08  // Data request ready
#define ATA_SR_CORR 0x04 // Corrected data
#define ATA_SR_IDX 0x02  // Index
#define ATA_SR_ERR 0x01  // Error

#define ATA_ER_BBK 0x80   // Bad block
#define ATA_ER_UNC 0x40   // Uncorrectable data
#define ATA_ER_MC 0x20    // Media changed
#define ATA_ER_IDNF 0x10  // ID mark not found
#define ATA_ER_MCR 0x08   // Media change request
#define ATA_ER_ABRT 0x04  // Command aborted
#define ATA_ER_TK0NF 0x02 // Track 0 not found
#define ATA_ER_AMNF 0x01  // No address mark

#define ATAPI_CMD_READ 0xA8
#define ATAPI_CMD_EJECT 0x1B

#define ATA_IDENT_DEVICETYPE 0
#define ATA_IDENT_CYLINDERS 1
#define ATA_IDENT_HEADS 3
#define ATA_IDENT_SECTORS 6
#define ATA_IDENT_SERIAL 10
#define ATA_IDENT_MODEL 27
#define ATA_IDENT_CAPABILITIES 49
#define ATA_IDENT_FIELDVALID 53
#define ATA_IDENT_MAX_LBA 60
#define ATA_IDENT_COMMANDSETS 82
#define ATA_IDENT_MAX_LBA_EXT 100

#define IDE_ATA 0x00
#define IDE_ATAPI 0x01

#define ATA_MASTER 0x00
#define ATA_SLAVE 0x01

// Channels:
#define ATA_PRIMARY 0x00
#define ATA_SECONDARY 0x01

// Directions:
#define ATA_READ 0x00
#define ATA_WRITE 0x01

#define PRD_EOT 0x8000
#define BM_CMD 0
#define BM_STATUS 2
#define BM_PRD 4
#define BM_CMD_START 0x01
#define BM_CMD_READ 0x08
#define BM_ST_ACTIVE 0x01
#define BM_ST_ERROR 0x02
#define BM_ST_IRQ 0x04
#define ATA_CMD_READ_DMA 0xC8

enum ataCommandType : uint8_t {
  ATA_TYPE_NONE,
  ATA_TYPE_PIO_IN,
  ATA_TYPE_PIO_OUT,
  ATA_TYPE_DMA_IN,
  ATA_TYPE_DMA_OUT
};
struct ataChannel {
  uint16_t base;    // I/O Base.
  uint16_t control; // Control Base
  uint16_t bm;      // Bus Master IDE
  volatile bool done;
  volatile uint8_t irqStatus, bmStatus;
  Thread *waiter;
  uint8_t nIEN; // nIEN (No Interrupt);
};
struct ataDevice {
  unsigned char Reserved;      // 0 (Empty) or 1 (This Drive really exists).
  ataChannel *Channel;         // Pointer to the channel
  unsigned char Drive;         // 0 (Master Drive) or 1 (Slave Drive).
  unsigned short Type;         // 0: ATA, 1:ATAPI.
  unsigned short Signature;    // Drive Signature
  unsigned short Capabilities; // Features.
  unsigned int CommandSets;    // Command Sets Supported.
  unsigned int Size;           // Size in Sectors.
  unsigned char Model[41];     // Model in string.
};
struct prdEntry {
  uint32_t addr;
  uint16_t count;
  uint16_t flag;
};
struct ataCommand {
  uint8_t opcode;
  ataCommandType command;
  bool lba48;
  uint8_t features;
  uint16_t count;
  uint64_t lba;
  void *buf;
  uint32_t phys;
  uint32_t bytes;
  uint8_t status;
  uint8_t error;
};
void ide_Init();
// Generic functions that already decides which driver (ata/atapi), size and
// pio/dma
bool ide_read_sectors(unsigned char drive, unsigned char numsects,
                      unsigned int lba, void *buf);
bool ide_write_sectors(unsigned char drive, unsigned char numsects,
                       unsigned int lba, const void *buf);
bool ide_atapi_eject(unsigned char drive);

// Specific functions for ata test
bool ataAtapiRead(ataDevice *device, uint32_t lba, void *buf);
bool ataReadDma(ataChannel *channel, bool slave, uint32_t lba, uint8_t count);
bool ataFlushCache(ataChannel *channel, bool slave);
bool ataWriteDma(ataChannel *channel, bool slave, uint32_t lba, uint8_t count,
                 const uint8_t *src);
bool ataReadPio(ataChannel *channel, bool slave, uint32_t lba, uint8_t count,
                uint16_t *out);
bool ataWritePio(ataChannel *channel, bool slave, uint32_t lba, uint8_t count,
                 const uint16_t *src);
bool ata_DMAInit();
} // namespace miosix
