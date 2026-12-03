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
#include "i686_ata.h"

#include "arch/cpu/i686/interfaces-impl/dma.h"
#include "arch/cpu/i686/interfaces-impl/interrupts.h"
#include "arch/cpu/i686/interfaces-impl/ioapic.h"
#include "arch/cpu/i686/interfaces-impl/lapic.h"
#include "arch/cpu/i686/interfaces-impl/pci.h"
#include "kernel/lock.h"
#include "kernel/logging.h"
#include "stdint.h"
#include <cstdint>
#include <pthread.h>

// #TODO: test against actual hardware to verify that it can function correctly
namespace miosix {

static uint16_t bmBase;
static dma_region_t prdBuf, dataBuf;

void ata_400ns_delay(ataChannel *channel) {
  for (int i = 0; i < 4; i++)
    inb(channel->control);
}
// Wait until not busy, return false if timeout
bool ataWaitBusy(ataChannel *channel) {
  for (uint32_t i = 0; i < 1000000; i++) {
    uint8_t s = inb(channel->control);
    if (!(s & ATA_SR_BSY))
      return true;
  }
  return false;
}
// Wait for DRQ aka when data is ready and return false if error or timeout
static bool ataWaitDRQ(ataChannel *channel) {
  ata_400ns_delay(channel);
  for (uint32_t i = 0; i < 1000000; i++) {
    uint8_t s = inb(channel->control);
    if (s & (ATA_SR_ERR | ATA_SR_DF))
      return false;
    if (!(s & ATA_SR_BSY) && (s & ATA_SR_DRQ))
      return true;
  }
  return false;
}
bool detect_ata(bool slave, struct ataChannel *channel, ataInfo *info) {
  outb(channel->control, 0x02);
  outb(channel->base + ATA_OFF_DRIVE, 0xA0 | (slave ? 0x10 : 0));
  ata_400ns_delay(channel); /* wait 400ns for drive select to work */

  outb(channel->base + ATA_OFF_SECTORCOUNT, 0);
  outb(channel->base + ATA_OFF_LBAlo, 0);
  outb(channel->base + ATA_OFF_LBAmid, 0);
  outb(channel->base + ATA_OFF_LBAhi, 0);
  outb(channel->base + ATA_OFF_COMMAND, ATA_CMD_IDENTIFY);
  ata_400ns_delay(channel);
  if (inb(channel->base + ATA_OFF_STATUS) == 0)
    return false;

  if (!ataWaitBusy(channel))
    return false;

  // Check if is ATA device or not
  if (inb(channel->base + ATA_OFF_LBAmid) != 0 ||
      inb(channel->base + ATA_OFF_LBAhi) != 0)
    return false;

  if (!ataWaitDRQ(channel))
    return false;
  uint16_t id[256];
  for (int i = 0; i < 256; i++) {
    id[i] = inw(channel->base + ATA_OFF_DATA);
  }
  // the model goes from word 27 to word 46
  for (int i = 0; i < 20; i++) {
    info->model[i * 2] = id[27 + i] >> 8;
    info->model[i * 2 + 1] = id[27 + i] & 0xFF;
  }
  info->model[40] = 0;
  for (int i = 39; i >= 0 && info->model[i] == ' '; i--) {
    info->model[i] = 0;
  }
  info->sectors28 = id[60] | ((uint32_t)id[61] << 16);
  info->lba48 = id[83] & (1 << 10);
  info->dma = id[49] & (1 << 8);
  return true;
}
// General function that execute a command that is passed, it can support
// read/write from PIO or DMA (irq) and lba24 and 48
bool ataExecCommand(ataChannel *channel, bool slave, ataCommand *cmd) {
  bool dma =
      cmd->command == ATA_TYPE_DMA_IN || cmd->command == ATA_TYPE_DMA_OUT;

  if (dma) {
    if (!channel->bm || cmd->bytes == 0 || cmd->bytes > 65536 ||
        (cmd->phys & 1) || (cmd->phys & 0xFFFF) + cmd->bytes > 0x10000)
      return false;
    channel->done = false;
    channel->waiter = nullptr;
    channel->bmStatus = 0;
    channel->irqStatus = 0;
    outb(channel->control, 0x00);
  }

  if (!cmd->lba48 && cmd->lba >= (1 << 28))
    return false;

  // For the direction we set the bit #3. if 1 we read, if 0 we write
  uint8_t dir = (cmd->command == ATA_TYPE_DMA_IN) ? BM_CMD_READ : 0;
  if (dma) {

    // Prepare a PRDT in system memory.
    prdEntry *prd = (prdEntry *)prdBuf.virt;
    prd->addr = cmd->phys;
    prd->count = (cmd->bytes == 65536) ? 0 : cmd->bytes;
    prd->flag = PRD_EOT;

    if (!ataWaitBusy(channel))
      return false;

    // Send the physical PRDT address to the Bus Master PRDT Register.
    outb(channel->bm + BM_CMD, 0);
    outl(channel->bm + BM_PRD, prdBuf.phys);
    // Bit 1 and 2 are write 1 to clear and bit 5 and 6 needs to be preserved
    outb(channel->bm + BM_STATUS,
         inb(channel->bm + BM_STATUS) | BM_ST_ERROR | BM_ST_IRQ);
    // Set the direction of the data transfer by setting the Read/Write bit in
    // the Bus Master Command Register.
    outb(channel->bm + BM_CMD, dir);
    // Clear the Error and Interrupt bit in the Bus Master Status Register.
  }

  // Select the drive.
  uint8_t dev = cmd->lba48
                    ? (0x40 | (slave ? 0x10 : 0))
                    : (0xE0 | (slave ? 0x10 : 0) | ((cmd->lba >> 24) & 0x0F));
  outb(channel->base + ATA_OFF_DRIVE, dev);
  ata_400ns_delay(channel);
  // Send the LBA and sector count to their respective ports.
  if (cmd->lba48) {
    outb(channel->base + ATA_OFF_SECTORCOUNT, cmd->count >> 8);
    outb(channel->base + ATA_OFF_LBAlo, (cmd->lba >> 24) & 0xFF);
    outb(channel->base + ATA_OFF_LBAmid, (cmd->lba >> 32) & 0xFF);
    outb(channel->base + ATA_OFF_LBAhi, (cmd->lba >> 40) & 0xFF);
  }
  outb(channel->base + ATA_OFF_FEATURES, cmd->features);
  outb(channel->base + ATA_OFF_SECTORCOUNT, cmd->count & 0xFF);
  outb(channel->base + ATA_OFF_LBAlo, cmd->lba & 0xFF);
  outb(channel->base + ATA_OFF_LBAmid, (cmd->lba >> 8) & 0xFF);
  outb(channel->base + ATA_OFF_LBAhi, (cmd->lba >> 16) & 0xFF);
  // Send the DMA transfer command to the ATA controller.
  outb(channel->base + ATA_OFF_COMMAND, cmd->opcode);

  ata_400ns_delay(channel);
  bool ok = false;
  switch (cmd->command) {
  case ATA_TYPE_NONE:
    ok = ataWaitBusy(channel);
    break;
  case ATA_TYPE_PIO_IN: {
    uint16_t *p = (uint16_t *)cmd->buf;
    ok = true;
    for (uint32_t s = 0; s < cmd->bytes / 512 && ok; s++) {
      ok = ataWaitBusy(channel);
      if (!ok)
        break;
      for (int i = 0; i < 256; i++)
        *p++ = inw(channel->base + ATA_OFF_DATA);
    }
    break;
  }
  case ATA_TYPE_PIO_OUT: {
    const uint16_t *p = (const uint16_t *)cmd->buf;
    ok = true;
    for (uint32_t s = 0; s < cmd->bytes / 512 && ok; s++) {
      ok = ataWaitBusy(channel);
      if (!ok)
        break;
      for (int i = 0; i < 256; i++)
        outw(channel->base + ATA_OFF_DATA, *p++);
    }
    if (ok)
      ok = ataWaitBusy(channel);
    break;
  }
  case ATA_TYPE_DMA_IN:
  case ATA_TYPE_DMA_OUT: {
    // #TODO: check if this way of handling the thread is the correct one
    // Set the Start/Stop bit on the Bus Master Command Register.
    bool timedOut = false;
    {
      GlobalIrqLock dLock;
      // Saving the thread so it can be waked from the irq
      channel->waiter = Thread::IRQgetCurrentThread();
      outb(channel->bm + BM_CMD, dir | BM_CMD_START);
      long long deadline = IRQgetTime() + 1000000000;
      // channel->done is set from the irq when waked
      while (!channel->done) {
        if (Thread::IRQglobalIrqUnlockAndTimedWait(dLock, deadline) ==
            TimedWaitResult::Timeout) {
          timedOut = !channel->done;
          break;
        }
      }
      channel->waiter = nullptr;
    }

    // When an interrupt arrives (after the transfer is complete), respond by
    // resetting the Start/Stop bit.
    outb(channel->bm + BM_CMD, 0);
    outb(channel->control, 0x02); // nIEN = 1
    // Various checks that confirms that the DMA transfer has been successful
    ok = !timedOut && (channel->bmStatus & BM_ST_IRQ) &&
         !(channel->bmStatus & BM_ST_ERROR) &&
         !(channel->bmStatus & BM_ST_ACTIVE) &&
         !(channel->irqStatus & (ATA_SR_ERR | ATA_SR_DF | ATA_SR_BSY));
    break;
  }
  }

  // Read the controller and drive status to determine if the transfer
  // completed successfully.
  cmd->status = inb(channel->control);
  cmd->error = inb(channel->base + ATA_OFF_ERROR);
  if (cmd->status & (ATA_SR_ERR | ATA_SR_DF))
    ok = false;

  return ok;
}
bool ataReadDma(ataChannel *channel, bool slave, uint32_t lba, uint8_t count) {
  if (count == 0 || count > 8)
    return false;
  ataCommand cmd = {};
  cmd.opcode = ATA_CMD_READ_DMA;
  cmd.command = ATA_TYPE_DMA_IN;
  cmd.count = count;
  cmd.lba = lba;
  cmd.phys = dataBuf.phys;
  cmd.bytes = count * 512;
  return ataExecCommand(channel, slave, &cmd);
}
bool ataFlushCache(ataChannel *channel, bool slave) {
  ataCommand cmd = {};
  cmd.opcode = ATA_CMD_CACHE_FLUSH;
  cmd.command = ATA_TYPE_NONE;
  return ataExecCommand(channel, slave, &cmd);
}
bool ataWriteDma(ataChannel *channel, bool slave, uint32_t lba, uint8_t count,
                 const uint8_t *src) {
  if (count == 0 || count > 8)
    return false;
  for (uint32_t i = 0; i < count * 512; i++) {
    ((uint8_t *)dataBuf.virt)[i] = src[i];
  }
  ataCommand cmd = {};
  cmd.opcode = ATA_CMD_WRITE_DMA;
  cmd.command = ATA_TYPE_DMA_OUT;
  cmd.count = count;
  cmd.lba = lba;
  cmd.phys = dataBuf.phys;
  cmd.bytes = count * 512;
  if (!ataExecCommand(channel, slave, &cmd))
    return false;
  return ataFlushCache(channel, slave);
}
bool ataReadPio(ataChannel *channel, bool slave, uint32_t lba, uint8_t count,
                uint16_t *out) {
  if (count == 0)
    return false;
  ataCommand cmd = {};
  cmd.opcode = ATA_CMD_READ_PIO;
  cmd.command = ATA_TYPE_PIO_IN;
  cmd.count = count;
  cmd.lba = lba;
  cmd.buf = out;
  cmd.bytes = count * 512;
  return ataExecCommand(channel, slave, &cmd);
}
bool ataWritePio(ataChannel *channel, bool slave, uint32_t lba, uint8_t count,
                 const uint16_t *src) {
  if (count == 0)
    return false;
  ataCommand cmd = {};
  cmd.opcode = ATA_CMD_WRITE_PIO;
  cmd.command = ATA_TYPE_PIO_OUT;
  cmd.count = count;
  cmd.lba = lba;
  cmd.buf = (void *)src;
  cmd.bytes = count * 512;
  if (!ataExecCommand(channel, slave, &cmd))
    return false;
  return ataFlushCache(channel, slave);
}
void ataIrq(ataChannel *channel) {
  FastGlobalLockFromIrq lock;
  channel->irqStatus = inb(channel->base + ATA_OFF_STATUS);
  if (channel->bm) {
    channel->bmStatus = inb(channel->bm + BM_STATUS);
    outb(channel->bm + BM_STATUS, channel->bmStatus | BM_ST_IRQ | BM_ST_ERROR);
  }
  channel->done = true;
  if (channel->waiter) {
    channel->waiter->IRQwakeup();
    channel->waiter = nullptr;
  }
}
void irqAtaPrimary(void *) { ataIrq(&ataPrimary); }
void irqAtaSecondary(void *) { ataIrq(&ataSecondary); }
bool ataDMAInit() {
  struct pci_device *d = pciFindClass(0x01, 0x01);
  if (!d)
    return false;

  pciEnableBusMaster(d);

  struct pci_bar bar;
  if (pciReadBar(d->bus, d->device, d->function, 4, &bar) != 0 || !bar.is_io)
    return false;
  bmBase = (uint16_t)bar.address;
  ataPrimary.bm = bmBase;
  ataSecondary.bm = bmBase + 8;

  // 1<<20 means basically no upper limit, as it would be 2^20*4kb frame = 4gb
  prdBuf = dma_alloc_coherent(4096, 4096, 1 << 20);
  dataBuf = dma_alloc_coherent(4096, 4096, 1 << 20);
  return true;
}
void ataInit() {
  ataInfo info;
  GlobalIrqLock lock;
  enableIrqIOAPIC(14, 0x2E, 0);
  enableIrqIOAPIC(15, 0x2F, 0);
  IRQregisterIrq(lock, 14, isrAtaPrimary, nullptr);
  IRQregisterIrq(lock, 15, isrAtaSecondary, nullptr);
}

} // namespace miosix
