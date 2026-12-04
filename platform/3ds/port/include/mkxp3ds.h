/* Inclus de force (-include) dans toutes les sources de mkxp-z compilées pour 3DS.
 * Redirige les points d'entrée OpenGL de SDL vers notre couche GL -> citro3d. */
#ifndef MKXP3DS_H
#define MKXP3DS_H

#define SDL_GL_GetProcAddress mkxp3ds_GL_GetProcAddress
#define SDL_GL_SwapWindow     mkxp3ds_GL_SwapWindow

#ifdef __cplusplus
extern "C" {
#endif
struct SDL_Window;
void *mkxp3ds_GL_GetProcAddress(const char *proc);
void mkxp3ds_GL_SwapWindow(struct SDL_Window *window);
#ifdef __cplusplus
}
#endif

#endif
