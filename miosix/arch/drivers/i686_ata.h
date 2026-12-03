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
namespace miosix {
#define ATA_OFF_DATA 0
#define ATA_OFF_ERROR 1
#define ATA_OFF_FEATURES 1
#define ATA_OFF_SECTORCOUNT 2
#define ATA_OFF_LBAlo 3
#define ATA_OFF_LBAmid 4
#define ATA_OFF_LBAhi 5
#define ATA_OFF_DRIVE 6
#define ATA_OFF_STATUS 7
#define ATA_OFF_COMMAND 7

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

#define ATA_SR_BSY 0x80
#define ATA_SR_DRDY 0x40
#define ATA_SR_DF 0x20
#define ATA_SR_DSC 0x10
#define ATA_SR_DRQ 0x08
#define ATA_SR_CORR 0x04
#define ATA_SR_IDX 0x02
#define ATA_SR_ERR 0x01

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

struct ataChannel {
  uint16_t base;
  uint16_t control;
  uint16_t bm; // bus master
  volatile bool done;
  volatile uint8_t irqStatus, bmStatus;
  Thread *waiter;
};
struct ataInfo {
  char model[41];
  uint32_t sectors28;
  bool lba48;
  bool dma;
};
struct prdEntry {
  uint32_t addr;
  uint16_t count;
  uint16_t flag;
};
enum ataCommandType : uint8_t {
  ATA_TYPE_NONE,
  ATA_TYPE_PIO_IN,
  ATA_TYPE_PIO_OUT,
  ATA_TYPE_DMA_IN,
  ATA_TYPE_DMA_OUT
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
static ataChannel ataPrimary = {0x1F0, 0x3F6, 0};
static ataChannel ataSecondary = {0x170, 0x376, 0};
void ataInit();
bool ataWritePio(ataChannel *channel, bool slave, uint32_t lba, uint8_t count,
                 const uint16_t *src);
bool ataReadPio(ataChannel *channel, bool slave, uint32_t lba, uint8_t count,
                uint16_t *out);
bool ataWriteDma(ataChannel *channel, bool slave, uint32_t lba, uint8_t count,
                 const uint8_t *src);
bool ataFlushCache(ataChannel *channel, bool slave);
bool ataReadDma(ataChannel *channel, bool slave, uint32_t lba, uint8_t count);
bool detect_ata(bool slave, struct ataChannel *channel, ataInfo *info);
} // namespace miosix
