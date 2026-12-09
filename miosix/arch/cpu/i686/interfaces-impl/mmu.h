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
#include "interfaces/arch_registers.h"
#include "stdint.h"

// MMU is always present on x86

namespace miosix {
/**
 * \internal
 * The kernel calls this function in boot.cpp to configure the MMU for
 * kernel-level W^X and cacheability (if caches are present).
 */
#define KBASE 0x80000000
#define PAGE_FLAG_PRESENT (1 << 0)
#define PAGE_FLAG_WRITE (1 << 1)
#define PAGE_FLAG_PS (1 << 7)
#define NUM_PAGE_FRAMES (1 << 20)
#define PAGE_SIZE 0x1000
#define NUM_PAGE_DIRS 512
#define KERNEL_MALLOC 0x81400000
#define KERNEL_HEAP_LIMIT 0xFE000000
#define REC_PAGEDIR ((uint32_t *)0xFFFFF000)
#define REC_PAGETABLE(i) ((uint32_t *)(0xFFC00000 + ((i) << 12)))
#define PAGE_FLAG_OWNER (1 << 9)
void IRQenableMPU();
void setMultibootInfoMMU(uint32_t addr);
bool map_page(uint32_t virtual_addr, uint32_t physical_addr, uint32_t flags);
uint32_t unmap_page(uint32_t virtual_addr);
uint32_t pmmAllocPageFrameContiguous(uint32_t count, uint32_t alignFrames,
                                     uint32_t maxFrameExclusive);
void pmmFreeContiguous(uint32_t phys, uint32_t count);
} // namespace miosix
