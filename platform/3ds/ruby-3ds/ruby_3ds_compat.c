/* Implémentations POSIX minimales pour faire tourner Ruby sur 3DS.
 * Voir ruby_3ds_compat.h et include/sys/mman.h. */
#include <errno.h>
#include <malloc.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <sys/types.h>
#include <sys/mman.h>

#define PAGE_3DS 4096

/* mmap anonyme -> mémoire alignée sur 4 Ko. Les fichiers ne sont pas gérés. */
void *mmap(void *addr, size_t len, int prot, int flags, int fd, off_t off)
{
	(void)addr; (void)prot; (void)off;
	if (!(flags & MAP_ANONYMOUS) || fd != -1 || len == 0) {
		errno = ENODEV;
		return MAP_FAILED;
	}
	void *p = memalign(PAGE_3DS, len);
	if (!p) {
		errno = ENOMEM;
		return MAP_FAILED;
	}
	memset(p, 0, len);
	return p;
}

/* Ruby libère toujours la région entière obtenue par mmap (fiber pool). */
int munmap(void *addr, size_t len)
{
	(void)len;
	free(addr);
	return 0;
}

/* Pas de MMU accessible : pas de pages de garde. */
int mprotect(void *addr, size_t len, int prot)
{
	(void)addr; (void)len; (void)prot;
	return 0;
}

int madvise(void *addr, size_t len, int advice)
{
	(void)addr; (void)len; (void)advice;
	return 0;
}

pid_t waitpid(pid_t pid, int *status, int options)
{
	(void)pid; (void)status; (void)options;
	errno = ECHILD;
	return -1;
}

int setmode(int fd, int mode)
{
	(void)fd; (void)mode;
	return 0;
}
