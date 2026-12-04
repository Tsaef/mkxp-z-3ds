/* Shim pixman pour la 3DS : mkxp-z n'utilise que les régions (zone modifiée d'un
 * Bitmap). On les approxime par leur rectangle englobant, ce qui est suffisant. */
#ifndef MKXP3DS_PIXMAN_H
#define MKXP3DS_PIXMAN_H
#include <stdint.h>

typedef int pixman_bool_t;
typedef enum { PIXMAN_REGION_OUT, PIXMAN_REGION_IN, PIXMAN_REGION_PART } pixman_region_overlap_t;
typedef struct { int32_t x1, y1, x2, y2; } pixman_box32_t;
typedef struct { int16_t x1, y1, x2, y2; } pixman_box16_t;
typedef struct { pixman_box32_t extents; int empty; } pixman_region32_t;
typedef struct { pixman_box16_t extents; int empty; } pixman_region16_t;

#define MKXP3DS_REGION_FUNCS(T, B, P)                                              \
static inline void P##init(T *r) { r->empty = 1; r->extents.x1 = r->extents.y1 = r->extents.x2 = r->extents.y2 = 0; } \
static inline void P##fini(T *r) { (void)r; }                                      \
static inline void P##clear(T *r) { P##init(r); }                                  \
static inline pixman_bool_t P##init_rect(T *r, int x, int y, unsigned w, unsigned h) { \
	r->empty = (w == 0 || h == 0); r->extents.x1 = x; r->extents.y1 = y;           \
	r->extents.x2 = x + (int)w; r->extents.y2 = y + (int)h; return 1; }            \
static inline pixman_bool_t P##union_rect(T *dst, T *src, int x, int y, unsigned w, unsigned h) { \
	if (w == 0 || h == 0) { if (dst != src) *dst = *src; return 1; }               \
	if (src->empty) return P##init_rect(dst, x, y, w, h);                          \
	B e = src->extents;                                                            \
	if (x < e.x1) e.x1 = x; if (y < e.y1) e.y1 = y;                                \
	if (x + (int)w > e.x2) e.x2 = x + w; if (y + (int)h > e.y2) e.y2 = y + h;      \
	dst->extents = e; dst->empty = 0; return 1; }                                  \
static inline pixman_bool_t P##not_empty(T *r) { return !r->empty; }               \
static inline B *P##extents(T *r) { return &r->extents; }                          \
static inline int P##n_rects(T *r) { return r->empty ? 0 : 1; }                    \
static inline B *P##rectangles(T *r, int *n) { if (n) *n = r->empty ? 0 : 1; return &r->extents; } \
static inline pixman_region_overlap_t P##contains_rectangle(T *r, B *b) {          \
	if (r->empty || b->x2 <= r->extents.x1 || b->x1 >= r->extents.x2 ||            \
	    b->y2 <= r->extents.y1 || b->y1 >= r->extents.y2) return PIXMAN_REGION_OUT; \
	int in = b->x1 >= r->extents.x1 && b->y1 >= r->extents.y1 &&                   \
	         b->x2 <= r->extents.x2 && b->y2 <= r->extents.y2;                     \
	return in ? PIXMAN_REGION_IN : PIXMAN_REGION_PART; }                           \
static inline pixman_bool_t P##copy(T *dst, T *src) { *dst = *src; return 1; }     \
/* Soustraction conservatrice : vide seulement si tout est recouvert. */         \
static inline pixman_bool_t P##subtract(T *dst, T *a, T *b) {                      \
	*dst = *a;                                                                     \
	if (!a->empty && !b->empty && b->extents.x1 <= a->extents.x1 &&                \
	    b->extents.y1 <= a->extents.y1 && b->extents.x2 >= a->extents.x2 &&        \
	    b->extents.y2 >= a->extents.y2) P##init(dst);                              \
	return 1; }


MKXP3DS_REGION_FUNCS(pixman_region16_t, pixman_box16_t, pixman_region_)
MKXP3DS_REGION_FUNCS(pixman_region32_t, pixman_box32_t, pixman_region32_)

#endif
