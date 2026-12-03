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

#include "dma.h"
#include "cache.h"
#include "mmu.h"
#include <cstddef>
#include <cstdint>
#include <string.h>

#define DMA_VIRT_BASE 0xFE000000
#define DMA_VIRT_END 0xFE800000
static uint32_t next_dma_virt = DMA_VIRT_BASE;

namespace miosix {

// Allocate contiguous memory for DMA
dma_region_t dma_alloc_coherent(uint32_t size, uint32_t numBytes,
                                uint32_t maxFrameExclusive) {
  dma_region_t reg = {0};
  if (size == 0)
    return reg;

  uint32_t numPages = (size + PAGE_SIZE - 1) / PAGE_SIZE;
  uint32_t numFrames = numBytes <= PAGE_SIZE ? 1 : numBytes / PAGE_SIZE;

  // Request contiguous physical pages
  uintptr_t phys =
      pmmAllocPageFrameContiguous(numPages, numFrames, maxFrameExclusive);
  if (!phys)
    return reg;

  // Mapping contiguous virtual address to physical address
  uint32_t virt = next_dma_virt;
  // this cycle both map the page and track the pages mapped, so it one of the
  // map return an error, it can unmap the mapped pages as soon as it can
  for (uint32_t i = 0; i < numPages; i++) {
    if (!map_page(virt + i * PAGE_SIZE, phys + i * PAGE_SIZE,
                  PAGE_FLAG_WRITE | PAGE_FLAG_PRESENT)) {
      while (i--) // If error, unmap the mapped pages and free them
        unmap_page(virt + i * PAGE_SIZE);
      pmmFreeContiguous(phys, numPages);
      return reg;
    }
  }
  // Tracking for the next dma pages request
  next_dma_virt += numPages * PAGE_SIZE;

  memset((void *)virt, 0, numPages * PAGE_SIZE);

  reg.virt = (void *)virt;
  reg.phys = phys;
  reg.size = numPages * PAGE_SIZE;
  return reg;
}

// free allocated memory for dma
void dma_free_coherent(dma_region_t region) {
  if (!region.virt || !region.phys)
    return;
  uint32_t virt_base = (uint32_t)region.virt;
  size_t num_pages = region.size / PAGE_SIZE;
  for (size_t i = 0; i < num_pages; i++) {
    unmap_page(virt_base + (i * PAGE_SIZE));
  }
  pmmFreeContiguous(region.phys, num_pages);
}

} // namespace miosix
