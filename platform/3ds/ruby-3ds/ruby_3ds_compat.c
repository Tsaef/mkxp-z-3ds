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

/* ------------------------------------------------------------------------
 * Utilisateurs / permissions : une seule identité (root) sur 3DS.
 * ---------------------------------------------------------------------- */
#include <pwd.h>
#include <stdio.h>
#include <sys/resource.h>
#include <sys/stat.h>
#include <unistd.h>

uid_t getuid(void)  { return 0; }
uid_t geteuid(void) { return 0; }
gid_t getgid(void)  { return 0; }
gid_t getegid(void) { return 0; }

int chown(const char *path, uid_t owner, gid_t group)
{
	(void)path; (void)owner; (void)group;
	return 0;
}

mode_t umask(mode_t mask)
{
	static mode_t current = 022;
	mode_t old = current;
	current = mask & 0777;
	return old;
}

struct passwd *getpwnam(const char *name) { (void)name; return NULL; }
struct passwd *getpwuid(uid_t uid)        { (void)uid;  return NULL; }
void endpwent(void) {}

/* Les temps CPU ne sont pas suivis : GC.stat affichera 0. */
int getrusage(int who, struct rusage *usage)
{
	(void)who;
	memset(usage, 0, sizeof(*usage));
	return 0;
}

/* ------------------------------------------------------------------------
 * Processus et tubes : inexistants sur 3DS.
 * ---------------------------------------------------------------------- */
int pipe(int fds[2])
{
	(void)fds;
	errno = ENOSYS;
	return -1;
}

FILE *popen(const char *cmd, const char *mode)
{
	(void)cmd; (void)mode;
	errno = ENOSYS;
	return NULL;
}

int pclose(FILE *f)
{
	(void)f;
	errno = ECHILD;
	return -1;
}

int execle(const char *path, const char *arg, ...)
{
	(void)path; (void)arg;
	errno = ENOSYS;
	return -1;
}

int execl(const char *path, const char *arg, ...)
{
	(void)path; (void)arg;
	errno = ENOSYS;
	return -1;
}

int execv(const char *path, char *const argv[])
{
	(void)path; (void)argv;
	errno = ENOSYS;
	return -1;
}

pid_t getppid(void) { return 1; }

/* ------------------------------------------------------------------------
 * Signaux : il n'y en a pas de vrais sur 3DS. Ruby s'en sert pour réveiller
 * les threads bloqués (SIGVTALRM) ; on se rabat sur signal() de newlib.
 * ---------------------------------------------------------------------- */
#include <pthread.h>
#include <signal.h>
#include "ruby_3ds_compat.h"

ruby_3ds_sighandler_t posix_signal(int signum, ruby_3ds_sighandler_t handler)
{
	return signal(signum, handler);
}

int pthread_kill(pthread_t thread, int sig)
{
	(void)thread; (void)sig;
	return 0;
}

/* ------------------------------------------------------------------------
 * fcntl : le pilote SD de libctru ne l'implémente pas (ENOSYS). Ruby appelle
 * fcntl(F_GETFD) à chaque ouverture de fichier et plante (rb_bug) si ça échoue.
 * Lié avec -Wl,--wrap=fcntl : on tente le vrai fcntl, puis on émule.
 * ---------------------------------------------------------------------- */
#include <fcntl.h>
#include <stdarg.h>

int __real_fcntl(int fd, int cmd, ...);

int __wrap_fcntl(int fd, int cmd, ...)
{
	va_list ap;
	va_start(ap, cmd);
	int arg = va_arg(ap, int);
	va_end(ap);

	int ret = __real_fcntl(fd, cmd, arg);
	if (ret != -1)
		return ret;
	/* Selon le pilote, l'échec peut être ENOSYS, EINVAL... : on émule dans tous les cas. */

	switch (cmd) {
	case F_GETFD: /* pas d'exec sur 3DS : FD_CLOEXEC n'a pas de sens */
	case F_GETFL: /* mode d'ouverture inconnu : bloquant, lecture/écriture */
		errno = 0;
		return cmd == F_GETFD ? FD_CLOEXEC : O_RDWR;
	case F_SETFD:
	case F_SETFL:
		errno = 0;
		return 0;
	default:
		return -1;
	}
}

/* ------------------------------------------------------------------------
 * Ruby 1.8.7 : sans setitimer ni pthread, les threads Ruby (« verts ») n'ont pas
 * de minuterie de préemption. Ces fonctions sont pourtant appelées par io.c et
 * eval.c : sans effet ici.
 * ---------------------------------------------------------------------- */
void rb_thread_start_timer(void) {}
void rb_thread_stop_timer(void) {}

typedef void (*ruby18_sighandler_t)(int);
ruby18_sighandler_t ruby_nativethread_signal(int signum, ruby18_sighandler_t handler)
{
	return signal(signum, handler);
}

int fchown(int fd, uid_t owner, gid_t group)
{
	(void)fd; (void)owner; (void)group;
	return 0;
}
