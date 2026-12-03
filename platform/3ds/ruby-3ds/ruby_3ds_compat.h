/* Inclus de force dans chaque unité de compilation de Ruby (-include).
 * Comble les trous POSIX de newlib/libctru sur 3DS.
 * Les implémentations sont dans ruby-3ds/ruby_3ds_compat.c (lié dans l'appli). */
#ifndef RUBY_3DS_COMPAT_H
#define RUBY_3DS_COMPAT_H

#include <sys/types.h>
#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Présent dans newlib mais déclaré seulement avec _GNU_SOURCE. */
void *memrchr(const void *s, int c, size_t n);

/* Pas de processus fils sur 3DS : waitpid échoue toujours (ECHILD). */
pid_t waitpid(pid_t pid, int *status, int options);

/* Mode binaire/texte (Windows) : sans effet sur 3DS. */
int setmode(int fd, int mode);

/* Défini par signal.c mais sans prototype public dans Ruby 3.1. */
typedef void (*ruby_3ds_sighandler_t)(int);
ruby_3ds_sighandler_t posix_signal(int signum, ruby_3ds_sighandler_t handler);

#ifdef __cplusplus
}
#endif

#endif
