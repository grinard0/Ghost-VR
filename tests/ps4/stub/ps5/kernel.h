/* Mac stand-in for the PS5 payload SDK's <ps5/kernel.h>: the calls ps4/payload files make that host tests reach. */
#pragma once
#include <stddef.h>
#include <stdint.h>
#include <sys/types.h>
int kernel_proc_copyout(pid_t pid, intptr_t addr, void *buf, size_t len);
