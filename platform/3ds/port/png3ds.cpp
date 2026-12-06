// Décodage PNG pour la 3DS avec libpng, ligne par ligne, directement dans la
// surface finale (RGBA, SDL_PIXELFORMAT_ABGR8888 = format interne de mkxp-z).
//
// Le décodeur stb_image de SDL2_image décompresse d'abord toute l'image dans un
// tampon intermédiaire puis la convertit dans un second : deux blocs de la taille
// de l'image. Certains tilesets (256 x 30 000 pixels, ~30 Mo décodés) ne tiennent
// pas deux fois dans la mémoire de la console.

#include <SDL.h>
#include <png.h>
#include <setjmp.h>
#include <stdio.h>

static void read_rw(png_structp png, png_bytep out, png_size_t n)
{
	SDL_RWops *ops = (SDL_RWops *)png_get_io_ptr(png);
	if (SDL_RWread(ops, out, 1, n) != n)
		png_error(png, "fin de fichier inattendue");
}

extern "C" SDL_Surface *mkxp3ds_load_png(SDL_RWops *ops)
{
	Sint64 start = SDL_RWtell(ops);
	png_structp png = png_create_read_struct(PNG_LIBPNG_VER_STRING, nullptr, nullptr, nullptr);
	if (!png)
		return nullptr;
	png_infop info = png_create_info_struct(png);
	SDL_Surface *volatile surf = nullptr;
	png_bytep *volatile rows = nullptr;
	if (!info || setjmp(png_jmpbuf(png))) {
		png_destroy_read_struct(&png, info ? &info : nullptr, nullptr);
		SDL_free(rows);
		if (surf)
			SDL_FreeSurface(surf);
		SDL_RWseek(ops, start, RW_SEEK_SET);
		return nullptr;
	}
	png_set_read_fn(png, ops, read_rw);
	png_read_info(png, info);

	png_uint_32 w, h;
	int depth, color;
	png_get_IHDR(png, info, &w, &h, &depth, &color, nullptr, nullptr, nullptr);
	if (depth == 16)
		png_set_strip_16(png);
	if (color == PNG_COLOR_TYPE_PALETTE)
		png_set_palette_to_rgb(png);
	if (color == PNG_COLOR_TYPE_GRAY && depth < 8)
		png_set_expand_gray_1_2_4_to_8(png);
	if (png_get_valid(png, info, PNG_INFO_tRNS))
		png_set_tRNS_to_alpha(png);
	if (color == PNG_COLOR_TYPE_GRAY || color == PNG_COLOR_TYPE_GRAY_ALPHA)
		png_set_gray_to_rgb(png);
	png_set_filler(png, 0xFF, PNG_FILLER_AFTER);
	png_set_interlace_handling(png);
	png_read_update_info(png, info);

	surf = SDL_CreateRGBSurfaceWithFormat(0, w, h, 32, SDL_PIXELFORMAT_ABGR8888);
	if (!surf) {
		fprintf(stderr, "[png] %lux%lu : pas assez de memoire pour l'image\n", (unsigned long)w,
		        (unsigned long)h);
		png_error(png, "memoire");
	}
	rows = (png_bytep *)SDL_malloc(sizeof(png_bytep) * h);
	if (!rows)
		png_error(png, "memoire");
	for (png_uint_32 y = 0; y < h; y++)
		rows[y] = (png_bytep)surf->pixels + (size_t)y * surf->pitch;
	png_read_image(png, rows);
	png_read_end(png, nullptr);
	png_destroy_read_struct(&png, &info, nullptr);
	SDL_free(rows);
	if (w * h >= 1024 * 1024)
		fprintf(stderr, "[png] grande image %lux%lu decodee (%lu Ko)\n", (unsigned long)w, (unsigned long)h,
		        (unsigned long)((size_t)w * h * 4 >> 10));
	return surf;
}
