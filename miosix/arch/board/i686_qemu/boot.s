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
 *   by the GNU General Public License. However the suorce code for this   *
 *   file must still be made available in accordance with the GNU General  *
 *   Public License. This exception does not invalidate any other reasons  *
 *   why a work based on this file might be covered by the GNU General     *
 *   Public License.                                                       *
 *                                                                         *
 *   You should have received a copy of the GNU General Public License     *
 *   along with this program; if not, see <http://www.gnu.org/licenses/>   *
 ***************************************************************************/

# Bootstrap file to start evertything

.set MAGIC,    0xE85250D6       /* 'magic number' lets bootloader find the header */
.set CHECKSUM, -(MAGIC+ 0 + (header_end - header_start)) /* checksum of above, to prove we are multiboot */

.set KERNEL_VIRTUAL_BASE, 0x80000000
.set KERNEL_PAGE_NUMBER,  (KERNEL_VIRTUAL_BASE >> 22) # 512


/*
Declare a multiboot header that marks the program as a kernel. These are magic
values that are documented in the multiboot standard. The bootloader will
search for this signature in the first 8 KiB of the kernel file, aligned at a
32-bit boundary. The signature is in its own section so the header can be
forced to be within the first 8 KiB of the kernel file.
*/
.section .multiboot, "aw"
.align 8
header_start:
    .long MAGIC
    .long 0                         # Architecture 0 (protected mode i386)
    .long header_end - header_start # Header length
    .long CHECKSUM

    .align 8
    .short 5            # type = framebuffer
    .short 0            # flags: bit 0
    .long 20           # size
    #width, height, bpp are put at 0, because we set the resolution in the grub.cfg file
    #via set gfxmode=auto, so it uses the default resolution of the monitor
    .long 0         # width
    .long 0          # height
    .long 0           # bpp

    .align 8
    .short 0                        # Type = 0 (End tag)
    .short 0                        # Flags = 0
    .long 8                         # Size = 8 byte
header_end:

/*
The multiboot standard does not define the value of the stack pointer register
(esp) and it is up to the kernel to provide a stack. This allocates room for a
small stack by creating a symbol at the bottom of it, then allocating 16384
bytes for it, and finally creating a symbol at the top. The stack grows
downwards on x86. The stack is in its own section so it can be marked nobits,
which means the kernel file is smaller because it does not contain an
uninitialized stack. The stack on x86 must be 16-byte aligned according to the
System V ABI standard and de-facto extensions. The compiler will assume the
stack is properly aligned and failure to align the stack will result in
undefined behavior.
*/
.section .bootstrap_stack, "aw", @nobits
.align 16
stack_bottom:
.skip 16384 # 16 KiB
stack_top:

/*
The linker script specifies _start as the entry point to the kernel and the
bootloader will jump to this position once the kernel has been loaded. It
doesn't make sense to return from this function as the bootloader is gone.
*/
.section .boot, "a"
.global _start
.type _start, @function
_start:
    # Loading physical address of initial_page_dir
    movl    $(initial_page_dir - KERNEL_VIRTUAL_BASE), %ecx
    movl    %ecx, %cr3

    # Activate Physical Address Extension
    movl    %cr4, %ecx
    orl     $0x10, %ecx
    movl    %ecx, %cr4

    # Enable paging
    movl    %cr0, %ecx
    orl     $0x80000000, %ecx
    movl    %ecx, %cr0

    lea     higher_half, %ecx
    jmp     *%ecx

.section .text
higher_half:
    cli
    /*
    To set up a stack, we set the esp register to point to the top of the
    stack (as it grows downwards on x86 systems). This is necessarily done
    in assembly as languages such as C cannot function without a stack.
    */
    mov     $stack_top, %esp
    pushl   %ebx #Saving magic number and multiboot address
    pushl   %eax
    xor     %ebp, %ebp

    call    kernel_main

    cli
1:  hlt
    jmp     1b

.section .data
.balign 4096
.global initial_page_dir
initial_page_dir:
    # set 1 to present, r/w and ps flags (using ps for initial setup, then 4kb page size)
    # First Page Table Entry
    .long 0b10000011

    .rept 512 - 1
    .long 0
    .endr

    # The pages we are actually going to use
    .long (0 << 22) | 0b10000011
    .long (1 << 22) | 0b10000011
    .long (2 << 22) | 0b10000011
    .long (3 << 22) | 0b10000011
    .long (4 << 22) | 0b10000011

    .rept 1024 - 512 - 5
    .long 0
    .endr
