/* sys/mman.h minimal pour la 3DS (newlib n'en fournit pas).
 * mmap anonyme -> allocation alignée sur la page ; mprotect/madvise -> no-op.
 * Implémentation dans ruby-3ds/ruby_3ds_compat.c */
#ifndef RUBY_3DS_SYS_MMAN_H
#define RUBY_3DS_SYS_MMAN_H

#include <sys/types.h>
#include <stddef.h>

#define PROT_NONE   0x0
#define PROT_READ   0x1
#define PROT_WRITE  0x2
#define PROT_EXEC   0x4

#define MAP_SHARED    0x01
#define MAP_PRIVATE   0x02
#define MAP_FIXED     0x10
#define MAP_ANONYMOUS 0x20
#define MAP_ANON      MAP_ANONYMOUS
#define MAP_FAILED    ((void *)-1)

#define MADV_NORMAL    0
#define MADV_DONTNEED  4

#ifdef __cplusplus
extern "C" {
#endif
void *mmap(void *addr, size_t len, int prot, int flags, int fd, off_t off);
int munmap(void *addr, size_t len);
int mprotect(void *addr, size_t len, int prot);
int madvise(void *addr, size_t len, int advice);
#ifdef __cplusplus
}
#endif

#endif
