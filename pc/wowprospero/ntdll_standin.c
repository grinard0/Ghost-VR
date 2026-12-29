/* Stand-in for the names wowprospero takes from ntdll.prx, so the module links as prospero-win links it against its
 * own ntdll.shared.elf: the PS5's loader binds them to the real ntdll.prx. */
#include <stddef.h>
void *malloc(size_t n) { return 0; }
void *calloc(size_t n, size_t s) { return 0; }
void *realloc(void *p, size_t n) { return 0; }   /* emutls.o's */
void free(void *p) {}
void NtAllocateVirtualMemory(void) {}
void NtAllocateVirtualMemoryEx(void) {}
void NtCurrentTeb(void) {}
void NtFreeVirtualMemory(void) {}
void NtProtectVirtualMemory(void) {}
void NtQueryVirtualMemory(void) {}
void __wine_ps5_mprotect(void) {}
void __wine_ps5_set_segv_hook(void) {}
void __wine_ps5_set_segv_unresolved_hook(void) {}
