/* Mac stand-in for FreeBSD's <sys/elf64.h>, enough for ps4/payload/selfpager.h's prototypes in host tests. */
#pragma once
#include <stdint.h>
typedef struct {
  uint32_t p_type, p_flags;
  uint64_t p_offset, p_vaddr, p_paddr, p_filesz, p_memsz, p_align;
} Elf64_Phdr;
