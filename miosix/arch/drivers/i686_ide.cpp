#pragma once
#include "i686_ide.h"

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
#include <type_traits>

namespace miosix {

static uint16_t bmBase;
static dma_region_t prdBuf, dataBuf;
static ataChannel ataPrimary = {0x1F0, 0x3F6, 0};
static ataChannel ataSecondary = {0x170, 0x376, 0};

ataDevice ide_devices[4];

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
bool ataWaitDRQ(ataChannel *channel) {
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
  outb(channel->base + ATA_REG_HDDEVSEL, dev);
  ata_400ns_delay(channel);
  // Send the LBA and sector count to their respective ports.
  if (cmd->lba48) {
    outb(channel->base + ATA_REG_SECCOUNT0, cmd->count >> 8);
    outb(channel->base + ATA_REG_LBA0, (cmd->lba >> 24) & 0xFF);
    outb(channel->base + ATA_REG_LBA1, (cmd->lba >> 32) & 0xFF);
    outb(channel->base + ATA_REG_LBA2, (cmd->lba >> 40) & 0xFF);
  }
  outb(channel->base + ATA_REG_FEATURES, cmd->features);
  outb(channel->base + ATA_REG_SECCOUNT0, cmd->count & 0xFF);
  outb(channel->base + ATA_REG_LBA0, cmd->lba & 0xFF);
  outb(channel->base + ATA_REG_LBA1, (cmd->lba >> 8) & 0xFF);
  outb(channel->base + ATA_REG_LBA2, (cmd->lba >> 16) & 0xFF);
  // Send the DMA transfer command to the ATA controller.
  outb(channel->base + ATA_REG_COMMAND, cmd->opcode);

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
        *p++ = inw(channel->base + ATA_REG_DATA);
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
        outw(channel->base + ATA_REG_DATA, *p++);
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
  cmd->error = inb(channel->base + ATA_REG_ERROR);
  if (cmd->status & (ATA_SR_ERR | ATA_SR_DF))
    ok = false;

  return ok;
}

bool ataDeviceAccess(ataDevice *device, bool write, uint64_t lba,
                     uint32_t count, void *buf) {
  ataChannel *channel = device->Channel;
  bool slave = device->Drive;
  bool isLBA48 = device->CommandSets & (1 << 26);
  // (I) See if drive supports DMA or not;
  bool dma = (device->Capabilities & 0x100) && channel->bm && dataBuf.virt &&
             prdBuf.virt;
  // dma has 4kb chuck
  uint32_t maxChunk = dma ? 8 : 256;
  uint8_t *pointer = (uint8_t *)buf;

  // We may need to write the sectors in multiple calls
  while (count > 0) {
    uint32_t n = count > maxChunk ? maxChunk : count;
    bool lba48 = lba + n > (1 << 28);
    if (lba48 & !isLBA48)
      return false;
    ataCommand cmd = {};
    cmd.lba48 = lba48;
    cmd.lba = lba;
    cmd.count = n;
    cmd.bytes = n * 512;
    if (dma) {
      cmd.command = write ? ATA_TYPE_DMA_OUT : ATA_TYPE_DMA_IN;
      cmd.opcode = write ? (lba48 ? ATA_CMD_WRITE_DMA_EXT : ATA_CMD_WRITE_DMA)
                         : (lba48 ? ATA_CMD_READ_DMA_EXT : ATA_CMD_READ_DMA);
      cmd.phys = dataBuf.phys;
      if (write)
        for (uint32_t i = 0; i < cmd.bytes; i++)
          ((uint8_t *)dataBuf.virt)[i] = pointer[i];
    } else {
      cmd.command = write ? ATA_TYPE_PIO_OUT : ATA_TYPE_PIO_IN;
      cmd.opcode = write ? (lba48 ? ATA_CMD_WRITE_PIO_EXT : ATA_CMD_WRITE_PIO)
                         : (lba48 ? ATA_CMD_READ_PIO_EXT : ATA_CMD_READ_PIO);
      cmd.buf = pointer;
    }

    if (!ataExecCommand(channel, slave, &cmd))
      return false;
    if (dma && !write) {
      for (uint32_t i = 0; i < cmd.bytes; i++) {
        pointer[i] = ((uint8_t *)dataBuf.virt)[i];
      }
    }
    pointer += cmd.bytes;
    lba += n;
    count -= n;
  }
  return write ? ataFlushCache(channel, slave) : true;
}
bool ataAtapiPacket(ataDevice *device, const uint8_t *packet, uint16_t *out,
                    uint32_t words) {
  // (II): Select the Drive:
  // ------------------------------------------------------------------
  ataChannel *channel = device->Channel;
  outb(channel->control, 0x02); // polling
  outb(channel->base + ATA_REG_HDDEVSEL, device->Drive ? 0x10 : 0x00);
  // (III): Delay 400 nanoseconds for select to complete:
  // ------------------------------------------------------------------
  ata_400ns_delay(channel);
  if (!ataWaitBusy(channel))
    return false;
  // (IV): Inform the Controller that we use PIO mode:
  // ------------------------------------------------------------------
  outb(channel->base + ATA_REG_FEATURES,
       0); // PIO
           // (V): Tell the Controller the size of buffer:
  // ------------------------------------------------------------------
  outb(channel->base + ATA_REG_LBA1, 2048 & 0xFF);
  outb(channel->base + ATA_REG_LBA2, 2048 >> 8);
  // (VI): Send the Packet Command:
  // ------------------------------------------------------------------
  outb(channel->base + ATA_REG_COMMAND, ATA_CMD_PACKET);
  if (!ataWaitDRQ(channel))
    return false;
  // (VIII): Sending the packet data:
  // ------------------------------------------------------------------
  for (int i = 0; i < 6; i++)
    outw(channel->base + ATA_REG_DATA,
         packet[2 * i] | (packet[2 * i + 1] << 8));

  // (IX): Receiving Data:
  // ------------------------------------------------------------------
  if (out) {
    if (!ataWaitDRQ(channel))
      return false;
    for (uint32_t word = 0; word < words; word++)
      out[word] = inw(channel->base + ATA_REG_DATA);
  }
  ata_400ns_delay(channel);
  // (X): Waiting for BSY & DRQ to clear:
  // ------------------------------------------------------------------
  if (!ataWaitBusy(channel))
    return false;
  return !(inb(channel->control) & (ATA_SR_ERR | ATA_SR_DF));
}

bool ide_read_sectors(unsigned char drive, unsigned char numsects,
                      unsigned int lba, void *buf) {
  // 1: Check if the drive presents:
  // ==================================
  if (drive > 3 || ide_devices[drive].Reserved == 0)
    return false; // Drive Not Found!

  // 2: Check if inputs are valid:
  // ==================================
  ataDevice *device = &ide_devices[drive];
  if (device->Type == IDE_ATA) {
    if (lba + numsects > device->Size)
      return false; // Seeking to invalid position.

    // 3: Read in PIO Mode through Polling & IRQs:
    // ============================================
    return ataDeviceAccess(device, false, lba, numsects, buf);
  }
  for (unsigned int i = 0; i < numsects; i++) {
    if (!ataAtapiRead(device, lba + i, (uint8_t *)buf + i * 2048))
      return false;
  }
  return true;
}

bool ide_write_sectors(unsigned char drive, unsigned char numsects,
                       unsigned int lba, const void *buf) {
  // 1: Check if the drive presents:
  // ==================================
  if (drive > 3 || ide_devices[drive].Reserved == 0)
    return false; // Drive Not Found!

  // 2: Check if inputs are valid:
  // ==================================
  ataDevice *device = &ide_devices[drive];
  // ATAPI is write-protected
  if (device->Type != IDE_ATA || lba + numsects > device->Size) {
    return false; // Seeking to invalid position or not ATA
  }
  // 3: Read in PIO Mode through Polling & IRQs:
  // ============================================
  return ataDeviceAccess(device, true, lba, numsects, (void *)buf);
}
bool ide_atapi_eject(unsigned char drive) {
  // 1-2: Check if the drive presents or isn't ATAPI:
  // ==================================
  if (drive > 3 || ide_devices[drive].Reserved == 0 ||
      ide_devices[drive].Type != IDE_ATAPI)
    return false; // Drive Not Found!
  // 3: Eject ATAPI Driver:
  // ============================================
  else {
    // (I): Setup SCSI Packet:
    // ------------------------------------------------------------------
    uint8_t atapi_packet[12] = {};
    atapi_packet[0] = ATAPI_CMD_EJECT;
    atapi_packet[4] = 0x02;
    return ataAtapiPacket(&ide_devices[drive], atapi_packet, nullptr, 0);
  }
}

bool ataIdentify(struct ataChannel *channel, bool slave, ataDevice *device) {
  // 2- Disable IRQs:
  outb(channel->control, 0x02);
  // (I) Select Drive:
  outb(channel->base + ATA_REG_HDDEVSEL, 0xA0 | (slave ? 0x10 : 0));
  ata_400ns_delay(channel); /* wait 400ns for drive select to work */

  outb(channel->base + ATA_REG_SECCOUNT0, 0);
  outb(channel->base + ATA_REG_LBA0, 0);
  outb(channel->base + ATA_REG_LBA1, 0);
  outb(channel->base + ATA_REG_LBA3, 0);
  // (II) Send ATA Identify Command:
  outb(channel->base + ATA_REG_COMMAND, ATA_CMD_IDENTIFY);
  ata_400ns_delay(channel);
  // (III) Polling:
  if (inb(channel->base + ATA_REG_STATUS) == 0)
    return false;

  if (!ataWaitBusy(channel))
    return false;

  // (IV) Probe for ATAPI Devices:
  uint8_t cl = inb(channel->base + ATA_REG_LBA1);
  uint8_t ch = inb(channel->base + ATA_REG_LBA2);
  unsigned short type;
  if (cl == 0 && ch == 0) {
    type = IDE_ATA;
  } else if ((cl == 0x14 && ch == 0xEB) || (cl == 0x69 && ch == 0x96)) {
    type = IDE_ATAPI;
    outb(channel->base + ATA_REG_COMMAND, ATA_CMD_IDENTIFY_PACKET);
  } else {
    return false; // Not ATA or ATAPI;
  }

  if (!ataWaitDRQ(channel))
    return false;
  // (V) Read Identification Space of the Device:
  uint16_t id[256];
  for (int i = 0; i < 256; i++) {
    id[i] = inw(channel->base + ATA_REG_DATA);
  }
  // (VI) Read Device Parameters:
  device->Reserved = 1;
  device->Channel = channel;
  device->Drive = slave ? 1 : 0;
  device->Type = type;
  device->Signature = id[ATA_IDENT_DEVICETYPE];
  device->Capabilities = id[ATA_IDENT_CAPABILITIES];
  device->CommandSets = id[ATA_IDENT_COMMANDSETS] |
                        ((uint32_t)id[ATA_IDENT_COMMANDSETS + 1] << 16);

  // (VII) Get Size:
  if (type == IDE_ATAPI) {
    device->Size = 0; // ATAPI does not have dimension here
  } else if (device->CommandSets & (1 << 26)) {
    // Device uses 48-Bit Addressing:
    device->Size = id[ATA_IDENT_MAX_LBA_EXT] |
                   ((uint32_t)id[ATA_IDENT_MAX_LBA_EXT + 1] << 16);
  } else {
    // Device uses CHS or 28-bit Addressing:
    device->Size =
        id[ATA_IDENT_MAX_LBA] | ((uint32_t)id[ATA_IDENT_MAX_LBA + 1] << 16);
  }

  // (VIII) String indicates model of device (like Western Digital HDD and SONY
  // DVD-RW...):
  for (int i = 0; i < 20; i++) {
    device->Model[i * 2] = id[ATA_IDENT_MODEL + i] >> 8;
    device->Model[i * 2 + 1] = id[ATA_IDENT_MODEL + i] & 0xFF;
  }
  device->Model[40] = 0;
  for (int i = 39; i >= 0 && device->Model[i] == ' '; i--) {
    device->Model[i] = 0;
  }
  return true;
}

bool ataAtapiRead(ataDevice *device, uint32_t lba, void *buf) {
  uint8_t packet[12] = {};
  packet[0] = ATAPI_CMD_READ;
  packet[2] = (lba >> 24) & 0xFF;
  packet[3] = (lba >> 16) & 0xFF;
  packet[4] = (lba >> 8) & 0xFF;
  packet[5] = lba & 0xFF;
  packet[9] = 1; // Every sector is 2048 byte
  return ataAtapiPacket(device, packet, (uint16_t *)buf, 1024);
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
  channel->irqStatus = inb(channel->base + ATA_REG_STATUS);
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
bool ata_DMAInit() {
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

  // Setting up IRQs for dma
  {
    GlobalIrqLock lock;
    enableIrqIOAPIC(14, 0x2E, 0);
    enableIrqIOAPIC(15, 0x2F, 0);
    IRQregisterIrq(lock, 14, irqAtaPrimary, nullptr);
    IRQregisterIrq(lock, 15, irqAtaSecondary, nullptr);
  }

  // 1<<20 means basically no upper limit, as it would be 2^20*4kb frame = 4gb
  prdBuf = dma_alloc_coherent(4096, 4096, 1 << 20);
  dataBuf = dma_alloc_coherent(4096, 4096, 1 << 20);
  return true;
}

// #NOTE: this doesn't automatically prepare dma
// you have to call ataDMAInit(), then dma is usable
void ide_Init() {
  ataChannel *channels[2] = {&ataPrimary, &ataSecondary};
  // 1- Detect ATA-ATAPI Devices:
  for (int ch = 0; ch < 2; ch++) {
    for (int dev = 0; dev < 2; dev++) {
      ataDevice *device = &ide_devices[ch * 2 + dev];
      device->Reserved = 0; // Assuming that no drive here.
      ataIdentify(channels[ch], dev, device);
    }
  }
}

} // namespace miosix
