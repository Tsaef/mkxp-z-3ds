#ifndef MKXP_GFX3DS_H
#define MKXP_GFX3DS_H

void gfx3ds_init(void);
void gfx3ds_exit(void);
// 0 si OK ; -1 lecture/décodage, -2 trop grand (> 1024), -3 mémoire GPU.
int gfx3ds_load_png(const char *path, int *w, int *h, unsigned *ms);
void gfx3ds_frame(void);

#endif
