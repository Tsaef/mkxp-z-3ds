/* Inclus de force (-include) dans toutes les sources de mkxp-z compilées pour 3DS.
 * Redirige les points d'entrée OpenGL de SDL vers notre couche GL -> citro3d. */
#ifndef MKXP3DS_H
#define MKXP3DS_H

/* ghc::filesystem : la 3DS (newlib + libctru) suit l'implémentation POSIX/Linux. */
#define GHC_OS_DETECTED
#define GHC_OS_LINUX

#define SDL_GL_GetProcAddress mkxp3ds_GL_GetProcAddress
/* Dossier du jeu (voir main3ds.cpp), sans le préfixe "sdmc:" que ghc::filesystem
 * prendrait pour un chemin relatif. */
#define SDL_GetBasePath       mkxp3ds_GetBasePath
/* Dossier des sauvegardes et de la config utilisateur (SDL renvoie "sdmc:/3ds/<jeu>/"). */
#define SDL_GetPrefPath       mkxp3ds_GetPrefPath
#define SDL_GL_SwapWindow     mkxp3ds_GL_SwapWindow

#ifdef __cplusplus
extern "C" {
#endif
struct SDL_Window;
void *mkxp3ds_GL_GetProcAddress(const char *proc);
void mkxp3ds_GL_SwapWindow(struct SDL_Window *window);
char *mkxp3ds_GetBasePath(void);
char *mkxp3ds_GetPrefPath(const char *org, const char *app);
void mkxp3ds_ruby_post_init(void);
struct SDL_RWops;
struct SDL_Surface *mkxp3ds_load_png(struct SDL_RWops *ops);
#ifdef __cplusplus
}
#endif

#endif
