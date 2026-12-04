/* Shim uchardet pour la 3DS : on suppose que le texte est déjà en UTF-8. */
#ifndef MKXP3DS_UCHARDET_H
#define MKXP3DS_UCHARDET_H
#include <stddef.h>
typedef struct uchardet *uchardet_t;
static inline uchardet_t uchardet_new(void) { return (uchardet_t)1; }
static inline int uchardet_handle_data(uchardet_t, const char *, size_t) { return 0; }
static inline void uchardet_data_end(uchardet_t) {}
static inline const char *uchardet_get_charset(uchardet_t) { return "UTF-8"; }
static inline void uchardet_delete(uchardet_t) {}
#endif
