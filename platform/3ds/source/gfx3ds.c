// mkxp-z-3ds — rendu citro3d/citro2d (jalon 3a).
// Charge un PNG, le convertit au format de texture du PICA200 (tuiles 8x8 en
// ordre Morton, origine en bas) et l'affiche mis à l'échelle sur l'écran du haut.

#include "gfx3ds.h"

#include <3ds.h>
#include <citro2d.h>
#include <citro3d.h>
#include <stdio.h>
#include <string.h>
#include <stdlib.h>

#define STB_IMAGE_IMPLEMENTATION
#define STBI_ONLY_PNG
#define STBI_NO_SIMD
#include "../third_party/stb_image.h"

#define TOP_W 400
#define TOP_H 240
#define TEX_MAX 1024

static C3D_RenderTarget *top;
static C3D_Tex tex;
static Tex3DS_SubTexture subtex;
static C2D_Image image;
static bool has_image;
static float img_scale, img_x, img_y;

static unsigned next_pow2(unsigned v)
{
	unsigned p = 8; // taille minimale d'une texture PICA200
	while (p < v)
		p <<= 1;
	return p;
}

// Position d'un texel dans une tuile 8x8 (ordre Morton / Z-order).
static inline unsigned morton8(unsigned x, unsigned y)
{
	return (x & 1) | ((y & 1) << 1) | ((x & 2) << 1) | ((y & 2) << 2) |
	       ((x & 4) << 2) | ((y & 4) << 3);
}

void gfx3ds_init(void)
{
	C3D_Init(C3D_DEFAULT_CMDBUF_SIZE);
	C2D_Init(C2D_DEFAULT_MAX_OBJECTS);
	C2D_Prepare();
	top = C2D_CreateScreenTarget(GFX_TOP, GFX_LEFT);
}

void gfx3ds_exit(void)
{
	if (has_image)
		C3D_TexDelete(&tex);
	C2D_Fini();
	C3D_Fini();
}

int gfx3ds_load_png(const char *path, int *out_w, int *out_h, unsigned *out_ms)
{
	u64 t0 = osGetTime();
	int w, h, n;
	unsigned char *px = stbi_load(path, &w, &h, &n, 4);
	if (!px)
		return -1;
	if (w > TEX_MAX || h > TEX_MAX) {
		stbi_image_free(px);
		return -2;
	}

	if (has_image) {
		C3D_TexDelete(&tex);
		has_image = false;
	}

	unsigned pw = next_pow2(w), ph = next_pow2(h);
	if (!C3D_TexInit(&tex, pw, ph, GPU_RGBA8)) {
		stbi_image_free(px);
		return -3;
	}

	// RGBA (stb) -> texels 0xRRGGBBAA, tuiles 8x8 en ordre Morton.
	// Validé sur console : la ligne 0 en mémoire correspond à v = 1.0 (haut de l'image),
	// donc pas d'inversion verticale.
	u32 *dst = (u32 *)tex.data;
	memset(dst, 0, tex.size);
	for (int y = 0; y < h; y++) {
		unsigned ty = y;
		for (int x = 0; x < w; x++) {
			const unsigned char *s = px + (y * w + x) * 4;
			unsigned tile = ((ty >> 3) * (pw >> 3) + (x >> 3)) * 64;
			dst[tile + morton8(x & 7, ty & 7)] =
				((u32)s[0] << 24) | ((u32)s[1] << 16) | ((u32)s[2] << 8) | s[3];
		}
	}
	stbi_image_free(px);
	C3D_TexFlush(&tex);
	C3D_TexSetFilter(&tex, GPU_LINEAR, GPU_LINEAR);

	subtex = (Tex3DS_SubTexture){
		.width = w, .height = h,
		.left = 0.0f, .top = 1.0f,
		.right = (float)w / pw, .bottom = 1.0f - (float)h / ph,
	};
	image = (C2D_Image){ .tex = &tex, .subtex = &subtex };
	has_image = true;

	// Mise à l'échelle pour tenir dans 400x240, centrée.
	float sx = (float)TOP_W / w, sy = (float)TOP_H / h;
	img_scale = sx < sy ? sx : sy;
	img_x = (TOP_W - w * img_scale) / 2.0f;
	img_y = (TOP_H - h * img_scale) / 2.0f;

	*out_w = w;
	*out_h = h;
	*out_ms = (unsigned)(osGetTime() - t0);
	return 0;
}

void gfx3ds_frame(void)
{
	C3D_FrameBegin(C3D_FRAME_SYNCDRAW);
	C2D_TargetClear(top, C2D_Color32(0, 0, 0, 255));
	C2D_SceneBegin(top);
	// Damier gris : rend visibles les images transparentes (effets, reflets...).
	const u32 c1 = C2D_Color32(60, 60, 60, 255), c2 = C2D_Color32(90, 90, 90, 255);
	for (int y = 0; y < TOP_H; y += 16)
		for (int x = 0; x < TOP_W; x += 16)
			C2D_DrawRectSolid(x, y, 0.1f, 16, 16, ((x + y) / 16) & 1 ? c1 : c2);
	if (has_image)
		C2D_DrawImageAt(image, img_x, img_y, 0.5f, NULL, img_scale, img_scale);
	C3D_FrameEnd(0);
}
