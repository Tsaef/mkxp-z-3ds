// Couche "OpenGL ES 2.0" de mkxp-z pour la 3DS, au-dessus de citro3d (phase B).
//
// mkxp-z appelle OpenGL via une table de pointeurs remplie par SDL_GL_GetProcAddress
// (display/gl/gl-fun.cpp). On fournit ces fonctions nous-mêmes :
//
// - Sommets : transformés sur le CPU en reproduisant les shaders de sommets GLSL de
//   mkxp-z (simple, sprite, tilemap...). Le GPU reçoit des positions finales
//   (shader PICA minimal, port/vshader.v.pica).
// - Pixels : chaque shader GLSL de mkxp-z est reconnu par sa source (tableaux
//   mkxp_shader_*), puis traduit en combineurs TEV du PICA200 (GPU) ou calculé en C
//   (rasteriseur logiciel).
// - Textures : C3D_Tex RGBA8 en mémoire linéaire, tailles arrondies à une puissance
//   de 2 ; les coordonnées de mkxp-z sont recalculées pour la taille réelle.
// - Framebuffers : le PICA200 ne dessine que dans la VRAM (6 Mo). Les grandes
//   textures (scènes du jeu) y sont déplacées et rendues par le GPU ; les petites
//   (Bitmaps : texte, fenêtres...) sont rendues par un rasteriseur logiciel.
// - Framebuffer 0 (la "fenêtre", 400x240) : l'écran du haut de la console.

#include <3ds.h>
#include <citro3d.h>

#include <SDL_opengl.h>
#include <math.h>
#include <stdio.h>
#include <string.h>

#include <map>
#include <string>
#include <unordered_map>
#include <vector>

#include "mkxp3ds.h"
#include "vshader.shbin.xxd"

// Sources GLSL embarquées par mkxp-z (shader.cpp) : servent à reconnaître les shaders.
#define SHADER_SRC(name) extern const uint8_t mkxp_shader_##name[];
SHADER_SRC(simple_frag) SHADER_SRC(simpleColor_frag) SHADER_SRC(simpleAlpha_frag)
SHADER_SRC(simpleAlphaUni_frag) SHADER_SRC(flatColor_frag) SHADER_SRC(sprite_frag)
SHADER_SRC(plane_frag) SHADER_SRC(gray_frag) SHADER_SRC(trans_frag) SHADER_SRC(transSimple_frag)
SHADER_SRC(hue_frag) SHADER_SRC(bitmapBlit_frag) SHADER_SRC(tilemap_frag) SHADER_SRC(flashMap_frag)
SHADER_SRC(simple_vert) SHADER_SRC(simpleColor_vert) SHADER_SRC(sprite_vert)
SHADER_SRC(simpleMatrix_vert) SHADER_SRC(tilemap_vert) SHADER_SRC(minimal_vert)

unsigned mkxp3ds_gl_draws = 0;
unsigned mkxp3ds_gl_tex_lin_kb = 0, mkxp3ds_gl_tex_vram_kb = 0;

namespace {

#define LOG(...) fprintf(stderr, "[gl3ds] " __VA_ARGS__)

const int SCREEN_W = 400, SCREEN_H = 240;
const int TEX_MAX = 1024;
// Au-delà de cette surface (en pixels logiques), un framebuffer est rendu par le GPU.
const int GPU_TARGET_MIN_AREA = 300 * 200;

enum VKind { V_SIMPLE, V_SIMPLECOLOR, V_SPRITE, V_MATRIX, V_TILEMAP, V_MINIMAL, V_OTHER };
enum FKind { F_SIMPLE, F_SIMPLECOLOR, F_SIMPLEALPHA, F_ALPHAUNI, F_FLAT, F_SPRITE, F_PLANE, F_GRAY,
             F_TRANS, F_TRANSSIMPLE, F_HUE, F_BLT, F_TILEMAP, F_FLASHMAP, F_OTHER };

// --- Objets GL --------------------------------------------------------------------

struct Tex {
	C3D_Tex tex;
	bool alloc = false;
	bool vram = false;
	int lw = 0, lh = 0;  // taille logique (celle que voit mkxp-z)
	int pw = 0, ph = 0;  // taille réelle (puissance de 2)
	GPU_TEXTURE_FILTER_PARAM minf = GPU_NEAREST, magf = GPU_NEAREST;
	GPU_TEXTURE_WRAP_PARAM wraps = GPU_CLAMP_TO_EDGE, wrapt = GPU_CLAMP_TO_EDGE;
	C3D_RenderTarget *rt = nullptr;
	bool gpu_used = false;  // utilisée par des commandes GPU pas encore exécutées
	// Le CPU ne peut pas accéder à la VRAM : copie en mémoire linéaire, transférée
	// par le DMA du GPU (GX_TextureCopy) dans un sens ou dans l'autre.
	u32 *mirror = nullptr;
	bool mirror_valid = false;
};

struct Buffer { std::vector<uint8_t> data; };
struct Shader { int kind = -1; bool vert = false; };
struct Program {
	GLuint vs = 0, fs = 0;
	VKind vk = V_OTHER;
	FKind fk = F_OTHER;
	std::map<std::string, GLint> uniforms;
};
struct Attrib { bool enabled = false; GLint size = 0; GLenum type = GL_FLOAT; GLsizei stride = 0; uintptr_t offset = 0; GLuint buffer = 0; };

GLuint next_id = 1;
std::unordered_map<GLuint, Tex> textures;
std::unordered_map<GLuint, Buffer> buffers;
std::unordered_map<GLuint, Shader> shaders;
std::unordered_map<GLuint, Program> programs;
std::unordered_map<GLuint, GLuint> fbos;  // framebuffer -> texture couleur
std::unordered_map<GLint, std::vector<float>> uniform_values;
GLint next_uniform = 1;

// --- État GL ----------------------------------------------------------------------

GLuint cur_program = 0;
GLuint bound_tex[3] = { 0, 0, 0 };
int active_unit = 0;
GLuint array_buffer = 0, element_buffer = 0;
Attrib attribs[4];
GLuint cur_fbo = 0;
int vp_x = 0, vp_y = 0, vp_w = SCREEN_W, vp_h = SCREEN_H;
bool scissor_on = false;
int sc_x = 0, sc_y = 0, sc_w = 0, sc_h = 0;
bool blend_on = false;
GLenum bl_src_rgb = GL_ONE, bl_dst_rgb = GL_ZERO, bl_src_a = GL_ONE, bl_dst_a = GL_ZERO;
GLenum bl_eq = GL_FUNC_ADD;
float clear_col[4] = { 0, 0, 0, 0 };
int unpack_row_length = 0;

// --- citro3d ----------------------------------------------------------------------

bool c3d_ready = false;
bool in_frame = false;
DVLB_s *vsh_dvlb;
shaderProgram_s vsh_prog;
C3D_RenderTarget *screen_rt;
C3D_Mtx screen_proj;    // pixels de l'écran du haut (400x240, y vers le bas) -> clip
float clip_z = 0.5f;

// Orientation du rendu dans une texture (déterminée par selftest_orientation) :
// colonne mémoire = f(axe NDC), ligne mémoire = g(axe NDC).
bool rt_x_drives_cols = true;
float rt_sign_cols = 1, rt_sign_rows = 1;

inline unsigned morton8(unsigned x, unsigned y)
{
	return (x & 1) | ((y & 1) << 1) | ((x & 2) << 1) | ((y & 2) << 2) | ((x & 4) << 2) | ((y & 4) << 3);
}

// Mémoire d'une texture RGBA8 PICA : tuiles 8x8 en ordre Morton.
// Ligne mémoire 0 = haut de l'image (vérifié sur console au jalon 3a).
inline u32 *texel(Tex &t, int col, int row)
{
	u32 *base = t.vram ? t.mirror : (u32 *)t.tex.data;
	return base + ((row >> 3) * (t.pw >> 3) + (col >> 3)) * 64 + morton8(col & 7, row & 7);
}

inline u32 pack_rgba(const uint8_t *s) { return ((u32)s[0] << 24) | ((u32)s[1] << 16) | ((u32)s[2] << 8) | s[3]; }

unsigned next_pow2(unsigned v)
{
	unsigned p = 8;
	while (p < v)
		p <<= 1;
	return p;
}

void frame_begin()
{
	if (!in_frame) {
		C3D_FrameBegin(0);
		in_frame = true;
	}
}

// Exécute toutes les commandes GPU en attente (avant un accès CPU à une texture).
void gpu_finish()
{
	if (in_frame) {
		C3D_FrameEnd(0);
		in_frame = false;
	}
	C3D_FrameBegin(0);  // attend la fin des commandes précédentes
	C3D_FrameEnd(0);
	for (auto &kv : textures)
		kv.second.gpu_used = false;
}

// Copie brute de 'size' octets par le DMA du GPU (linéaire <-> VRAM).
void dma_copy(const void *src, void *dst, u32 size)
{
	GSPGPU_FlushDataCache(src, size);
	C3D_SyncTextureCopy((u32 *)src, 0, (u32 *)dst, 0, size, GX_TRANSFER_RAW_COPY(1));
	GSPGPU_InvalidateDataCache(dst, size);
}

// Rend le contenu d'une texture lisible/modifiable par le CPU (via texel()).
bool cpu_access(Tex &t)
{
	if (!t.alloc)
		return false;
	if (!t.vram)
		return true;
	if (!t.mirror) {
		t.mirror = (u32 *)linearAlloc(t.tex.size);
		if (!t.mirror) {
			LOG("plus de memoire lineaire pour lire une texture VRAM\n");
			return false;
		}
		t.mirror_valid = false;
	}
	if (!t.mirror_valid) {
		if (t.gpu_used || in_frame)
			gpu_finish();
		dma_copy(t.tex.data, t.mirror, t.tex.size);
		t.mirror_valid = true;
	}
	return true;
}

// Libère la copie linéaire d'une texture VRAM (la mémoire linéaire est comptée).
void cpu_release(Tex &t)
{
	if (t.mirror) {
		linearFree(t.mirror);
		t.mirror = nullptr;
	}
	t.mirror_valid = false;
}

// Après des écritures CPU : renvoie le contenu dans la texture (VRAM ou cache).
void cpu_commit(Tex &t)
{
	if (t.vram) {
		if (t.mirror)
			dma_copy(t.mirror, t.tex.data, t.tex.size);
		cpu_release(t);
	} else {
		C3D_TexFlush(&t.tex);
	}
}

void tex_free(Tex &t)
{
	if (t.mirror) {
		linearFree(t.mirror);
		t.mirror = nullptr;
	}
	t.mirror_valid = false;
	if (t.rt) {
		C3D_RenderTargetDelete(t.rt);
		t.rt = nullptr;
	}
	if (t.alloc) {
		(t.vram ? mkxp3ds_gl_tex_vram_kb : mkxp3ds_gl_tex_lin_kb) -= t.tex.size >> 10;
		C3D_TexDelete(&t.tex);
	}
	t.alloc = false;
	t.vram = false;
}

bool tex_alloc(Tex &t, int w, int h, bool vram)
{
	if (t.gpu_used)
		gpu_finish();
	tex_free(t);
	int pw = next_pow2(w > 0 ? w : 1), ph = next_pow2(h > 0 ? h : 1);
	if (pw > TEX_MAX) pw = TEX_MAX;
	if (ph > TEX_MAX) ph = TEX_MAX;
	bool ok = vram ? C3D_TexInitVRAM(&t.tex, pw, ph, GPU_RGBA8) : C3D_TexInit(&t.tex, pw, ph, GPU_RGBA8);
	if (!ok) {
		LOG("texture %dx%d (%s) : plus de memoire\n", pw, ph, vram ? "VRAM" : "lineaire");
		return false;
	}
	if (vram) {
		GX_MemoryFill((u32 *)t.tex.data, 0, (u32 *)((u8 *)t.tex.data + t.tex.size),
		              GX_FILL_32BIT_DEPTH | GX_FILL_TRIGGER, NULL, 0, NULL, 0);
		gspWaitForPSC0();
	} else {
		memset(t.tex.data, 0, t.tex.size);
		C3D_TexFlush(&t.tex);
	}
	t.alloc = true;
	t.vram = vram;
	(vram ? mkxp3ds_gl_tex_vram_kb : mkxp3ds_gl_tex_lin_kb) += t.tex.size >> 10;
	t.lw = w;
	t.lh = h;
	t.pw = pw;
	t.ph = ph;
	C3D_TexSetFilter(&t.tex, t.magf, t.minf);
	C3D_TexSetWrap(&t.tex, t.wraps, t.wrapt);
	return true;
}

// Déplace une texture en VRAM (pour y dessiner avec le GPU), en gardant son contenu.
bool tex_to_vram(Tex &t)
{
	if (t.vram)
		return true;
	if (t.gpu_used)
		gpu_finish();
	C3D_Tex fresh;
	if (!C3D_TexInitVRAM(&fresh, t.pw, t.ph, GPU_RGBA8))
		return false;
	dma_copy(t.tex.data, fresh.data, t.tex.size);
	C3D_TexDelete(&t.tex);
	mkxp3ds_gl_tex_lin_kb -= t.tex.size >> 10;
	mkxp3ds_gl_tex_vram_kb += t.tex.size >> 10;
	t.tex = fresh;
	t.vram = true;
	C3D_TexSetFilter(&t.tex, t.magf, t.minf);
	C3D_TexSetWrap(&t.tex, t.wraps, t.wrapt);
	return true;
}

Tex *tex_get(GLuint id)
{
	auto it = textures.find(id);
	return (it != textures.end() && it->second.alloc) ? &it->second : nullptr;
}

// --- Uniforms -----------------------------------------------------------------------

const float *uniform(const Program &p, const char *name)
{
	auto it = p.uniforms.find(name);
	if (it == p.uniforms.end())
		return nullptr;
	auto v = uniform_values.find(it->second);
	return (v == uniform_values.end() || v->second.empty()) ? nullptr : v->second.data();
}

float uniform1(const Program &p, const char *name, float def)
{
	const float *v = uniform(p, name);
	return v ? v[0] : def;
}

void uniform4(const Program &p, const char *name, float out[4], float d0, float d1, float d2, float d3)
{
	const float *v = uniform(p, name);
	out[0] = v ? v[0] : d0;
	out[1] = v ? v[1] : d1;
	out[2] = v ? v[2] : d2;
	out[3] = v ? v[3] : d3;
}

// Texture associée à un sampler (uniform entier = unité de texture).
Tex *sampler_tex(const Program &p, const char *name)
{
	int unit = (int)uniform1(p, name, 0);
	if (unit < 0 || unit > 2)
		unit = 0;
	return tex_get(bound_tex[unit]);
}

void mat4_mul_vec(const float *m, const float in[4], float out[4])
{
	// GLSL : matrices en colonnes
	for (int r = 0; r < 4; r++)
		out[r] = m[r] * in[0] + m[4 + r] * in[1] + m[8 + r] * in[2] + m[12 + r] * in[3];
}

// --- Géométrie ----------------------------------------------------------------------

struct Vtx {
	float x, y;     // pixels du framebuffer cible (ligne logique, y vers le bas)
	float u, v;     // pixels logiques de la texture principale
	float c[4];     // couleur du sommet (0..1)
};

// Paramètres de fragment résolus pour un appel de dessin.
struct FragParams {
	FKind fk;
	Tex *tex0 = nullptr, *tex1 = nullptr;  // principale ; seconde (transitions)
	float opacity = 1;
	float color[4] = { 0, 0, 0, 0 };
	float tone[4] = { 0, 0, 0, 0 };
	float flash[4] = { 0, 0, 0, 0 };
	float prog = 1;
	bool force_blend = false;  // bitmapBlit : mélange fait par le shader sous GL
};

Vtx lerp(const Vtx &a, const Vtx &b, float t)
{
	Vtx r;
	r.x = a.x + (b.x - a.x) * t;
	r.y = a.y + (b.y - a.y) * t;
	r.u = a.u + (b.u - a.u) * t;
	r.v = a.v + (b.v - a.v) * t;
	for (int i = 0; i < 4; i++)
		r.c[i] = a.c[i] + (b.c[i] - a.c[i]) * t;
	return r;
}

// Découpe un polygone contre un rectangle (Sutherland-Hodgman).
void clip_poly(std::vector<Vtx> &poly, float x0, float y0, float x1, float y1)
{
	for (int edge = 0; edge < 4 && !poly.empty(); edge++) {
		std::vector<Vtx> out;
		auto inside = [&](const Vtx &p) {
			switch (edge) {
			case 0: return p.x >= x0;
			case 1: return p.x <= x1;
			case 2: return p.y >= y0;
			default: return p.y <= y1;
			}
		};
		auto inter = [&](const Vtx &a, const Vtx &b) {
			float t;
			switch (edge) {
			case 0: t = (x0 - a.x) / (b.x - a.x); break;
			case 1: t = (x1 - a.x) / (b.x - a.x); break;
			case 2: t = (y0 - a.y) / (b.y - a.y); break;
			default: t = (y1 - a.y) / (b.y - a.y); break;
			}
			return lerp(a, b, t);
		};
		for (size_t i = 0; i < poly.size(); i++) {
			const Vtx &cur = poly[i], &prev = poly[(i + poly.size() - 1) % poly.size()];
			bool ci = inside(cur), pi = inside(prev);
			if (ci) {
				if (!pi)
					out.push_back(inter(prev, cur));
				out.push_back(cur);
			} else if (pi) {
				out.push_back(inter(prev, cur));
			}
		}
		poly.swap(out);
	}
}

// --- Calcul des fragments (rasteriseur logiciel) ------------------------------------

inline void sample(Tex *t, float u, float v, float out[4])
{
	if (!t || (t->vram && !t->mirror_valid)) {
		out[0] = out[1] = out[2] = out[3] = t ? 0 : 1;
		return;
	}
	int x = (int)floorf(u), y = (int)floorf(v);
	if (t->wraps == GPU_REPEAT) x = ((x % t->lw) + t->lw) % t->lw;
	else x = x < 0 ? 0 : (x >= t->lw ? t->lw - 1 : x);
	if (t->wrapt == GPU_REPEAT) y = ((y % t->lh) + t->lh) % t->lh;
	else y = y < 0 ? 0 : (y >= t->lh ? t->lh - 1 : y);
	u32 p = *texel(*t, x, y);
	out[0] = (p >> 24) / 255.f;
	out[1] = ((p >> 16) & 0xff) / 255.f;
	out[2] = ((p >> 8) & 0xff) / 255.f;
	out[3] = (p & 0xff) / 255.f;
}

void shade(const FragParams &fp, const Vtx &v, float out[4])
{
	float s[4];
	switch (fp.fk) {
	case F_FLAT:
		memcpy(out, v.c, sizeof(float) * 4);
		return;
	case F_FLASHMAP:
		out[0] = v.c[0] * fp.opacity;
		out[1] = v.c[1] * fp.opacity;
		out[2] = v.c[2] * fp.opacity;
		out[3] = 1;
		return;
	case F_SIMPLECOLOR:
		sample(fp.tex0, v.u, v.v, s);
		for (int i = 0; i < 4; i++)
			out[i] = s[i] * v.c[i];
		return;
	case F_SIMPLEALPHA:
		sample(fp.tex0, v.u, v.v, out);
		out[3] *= v.c[3];
		return;
	case F_ALPHAUNI:
	case F_BLT:
		sample(fp.tex0, v.u, v.v, out);
		out[3] *= fp.opacity;
		return;
	case F_TRANS:
	case F_TRANSSIMPLE: {
		float o[4];
		sample(fp.tex0, v.u, v.v, s);
		sample(fp.tex1, v.u, v.v, o);
		for (int i = 0; i < 4; i++)
			out[i] = o[i] + (s[i] - o[i]) * fp.prog;
		return;
	}
	case F_SPRITE:
	case F_PLANE:
	case F_TILEMAP:
	case F_GRAY: {
		sample(fp.tex0, v.u, v.v, out);
		float gray = fp.fk == F_GRAY ? fp.prog : fp.tone[3];
		if (gray > 0) {
			float luma = out[0] * .299f + out[1] * .587f + out[2] * .114f;
			for (int i = 0; i < 3; i++)
				out[i] += (luma - out[i]) * gray;
		}
		if (fp.fk == F_GRAY)
			return;
		for (int i = 0; i < 3; i++)
			out[i] += fp.tone[i];
		out[3] *= fp.opacity;
		for (int i = 0; i < 3; i++)
			out[i] += (fp.color[i] - out[i]) * fp.color[3];
		if (fp.fk == F_PLANE)
			for (int i = 0; i < 3; i++)
				out[i] += (fp.flash[i] - out[i]) * fp.flash[3];
		for (int i = 0; i < 3; i++)
			out[i] = out[i] < 0 ? 0 : (out[i] > 1 ? 1 : out[i]);
		return;
	}
	default:
		sample(fp.tex0, v.u, v.v, out);
		return;
	}
}

inline float blend_factor(GLenum f, const float src[4], const float dst[4], int ch)
{
	switch (f) {
	case GL_ZERO: return 0;
	case GL_ONE: return 1;
	case GL_SRC_COLOR: return src[ch];
	case GL_ONE_MINUS_SRC_COLOR: return 1 - src[ch];
	case GL_DST_COLOR: return dst[ch];
	case GL_ONE_MINUS_DST_COLOR: return 1 - dst[ch];
	case GL_SRC_ALPHA: return src[3];
	case GL_ONE_MINUS_SRC_ALPHA: return 1 - src[3];
	case GL_DST_ALPHA: return dst[3];
	case GL_ONE_MINUS_DST_ALPHA: return 1 - dst[3];
	default: return 1;
	}
}

void cpu_triangle(Tex &target, const FragParams &fp, const Vtx &a, const Vtx &b, const Vtx &c)
{
	float minx = fminf(a.x, fminf(b.x, c.x)), maxx = fmaxf(a.x, fmaxf(b.x, c.x));
	float miny = fminf(a.y, fminf(b.y, c.y)), maxy = fmaxf(a.y, fmaxf(b.y, c.y));
	int x0 = (int)floorf(minx), x1 = (int)ceilf(maxx), y0 = (int)floorf(miny), y1 = (int)ceilf(maxy);
	if (x0 < 0) x0 = 0;
	if (y0 < 0) y0 = 0;
	if (x1 > target.lw) x1 = target.lw;
	if (y1 > target.lh) y1 = target.lh;
	float area = (b.x - a.x) * (c.y - a.y) - (b.y - a.y) * (c.x - a.x);
	if (fabsf(area) < 1e-6f)
		return;
	bool blend = blend_on || fp.force_blend;
	GLenum sr = fp.force_blend ? GL_SRC_ALPHA : bl_src_rgb, dr = fp.force_blend ? GL_ONE_MINUS_SRC_ALPHA : bl_dst_rgb;
	GLenum sa = fp.force_blend ? GL_ONE : bl_src_a, da = fp.force_blend ? GL_ONE_MINUS_SRC_ALPHA : bl_dst_a;
	for (int y = y0; y < y1; y++) {
		for (int x = x0; x < x1; x++) {
			float px = x + 0.5f, py = y + 0.5f;
			float w0 = ((b.x - px) * (c.y - py) - (b.y - py) * (c.x - px)) / area;
			float w1 = ((c.x - px) * (a.y - py) - (c.y - py) * (a.x - px)) / area;
			float w2 = 1 - w0 - w1;
			if (w0 < -1e-4f || w1 < -1e-4f || w2 < -1e-4f)
				continue;
			Vtx v;
			v.u = a.u * w0 + b.u * w1 + c.u * w2;
			v.v = a.v * w0 + b.v * w1 + c.v * w2;
			for (int i = 0; i < 4; i++)
				v.c[i] = a.c[i] * w0 + b.c[i] * w1 + c.c[i] * w2;
			float src[4];
			shade(fp, v, src);
			u32 *d = texel(target, x, y);
			float out[4];
			if (blend) {
				float dst[4] = { (*d >> 24) / 255.f, ((*d >> 16) & 0xff) / 255.f,
				                 ((*d >> 8) & 0xff) / 255.f, (*d & 0xff) / 255.f };
				for (int i = 0; i < 4; i++) {
					float fs = blend_factor(i < 3 ? sr : sa, src, dst, i);
					float fd = blend_factor(i < 3 ? dr : da, src, dst, i);
					float r = (bl_eq == GL_FUNC_SUBTRACT) ? src[i] * fs - dst[i] * fd
					        : (bl_eq == GL_FUNC_REVERSE_SUBTRACT) ? dst[i] * fd - src[i] * fs
					        : src[i] * fs + dst[i] * fd;
					out[i] = r < 0 ? 0 : (r > 1 ? 1 : r);
				}
			} else {
				memcpy(out, src, sizeof out);
			}
			*d = ((u32)(out[0] * 255.f + .5f) << 24) | ((u32)(out[1] * 255.f + .5f) << 16) |
			     ((u32)(out[2] * 255.f + .5f) << 8) | (u32)(out[3] * 255.f + .5f);
		}
	}
}

// --- GPU (citro3d) --------------------------------------------------------------------

inline u32 const_color(float r, float g, float b, float a)
{
	auto c = [](float f) { return (u32)((f < 0 ? 0 : (f > 1 ? 1 : f)) * 255.f + .5f); };
	return c(r) | (c(g) << 8) | (c(b) << 16) | (c(a) << 24);
}

GPU_BLENDFACTOR gpu_factor(GLenum f)
{
	switch (f) {
	case GL_ZERO: return GPU_ZERO;
	case GL_ONE: return GPU_ONE;
	case GL_SRC_COLOR: return GPU_SRC_COLOR;
	case GL_ONE_MINUS_SRC_COLOR: return GPU_ONE_MINUS_SRC_COLOR;
	case GL_DST_COLOR: return GPU_DST_COLOR;
	case GL_ONE_MINUS_DST_COLOR: return GPU_ONE_MINUS_DST_COLOR;
	case GL_SRC_ALPHA: return GPU_SRC_ALPHA;
	case GL_ONE_MINUS_SRC_ALPHA: return GPU_ONE_MINUS_SRC_ALPHA;
	case GL_DST_ALPHA: return GPU_DST_ALPHA;
	case GL_ONE_MINUS_DST_ALPHA: return GPU_ONE_MINUS_DST_ALPHA;
	default: return GPU_ONE;
	}
}

GPU_BLENDEQUATION gpu_eq(GLenum e)
{
	switch (e) {
	case GL_FUNC_SUBTRACT: return GPU_BLEND_SUBTRACT;
	case GL_FUNC_REVERSE_SUBTRACT: return GPU_BLEND_REVERSE_SUBTRACT;
	default: return GPU_BLEND_ADD;
	}
}

void tev_reset()
{
	for (int i = 0; i < 6; i++) {
		C3D_TexEnv *env = C3D_GetTexEnv(i);
		C3D_TexEnvInit(env);
	}
}

// Traduit un shader de pixels de mkxp-z en combineurs TEV. Retourne le nombre
// d'unités de texture utilisées.
void tev_setup(const FragParams &fp)
{
	tev_reset();
	C3D_TexEnv *e = C3D_GetTexEnv(0);
	int stage = 1;

	auto stage_env = [&]() { return C3D_GetTexEnv(stage++); };

	switch (fp.fk) {
	case F_FLAT:
		C3D_TexEnvSrc(e, C3D_Both, GPU_PRIMARY_COLOR, GPU_PRIMARY_COLOR, GPU_PRIMARY_COLOR);
		C3D_TexEnvFunc(e, C3D_Both, GPU_REPLACE);
		return;
	case F_FLASHMAP:
		C3D_TexEnvSrc(e, C3D_RGB, GPU_PRIMARY_COLOR, GPU_CONSTANT, GPU_PRIMARY_COLOR);
		C3D_TexEnvFunc(e, C3D_RGB, GPU_MODULATE);
		C3D_TexEnvSrc(e, C3D_Alpha, GPU_CONSTANT, GPU_CONSTANT, GPU_CONSTANT);
		C3D_TexEnvFunc(e, C3D_Alpha, GPU_REPLACE);
		C3D_TexEnvColor(e, const_color(fp.opacity, fp.opacity, fp.opacity, 1));
		return;
	case F_SIMPLECOLOR:
		C3D_TexEnvSrc(e, C3D_Both, GPU_TEXTURE0, GPU_PRIMARY_COLOR, GPU_PRIMARY_COLOR);
		C3D_TexEnvFunc(e, C3D_Both, GPU_MODULATE);
		return;
	case F_TRANS:
	case F_TRANSSIMPLE:
		// nouveau * prog + ancien * (1 - prog)
		C3D_TexEnvSrc(e, C3D_Both, GPU_TEXTURE0, GPU_TEXTURE1, GPU_CONSTANT);
		C3D_TexEnvOpRgb(e, GPU_TEVOP_RGB_SRC_COLOR, GPU_TEVOP_RGB_SRC_COLOR, GPU_TEVOP_RGB_SRC_ALPHA);
		C3D_TexEnvFunc(e, C3D_Both, GPU_INTERPOLATE);
		C3D_TexEnvColor(e, const_color(0, 0, 0, fp.prog));
		return;
	default:
		break;
	}

	// Texture, alpha multiplié par l'opacité (couleur primaire = (1,1,1,opacité)
	// ou couleur du sommet pour simpleAlpha).
	C3D_TexEnvSrc(e, C3D_RGB, GPU_TEXTURE0, GPU_TEXTURE0, GPU_TEXTURE0);
	C3D_TexEnvFunc(e, C3D_RGB, GPU_REPLACE);
	C3D_TexEnvSrc(e, C3D_Alpha, GPU_TEXTURE0, GPU_PRIMARY_COLOR, GPU_PRIMARY_COLOR);
	C3D_TexEnvFunc(e, C3D_Alpha, GPU_MODULATE);

	if (fp.fk != F_SPRITE && fp.fk != F_PLANE && fp.fk != F_TILEMAP)
		return;

	// Ton : partie positive ajoutée, partie négative soustraite (constantes 0..1).
	float pos[3], neg[3];
	bool has_pos = false, has_neg = false;
	for (int i = 0; i < 3; i++) {
		pos[i] = fp.tone[i] > 0 ? fp.tone[i] : 0;
		neg[i] = fp.tone[i] < 0 ? -fp.tone[i] : 0;
		has_pos |= pos[i] > 0;
		has_neg |= neg[i] > 0;
	}
	if (has_pos) {
		C3D_TexEnv *s = stage_env();
		C3D_TexEnvSrc(s, C3D_RGB, GPU_PREVIOUS, GPU_CONSTANT, GPU_CONSTANT);
		C3D_TexEnvFunc(s, C3D_RGB, GPU_ADD);
		C3D_TexEnvSrc(s, C3D_Alpha, GPU_PREVIOUS, GPU_PREVIOUS, GPU_PREVIOUS);
		C3D_TexEnvFunc(s, C3D_Alpha, GPU_REPLACE);
		C3D_TexEnvColor(s, const_color(pos[0], pos[1], pos[2], 0));
	}
	if (has_neg) {
		C3D_TexEnv *s = stage_env();
		C3D_TexEnvSrc(s, C3D_RGB, GPU_PREVIOUS, GPU_CONSTANT, GPU_CONSTANT);
		C3D_TexEnvFunc(s, C3D_RGB, GPU_SUBTRACT);
		C3D_TexEnvSrc(s, C3D_Alpha, GPU_PREVIOUS, GPU_PREVIOUS, GPU_PREVIOUS);
		C3D_TexEnvFunc(s, C3D_Alpha, GPU_REPLACE);
		C3D_TexEnvColor(s, const_color(neg[0], neg[1], neg[2], 0));
	}
	auto mix_const = [&](const float c[4]) {
		if (c[3] <= 0)
			return;
		C3D_TexEnv *s = stage_env();
		// constante * a + précédent * (1 - a)
		C3D_TexEnvSrc(s, C3D_RGB, GPU_CONSTANT, GPU_PREVIOUS, GPU_CONSTANT);
		C3D_TexEnvOpRgb(s, GPU_TEVOP_RGB_SRC_COLOR, GPU_TEVOP_RGB_SRC_COLOR, GPU_TEVOP_RGB_SRC_ALPHA);
		C3D_TexEnvFunc(s, C3D_RGB, GPU_INTERPOLATE);
		C3D_TexEnvSrc(s, C3D_Alpha, GPU_PREVIOUS, GPU_PREVIOUS, GPU_PREVIOUS);
		C3D_TexEnvFunc(s, C3D_Alpha, GPU_REPLACE);
		C3D_TexEnvColor(s, const_color(c[0], c[1], c[2], c[3]));
	};
	mix_const(fp.color);
	if (fp.fk == F_PLANE)
		mix_const(fp.flash);
}

// Position GPU (clip) d'un point exprimé en pixels du framebuffer cible.
void target_clip(bool screen, int tw, int th, float x, float y, float out[4])
{
	if (screen) {
		float in[4] = { x, y, clip_z, 1 };
		for (int r = 0; r < 4; r++)
			out[r] = screen_proj.r[r].x * in[0] + screen_proj.r[r].y * in[1] +
			         screen_proj.r[r].z * in[2] + screen_proj.r[r].w * in[3];
		return;
	}
	// Texture : la colonne mémoire x et la ligne mémoire y doivent recevoir le pixel.
	float nc = (2.f * x / tw - 1.f) * rt_sign_cols;  // axe NDC qui pilote les colonnes
	float nr = (2.f * y / th - 1.f) * rt_sign_rows;  // axe NDC qui pilote les lignes
	out[0] = rt_x_drives_cols ? nc : nr;
	out[1] = rt_x_drives_cols ? nr : nc;
	out[2] = -0.5f;  // le PICA200 garde 0 >= z >= -w
	out[3] = 1;
}

void gpu_draw(bool screen, Tex *target, const FragParams &fp, const std::vector<Vtx> &tris)
{
	frame_begin();
	int tw = screen ? SCREEN_W : target->pw, th = screen ? SCREEN_H : target->ph;
	if (screen) {
		C3D_FrameDrawOn(screen_rt);
	} else {
		if (!target->rt)
			target->rt = C3D_RenderTargetCreateFromTex(&target->tex, GPU_TEXFACE_2D, 0, -1);
		if (!target->rt)
			return;
		C3D_FrameDrawOn(target->rt);
		// Viewport en coordonnées du framebuffer (axes éventuellement permutés)
		if (rt_x_drives_cols)
			C3D_SetViewport(0, 0, target->pw, target->ph);
		else
			C3D_SetViewport(0, 0, target->ph, target->pw);
		target->gpu_used = true;
		target->mirror_valid = false;
	}

	tev_setup(fp);
	if (fp.tex0) {
		C3D_TexBind(0, &fp.tex0->tex);
		fp.tex0->gpu_used = true;
	}
	if (fp.tex1) {
		C3D_TexBind(1, &fp.tex1->tex);
		fp.tex1->gpu_used = true;
	}

	if (fp.force_blend)
		C3D_AlphaBlend(GPU_BLEND_ADD, GPU_BLEND_ADD, GPU_SRC_ALPHA, GPU_ONE_MINUS_SRC_ALPHA, GPU_ONE,
		               GPU_ONE_MINUS_SRC_ALPHA);
	else if (blend_on)
		C3D_AlphaBlend(gpu_eq(bl_eq), gpu_eq(bl_eq), gpu_factor(bl_src_rgb), gpu_factor(bl_dst_rgb),
		               gpu_factor(bl_src_a), gpu_factor(bl_dst_a));
	else
		C3D_AlphaBlend(GPU_BLEND_ADD, GPU_BLEND_ADD, GPU_ONE, GPU_ZERO, GPU_ONE, GPU_ZERO);

	float pw0 = fp.tex0 ? (float)fp.tex0->pw : 1, ph0 = fp.tex0 ? (float)fp.tex0->ph : 1;
	float pw1 = fp.tex1 ? (float)fp.tex1->pw : pw0, ph1 = fp.tex1 ? (float)fp.tex1->ph : ph0;

	C3D_ImmDrawBegin(GPU_TRIANGLES);
	for (const Vtx &v : tris) {
		float clip[4];
		target_clip(screen, tw, th, v.x, v.y, clip);
		C3D_ImmSendAttrib(clip[0], clip[1], clip[2], clip[3]);
		C3D_ImmSendAttrib(v.u / pw0, 1.f - v.v / ph0, 0, 0);
		C3D_ImmSendAttrib(v.c[0], v.c[1], v.c[2], v.c[3]);
		C3D_ImmSendAttrib(v.u / pw1, 1.f - v.v / ph1, 0, 0);
	}
	C3D_ImmDrawEnd();
}

// Détermine comment le GPU oriente le rendu dans une texture : on dessine trois
// petits carrés à des positions NDC connues puis on regarde où ils tombent en mémoire.
void selftest_orientation()
{
	Tex t;
	if (!tex_alloc(t, 64, 64, true)) {
		LOG("auto-test orientation : pas de VRAM\n");
		return;
	}
	t.rt = C3D_RenderTargetCreateFromTex(&t.tex, GPU_TEXFACE_2D, 0, -1);
	C3D_FrameBegin(0);
	C3D_FrameDrawOn(t.rt);
	C3D_SetViewport(0, 0, 64, 64);
	tev_reset();
	C3D_TexEnv *e = C3D_GetTexEnv(0);
	C3D_TexEnvSrc(e, C3D_Both, GPU_PRIMARY_COLOR, GPU_PRIMARY_COLOR, GPU_PRIMARY_COLOR);
	C3D_TexEnvFunc(e, C3D_Both, GPU_REPLACE);
	C3D_AlphaBlend(GPU_BLEND_ADD, GPU_BLEND_ADD, GPU_ONE, GPU_ZERO, GPU_ONE, GPU_ZERO);
	auto quad = [](float x0, float y0, float x1, float y1, float r, float g, float b) {
		float xs[6] = { x0, x1, x1, x0, x1, x0 }, ys[6] = { y0, y0, y1, y0, y1, y1 };
		C3D_ImmDrawBegin(GPU_TRIANGLES);
		for (int i = 0; i < 6; i++) {
			C3D_ImmSendAttrib(xs[i], ys[i], -0.5f, 1);
			C3D_ImmSendAttrib(0, 0, 0, 0);
			C3D_ImmSendAttrib(r, g, b, 1);
			C3D_ImmSendAttrib(0, 0, 0, 0);
		}
		C3D_ImmDrawEnd();
	};
	quad(-1, -1, -0.5f, -0.5f, 1, 0, 0);    // A : NDC (-, -)
	quad(0.5f, -1, 1, -0.5f, 0, 1, 0);      // B : NDC (+x, -y)
	quad(-1, 0.5f, -0.5f, 1, 0, 0, 1);      // C : NDC (-x, +y)
	C3D_FrameEnd(0);
	C3D_FrameBegin(0);
	C3D_FrameEnd(0);

	if (!cpu_access(t)) {
		tex_free(t);
		return;
	}
	float cx[3] = { 0 }, cy[3] = { 0 };
	int n[3] = { 0 };
	for (int y = 0; y < 64; y++)
		for (int x = 0; x < 64; x++) {
			u32 p = *texel(t, x, y);
			int r = p >> 24, g = (p >> 16) & 0xff, b = (p >> 8) & 0xff;
			int k = r > 128 ? 0 : (g > 128 ? 1 : (b > 128 ? 2 : -1));
			if (k >= 0) {
				cx[k] += x;
				cy[k] += y;
				n[k]++;
			}
		}
	if (!n[0] || !n[1] || !n[2]) {
		LOG("auto-test orientation : echec (A=%d B=%d C=%d), orientation par defaut\n", n[0], n[1], n[2]);
	} else {
		for (int k = 0; k < 3; k++) {
			cx[k] /= n[k];
			cy[k] /= n[k];
		}
		float dbx = cx[1] - cx[0], dby = cy[1] - cy[0];  // effet de +x NDC
		float dcx = cx[2] - cx[0], dcy = cy[2] - cy[0];  // effet de +y NDC
		if (fabsf(dbx) > fabsf(dby)) {
			rt_x_drives_cols = true;
			rt_sign_cols = dbx > 0 ? 1 : -1;
			rt_sign_rows = dcy > 0 ? 1 : -1;
		} else {
			rt_x_drives_cols = false;
			rt_sign_rows = dby > 0 ? 1 : -1;
			rt_sign_cols = dcx > 0 ? 1 : -1;
		}
		LOG("orientation des textures cibles : A(%.0f,%.0f) B(%.0f,%.0f) C(%.0f,%.0f) -> "
		    "x pilote les %s, signes colonnes %+.0f lignes %+.0f\n",
		    cx[0], cy[0], cx[1], cy[1], cx[2], cy[2], rt_x_drives_cols ? "colonnes" : "lignes",
		    rt_sign_cols, rt_sign_rows);
	}
	tex_free(t);
}

void c3d_init()
{
	if (c3d_ready)
		return;
	C3D_Init(C3D_DEFAULT_CMDBUF_SIZE * 4);
	screen_rt = C3D_RenderTargetCreate(SCREEN_H, SCREEN_W, GPU_RB_RGBA8, -1);
	C3D_RenderTargetSetOutput(screen_rt, GFX_TOP, GFX_LEFT,
	                          GX_TRANSFER_FLIP_VERT(0) | GX_TRANSFER_OUT_TILED(0) | GX_TRANSFER_RAW_COPY(0) |
	                          GX_TRANSFER_IN_FORMAT(GX_TRANSFER_FMT_RGBA8) |
	                          GX_TRANSFER_OUT_FORMAT(GX_TRANSFER_FMT_RGB8) |
	                          GX_TRANSFER_SCALING(GX_TRANSFER_SCALE_NO));
	Mtx_OrthoTilt(&screen_proj, 0.0f, SCREEN_W, SCREEN_H, 0.0f, 0.0f, 1.0f, true);

	vsh_dvlb = DVLB_ParseFile((u32 *)mkxp3ds_vshader_shbin, (u32)mkxp3ds_vshader_shbin_len);
	shaderProgramInit(&vsh_prog);
	shaderProgramSetVsh(&vsh_prog, &vsh_dvlb->DVLE[0]);
	C3D_BindProgram(&vsh_prog);

	C3D_AttrInfo *ai = C3D_GetAttrInfo();
	AttrInfo_Init(ai);
	AttrInfo_AddLoader(ai, 0, GPU_FLOAT, 4);  // position (clip)
	AttrInfo_AddLoader(ai, 1, GPU_FLOAT, 4);  // texcoord0
	AttrInfo_AddLoader(ai, 2, GPU_FLOAT, 4);  // couleur
	AttrInfo_AddLoader(ai, 3, GPU_FLOAT, 4);  // texcoord1
	C3D_DepthTest(false, GPU_ALWAYS, GPU_WRITE_COLOR);
	C3D_CullFace(GPU_CULL_NONE);

	c3d_ready = true;
	selftest_orientation();
	LOG("citro3d pret (VRAM libre : %lu Ko)\n", (unsigned long)(vramSpaceFree() / 1024));
}

// --- Appels de dessin -----------------------------------------------------------------

VKind vkind_of(const uint8_t *src)
{
	if (src == mkxp_shader_simple_vert) return V_SIMPLE;
	if (src == mkxp_shader_simpleColor_vert) return V_SIMPLECOLOR;
	if (src == mkxp_shader_sprite_vert) return V_SPRITE;
	if (src == mkxp_shader_simpleMatrix_vert) return V_MATRIX;
	if (src == mkxp_shader_tilemap_vert) return V_TILEMAP;
	if (src == mkxp_shader_minimal_vert) return V_MINIMAL;
	return V_OTHER;
}

FKind fkind_of(const uint8_t *src)
{
	if (src == mkxp_shader_simple_frag) return F_SIMPLE;
	if (src == mkxp_shader_simpleColor_frag) return F_SIMPLECOLOR;
	if (src == mkxp_shader_simpleAlpha_frag) return F_SIMPLEALPHA;
	if (src == mkxp_shader_simpleAlphaUni_frag) return F_ALPHAUNI;
	if (src == mkxp_shader_flatColor_frag) return F_FLAT;
	if (src == mkxp_shader_sprite_frag) return F_SPRITE;
	if (src == mkxp_shader_plane_frag) return F_PLANE;
	if (src == mkxp_shader_gray_frag) return F_GRAY;
	if (src == mkxp_shader_trans_frag) return F_TRANS;
	if (src == mkxp_shader_transSimple_frag) return F_TRANSSIMPLE;
	if (src == mkxp_shader_hue_frag) return F_HUE;
	if (src == mkxp_shader_bitmapBlit_frag) return F_BLT;
	if (src == mkxp_shader_tilemap_frag) return F_TILEMAP;
	if (src == mkxp_shader_flashMap_frag) return F_FLASHMAP;
	return F_OTHER;
}

float read_attr(const Attrib &a, const uint8_t *vert_base, int comp, float def)
{
	if (!a.enabled || comp >= a.size)
		return def;
	const uint8_t *p = vert_base + a.offset;
	switch (a.type) {
	case GL_FLOAT: return ((const float *)p)[comp];
	case GL_UNSIGNED_BYTE: return ((const uint8_t *)p)[comp] / 255.f;
	case GL_SHORT: return ((const int16_t *)p)[comp];
	case GL_UNSIGNED_SHORT: return ((const uint16_t *)p)[comp];
	default: return def;
	}
}

void draw_elements(GLenum mode, GLsizei count, GLenum type, uintptr_t offset)
{
	if (!c3d_ready || mode != GL_TRIANGLES || count <= 0)
		return;
	mkxp3ds_gl_draws++;
	auto pit = programs.find(cur_program);
	if (pit == programs.end())
		return;
	const Program &prog = pit->second;

	// Cible
	bool screen = cur_fbo == 0;
	Tex *target = nullptr;
	if (!screen) {
		auto f = fbos.find(cur_fbo);
		target = f != fbos.end() ? tex_get(f->second) : nullptr;
		if (!target)
			return;
	}
	int tgt_w = screen ? SCREEN_W : target->lw, tgt_h = screen ? SCREEN_H : target->lh;

	// Paramètres du fragment
	FragParams fp;
	fp.fk = prog.fk;
	switch (fp.fk) {
	case F_TRANS:
	case F_TRANSSIMPLE:
		fp.tex0 = sampler_tex(prog, "currentScene");
		fp.tex1 = sampler_tex(prog, "frozenScene");
		fp.prog = uniform1(prog, "prog", 1);
		break;
	case F_BLT:
		fp.tex0 = sampler_tex(prog, "source");
		fp.opacity = uniform1(prog, "opacity", 1);
		fp.force_blend = true;
		break;
	case F_FLAT:
	case F_FLASHMAP:
		fp.opacity = uniform1(prog, "alpha", 1);
		break;
	case F_GRAY:
		fp.tex0 = sampler_tex(prog, "texture");
		fp.prog = uniform1(prog, "gray", 0);
		break;
	case F_ALPHAUNI:
		fp.tex0 = sampler_tex(prog, "texture");
		fp.opacity = uniform1(prog, "alpha", 1);
		break;
	default:
		fp.tex0 = sampler_tex(prog, "texture");
		fp.opacity = uniform1(prog, "opacity", 1);
		uniform4(prog, "color", fp.color, 0, 0, 0, 0);
		uniform4(prog, "tone", fp.tone, 0, 0, 0, 0);
		uniform4(prog, "flash", fp.flash, 0, 0, 0, 0);
		break;
	}
	float flat[4];
	if (fp.fk == F_FLAT)
		uniform4(prog, "color", flat, 1, 1, 1, 1);

	// Uniforms de sommets
	static const float ident[16] = { 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1 };
	const float *proj = uniform(prog, "projMat");
	const float *mat = prog.vk == V_SPRITE ? uniform(prog, "spriteMat")
	                 : prog.vk == V_MATRIX ? uniform(prog, "matrix") : nullptr;
	float tr[4], tsi[4];
	uniform4(prog, "translation", tr, 0, 0, 0, 0);
	uniform4(prog, "texSizeInv", tsi, 1, 1, 0, 0);
	if (!proj)
		proj = ident;
	int aniIndex = (int)uniform1(prog, "aniIndex", 0);
	const float *atFrames = uniform(prog, "atFrames");

	// Indices
	auto ib = buffers.find(element_buffer);
	if (ib == buffers.end())
		return;
	const std::vector<uint8_t> &idx = ib->second.data;
	int isize = type == GL_UNSIGNED_INT ? 4 : (type == GL_UNSIGNED_BYTE ? 1 : 2);
	if (offset + (size_t)count * isize > idx.size())
		return;

	const float lw0 = fp.tex0 ? fp.tex0->lw : 1, lh0 = fp.tex0 ? fp.tex0->lh : 1;

	std::vector<Vtx> tris;
	tris.reserve(count);
	std::vector<Vtx> poly;
	float cx0 = 0, cy0 = 0, cx1 = tgt_w, cy1 = tgt_h;
	if (scissor_on) {
		// Scissor GL : y vers le haut pour le framebuffer 0, lignes logiques sinon
		float sy0 = screen ? tgt_h - (sc_y + sc_h) : sc_y;
		cx0 = fmaxf(cx0, sc_x);
		cy0 = fmaxf(cy0, sy0);
		cx1 = fminf(cx1, sc_x + sc_w);
		cy1 = fminf(cy1, sy0 + sc_h);
	}

	for (GLsizei i = 0; i + 2 < count; i += 3) {
		Vtx tri[3];
		for (int k = 0; k < 3; k++) {
			size_t o = offset + (size_t)(i + k) * isize;
			uint32_t vi = isize == 4 ? *(const uint32_t *)&idx[o]
			            : isize == 2 ? *(const uint16_t *)&idx[o] : idx[o];
			const Attrib &ap = attribs[0];
			auto vb = buffers.find(ap.buffer);
			if (vb == buffers.end())
				return;
			const uint8_t *base = vb->second.data.data() + (size_t)vi * ap.stride;
			if ((size_t)vi * ap.stride + ap.offset + 8 > vb->second.data.size())
				return;
			float pos[4] = { read_attr(ap, base, 0, 0), read_attr(ap, base, 1, 0), 0, 1 };
			float tc[2] = { read_attr(attribs[1], base, 0, 0), read_attr(attribs[1], base, 1, 0) };
			Vtx &v = tri[k];
			v.c[0] = read_attr(attribs[2], base, 0, 1);
			v.c[1] = read_attr(attribs[2], base, 1, 1);
			v.c[2] = read_attr(attribs[2], base, 2, 1);
			v.c[3] = read_attr(attribs[2], base, 3, 1);
			if (fp.fk == F_FLAT)
				memcpy(v.c, flat, sizeof flat);
			else if (fp.fk != F_SIMPLECOLOR && fp.fk != F_SIMPLEALPHA && fp.fk != F_FLASHMAP) {
				// Pas de couleur de sommet dans ces shaders : (1,1,1,opacité) pour le GPU
				v.c[0] = v.c[1] = v.c[2] = 1;
				v.c[3] = (fp.fk == F_SIMPLE || fp.fk == F_GRAY || fp.fk == F_HUE || fp.fk == F_OTHER)
				       ? 1 : fp.opacity;
			}

			// Shader de sommets reproduit sur le CPU
			if (prog.vk == V_TILEMAP && atFrames) {
				const float autotileH = 4 * 32, atAreaW = 3 * 32, atAreaH = autotileH * 7;
				int atIndex = (int)(tc[1] / autotileH);
				if (atIndex < 0) atIndex = 0;
				if (atIndex > 6) atIndex = 6;
				int pred = (tc[0] <= atAreaW && tc[1] <= atAreaH) ? 1 : 0;
				int frames = (int)atFrames[atIndex];
				int frame = frames > 0 ? aniIndex % frames : 0;
				int row = frame / 8, col = frame - 8 * row;
				tc[0] += 3 * 32 * col * pred;
				tc[1] += 32 * row * pred;
			}
			if (prog.vk == V_SIMPLE || prog.vk == V_SIMPLECOLOR || prog.vk == V_TILEMAP) {
				pos[0] += tr[0];
				pos[1] += tr[1];
			}
			float tmp[4], clip[4];
			if (mat) {
				mat4_mul_vec(mat, pos, tmp);
				mat4_mul_vec(proj, tmp, clip);
			} else {
				mat4_mul_vec(proj, pos, clip);
			}
			float nx = clip[0] / clip[3], ny = clip[1] / clip[3];
			v.x = vp_x + (nx + 1) * 0.5f * vp_w;
			float row_gl = vp_y + (ny + 1) * 0.5f * vp_h;  // ligne GL (0 en bas pour l'écran)
			v.y = screen ? tgt_h - row_gl : row_gl;
			v.u = tc[0] * tsi[0] * lw0;
			v.v = tc[1] * tsi[1] * lh0;
		}
		poly.assign(tri, tri + 3);
		clip_poly(poly, cx0, cy0, cx1, cy1);
		for (size_t k = 1; k + 1 < poly.size(); k++) {
			tris.push_back(poly[0]);
			tris.push_back(poly[k]);
			tris.push_back(poly[k + 1]);
		}
	}
	if (tris.empty())
		return;

	// GPU si la cible est l'écran ou une grande texture (déplacée en VRAM) ;
	// rasteriseur logiciel sinon.
	bool use_gpu = screen;
	if (!screen && target->lw * target->lh >= GPU_TARGET_MIN_AREA)
		use_gpu = tex_to_vram(*target);
	if (!screen && !use_gpu && target->vram)
		use_gpu = true;

	if (use_gpu) {
		// Une texture lue par le GPU doit avoir son cache CPU vidé.
		gpu_draw(screen, target, fp, tris);
	} else {
		bool pending = target->gpu_used || (fp.tex0 && fp.tex0->gpu_used) || (fp.tex1 && fp.tex1->gpu_used);
		if (pending)
			gpu_finish();
		if (!cpu_access(*target) || (fp.tex0 && !cpu_access(*fp.tex0)) || (fp.tex1 && !cpu_access(*fp.tex1)))
			return;
		for (size_t k = 0; k + 2 < tris.size(); k += 3)
			cpu_triangle(*target, fp, tris[k], tris[k + 1], tris[k + 2]);
		cpu_commit(*target);
		if (fp.tex0 && fp.tex0 != target)
			cpu_release(*fp.tex0);
		if (fp.tex1 && fp.tex1 != target)
			cpu_release(*fp.tex1);
	}
}

// --- Fonctions GL -----------------------------------------------------------------------

GLenum APIENTRY GetError(void) { return GL_NO_ERROR; }
void APIENTRY ClearColor(GLclampf r, GLclampf g, GLclampf b, GLclampf a)
{
	clear_col[0] = r;
	clear_col[1] = g;
	clear_col[2] = b;
	clear_col[3] = a;
}

void APIENTRY Clear(GLbitfield mask)
{
	if (!(mask & GL_COLOR_BUFFER_BIT) || !c3d_ready)
		return;
	bool screen = cur_fbo == 0;
	Tex *target = nullptr;
	if (!screen) {
		auto f = fbos.find(cur_fbo);
		target = f != fbos.end() ? tex_get(f->second) : nullptr;
		if (!target)
			return;
	}
	int w = screen ? SCREEN_W : target->lw, h = screen ? SCREEN_H : target->lh;
	int x0 = 0, y0 = 0, x1 = w, y1 = h;
	if (scissor_on) {
		int sy0 = screen ? h - (sc_y + sc_h) : sc_y;
		x0 = sc_x > 0 ? sc_x : 0;
		y0 = sy0 > 0 ? sy0 : 0;
		x1 = sc_x + sc_w < w ? sc_x + sc_w : w;
		y1 = sy0 + sc_h < h ? sy0 + sc_h : h;
	}
	if (x1 <= x0 || y1 <= y0)
		return;

	bool gpu = screen || (target && target->vram);
	if (gpu) {
		FragParams fp;
		fp.fk = F_FLAT;
		std::vector<Vtx> tris;
		Vtx c[4];
		float xs[4] = { (float)x0, (float)x1, (float)x1, (float)x0 }, ys[4] = { (float)y0, (float)y0, (float)y1, (float)y1 };
		for (int i = 0; i < 4; i++) {
			c[i].x = xs[i];
			c[i].y = ys[i];
			c[i].u = c[i].v = 0;
			memcpy(c[i].c, clear_col, sizeof clear_col);
		}
		tris = { c[0], c[1], c[2], c[0], c[2], c[3] };
		bool saved = blend_on;
		blend_on = false;
		gpu_draw(screen, target, fp, tris);
		blend_on = saved;
	} else {
		if (target->gpu_used)
			gpu_finish();
		uint8_t px[4] = { (uint8_t)(clear_col[0] * 255 + .5f), (uint8_t)(clear_col[1] * 255 + .5f),
		                  (uint8_t)(clear_col[2] * 255 + .5f), (uint8_t)(clear_col[3] * 255 + .5f) };
		u32 v = pack_rgba(px);
		for (int y = y0; y < y1; y++)
			for (int x = x0; x < x1; x++)
				*texel(*target, x, y) = v;
		C3D_TexFlush(&target->tex);
	}
}

const GLubyte *APIENTRY GetString(GLenum name)
{
	switch (name) {
	case GL_VENDOR: return (const GLubyte *)"mkxp-z-3ds";
	case GL_RENDERER: return (const GLubyte *)"PICA200 (citro3d)";
	case GL_VERSION: return (const GLubyte *)"OpenGL ES 2.0 mkxp-z-3ds";
	case GL_SHADING_LANGUAGE_VERSION: return (const GLubyte *)"OpenGL ES GLSL ES 1.00";
	case GL_EXTENSIONS: return (const GLubyte *)"GL_EXT_unpack_subimage";
	default: return (const GLubyte *)"";
	}
}

void APIENTRY GetIntegerv(GLenum pname, GLint *params)
{
	switch (pname) {
	case GL_MAX_TEXTURE_SIZE: *params = TEX_MAX; break;
	case GL_MAX_TEXTURE_IMAGE_UNITS: *params = 3; break;
	case GL_VIEWPORT: params[0] = vp_x; params[1] = vp_y; params[2] = vp_w; params[3] = vp_h; break;
	default: *params = 0; break;
	}
}

void APIENTRY PixelStorei(GLenum pname, GLint param)
{
	if (pname == GL_UNPACK_ROW_LENGTH)
		unpack_row_length = param;
}

void APIENTRY ReadPixels(GLint x, GLint y, GLsizei w, GLsizei h, GLenum format, GLenum, GLvoid *pixels)
{
	if (!pixels || w <= 0 || h <= 0)
		return;
	memset(pixels, 0, (size_t)w * h * 4);
	auto f = fbos.find(cur_fbo);
	Tex *t = (cur_fbo && f != fbos.end()) ? tex_get(f->second) : nullptr;
	if (!t)
		return;
	if (t->gpu_used || in_frame)
		gpu_finish();
	if (!cpu_access(*t))
		return;
	uint8_t *out = (uint8_t *)pixels;
	for (int r = 0; r < h; r++)
		for (int c = 0; c < w; c++) {
			int col = x + c, row = y + r;
			uint8_t *d = out + ((size_t)r * w + c) * 4;
			if (col < 0 || row < 0 || col >= t->lw || row >= t->lh)
				continue;
			u32 p = *texel(*t, col, row);
			uint8_t rgba[4] = { (uint8_t)(p >> 24), (uint8_t)(p >> 16), (uint8_t)(p >> 8), (uint8_t)p };
			if (format == GL_BGRA_EXT) {
				d[0] = rgba[2]; d[1] = rgba[1]; d[2] = rgba[0]; d[3] = rgba[3];
			} else {
				memcpy(d, rgba, 4);
			}
		}
	cpu_release(*t);
}

void APIENTRY Enable(GLenum cap)
{
	if (cap == GL_BLEND) blend_on = true;
	else if (cap == GL_SCISSOR_TEST) scissor_on = true;
}
void APIENTRY Disable(GLenum cap)
{
	if (cap == GL_BLEND) blend_on = false;
	else if (cap == GL_SCISSOR_TEST) scissor_on = false;
}
void APIENTRY Scissor(GLint x, GLint y, GLsizei w, GLsizei h) { sc_x = x; sc_y = y; sc_w = w; sc_h = h; }
void APIENTRY Viewport(GLint x, GLint y, GLsizei w, GLsizei h) { vp_x = x; vp_y = y; vp_w = w; vp_h = h; }
void APIENTRY BlendFunc(GLenum s, GLenum d) { bl_src_rgb = bl_src_a = s; bl_dst_rgb = bl_dst_a = d; }
void APIENTRY BlendFuncSeparate(GLenum sr, GLenum dr, GLenum sa, GLenum da)
{
	bl_src_rgb = sr; bl_dst_rgb = dr; bl_src_a = sa; bl_dst_a = da;
}
void APIENTRY BlendEquation(GLenum e) { bl_eq = e; }
void APIENTRY DrawElements(GLenum mode, GLsizei count, GLenum type, const GLvoid *indices)
{
	draw_elements(mode, count, type, (uintptr_t)indices);
}

void APIENTRY GenObjects(GLsizei n, GLuint *ids) { for (GLsizei i = 0; i < n; i++) ids[i] = next_id++; }
void APIENTRY DeleteTextures(GLsizei n, const GLuint *ids)
{
	for (GLsizei i = 0; i < n; i++) {
		auto it = textures.find(ids[i]);
		if (it == textures.end())
			continue;
		if (it->second.gpu_used)
			gpu_finish();
		tex_free(it->second);
		textures.erase(it);
	}
}
void APIENTRY BindTexture(GLenum, GLuint id) { bound_tex[active_unit] = id; }

void upload(Tex &t, int x, int y, int w, int h, GLenum format, const uint8_t *data)
{
	if (t.gpu_used)
		gpu_finish();
	if (!cpu_access(t))
		return;
	int stride = (unpack_row_length > 0 ? unpack_row_length : w) * 4;
	bool bgra = format == GL_BGRA_EXT;
	for (int r = 0; r < h; r++) {
		int row = y + r;
		if (row < 0 || row >= t.lh)
			continue;
		const uint8_t *src = data + (size_t)r * stride;
		for (int c = 0; c < w; c++) {
			int col = x + c;
			if (col < 0 || col >= t.lw)
				continue;
			const uint8_t *s = src + c * 4;
			uint8_t px[4] = { bgra ? s[2] : s[0], s[1], bgra ? s[0] : s[2], s[3] };
			*texel(t, col, row) = pack_rgba(px);
		}
	}
	cpu_commit(t);
}

void APIENTRY TexImage2D(GLenum, GLint, GLint, GLsizei w, GLsizei h, GLint, GLenum format, GLenum,
                         const GLvoid *data)
{
	if (!c3d_ready)
		return;
	Tex &t = textures[bound_tex[active_unit]];
	if (!t.alloc || t.lw != w || t.lh != h) {
		// Une texture déjà en VRAM (cible de rendu) y reste.
		bool vram = t.vram;
		if (!tex_alloc(t, w, h, vram) && !tex_alloc(t, w, h, false))
			return;
	} else if (!data) {
		if (t.gpu_used)
			gpu_finish();
		if (cpu_access(t)) {
			memset(t.vram ? (void *)t.mirror : t.tex.data, 0, t.tex.size);
			cpu_commit(t);
		}
	}
	if (data)
		upload(t, 0, 0, w, h, format, (const uint8_t *)data);
}

void APIENTRY TexSubImage2D(GLenum, GLint, GLint x, GLint y, GLsizei w, GLsizei h, GLenum format, GLenum,
                            const GLvoid *data)
{
	Tex *t = tex_get(bound_tex[active_unit]);
	if (t && data)
		upload(*t, x, y, w, h, format, (const uint8_t *)data);
}

void APIENTRY TexParameteri(GLenum, GLenum pname, GLint param)
{
	Tex &t = textures[bound_tex[active_unit]];
	switch (pname) {
	case GL_TEXTURE_MIN_FILTER: t.minf = param == GL_LINEAR ? GPU_LINEAR : GPU_NEAREST; break;
	case GL_TEXTURE_MAG_FILTER: t.magf = param == GL_LINEAR ? GPU_LINEAR : GPU_NEAREST; break;
	case GL_TEXTURE_WRAP_S: t.wraps = param == GL_REPEAT ? GPU_REPEAT : GPU_CLAMP_TO_EDGE; break;
	case GL_TEXTURE_WRAP_T: t.wrapt = param == GL_REPEAT ? GPU_REPEAT : GPU_CLAMP_TO_EDGE; break;
	default: return;
	}
	if (t.alloc) {
		C3D_TexSetFilter(&t.tex, t.magf, t.minf);
		C3D_TexSetWrap(&t.tex, t.wraps, t.wrapt);
	}
}
void APIENTRY ActiveTexture(GLenum unit) { active_unit = (int)(unit - GL_TEXTURE0) & 3; if (active_unit > 2) active_unit = 2; }
void APIENTRY GenerateMipmap(GLenum) {}
void APIENTRY GenerateTextureMipmap(GLuint) {}

void APIENTRY BindBuffer(GLenum target, GLuint id)
{
	if (target == GL_ELEMENT_ARRAY_BUFFER) element_buffer = id;
	else array_buffer = id;
}
void APIENTRY DeleteBuffers(GLsizei n, const GLuint *ids) { for (GLsizei i = 0; i < n; i++) buffers.erase(ids[i]); }
void APIENTRY BufferData(GLenum target, GLsizeiptr size, const GLvoid *data, GLenum)
{
	Buffer &b = buffers[target == GL_ELEMENT_ARRAY_BUFFER ? element_buffer : array_buffer];
	b.data.resize(size);
	if (data)
		memcpy(b.data.data(), data, size);
}
void APIENTRY BufferSubData(GLenum target, GLintptr off, GLsizeiptr size, const GLvoid *data)
{
	Buffer &b = buffers[target == GL_ELEMENT_ARRAY_BUFFER ? element_buffer : array_buffer];
	if ((size_t)(off + size) > b.data.size())
		b.data.resize(off + size);
	memcpy(b.data.data() + off, data, size);
}

GLuint APIENTRY CreateShader(GLenum type)
{
	GLuint id = next_id++;
	shaders[id].vert = type == GL_VERTEX_SHADER;
	return id;
}
GLuint APIENTRY CreateProgram(void) { GLuint id = next_id++; programs[id]; return id; }
void APIENTRY DeleteShader(GLuint id) { shaders.erase(id); }
void APIENTRY DeleteProgram(GLuint id) { programs.erase(id); }
void APIENTRY ShaderSource(GLuint id, GLsizei count, const GLchar *const *strings, const GLint *)
{
	// Le dernier morceau est le corps du shader (tableau mkxp_shader_*).
	if (count > 0) {
		Shader &s = shaders[id];
		const uint8_t *body = (const uint8_t *)strings[count - 1];
		s.kind = s.vert ? (int)vkind_of(body) : (int)fkind_of(body);
	}
}
void APIENTRY CompileShader(GLuint) {}
void APIENTRY AttachShader(GLuint p, GLuint s)
{
	Program &prog = programs[p];
	auto it = shaders.find(s);
	if (it == shaders.end())
		return;
	if (it->second.vert) {
		prog.vs = s;
		prog.vk = (VKind)it->second.kind;
	} else {
		prog.fs = s;
		prog.fk = (FKind)it->second.kind;
	}
}
void APIENTRY GetShaderiv(GLuint, GLenum pname, GLint *params) { *params = pname == GL_COMPILE_STATUS ? GL_TRUE : 0; }
void APIENTRY GetInfoLog(GLuint, GLsizei bufSize, GLsizei *length, GLchar *log)
{
	if (length) *length = 0;
	if (log && bufSize > 0) log[0] = 0;
}
void APIENTRY UseProgram(GLuint p) { cur_program = p; }
void APIENTRY LinkProgram(GLuint) {}
void APIENTRY GetProgramiv(GLuint, GLenum pname, GLint *params) { *params = pname == GL_LINK_STATUS ? GL_TRUE : 0; }

GLint APIENTRY GetUniformLocation(GLuint program, const GLchar *name)
{
	Program &p = programs[program];
	auto it = p.uniforms.find(name);
	if (it != p.uniforms.end())
		return it->second;
	GLint id = next_uniform++;
	p.uniforms[name] = id;
	return id;
}
void set_uniform(GLint loc, const float *v, int n)
{
	if (loc < 0)
		return;
	std::vector<float> &u = uniform_values[loc];
	u.assign(v, v + n);
}
void APIENTRY Uniform1f(GLint l, GLfloat a) { set_uniform(l, &a, 1); }
void APIENTRY Uniform2f(GLint l, GLfloat a, GLfloat b) { float v[2] = { a, b }; set_uniform(l, v, 2); }
void APIENTRY Uniform4f(GLint l, GLfloat a, GLfloat b, GLfloat c, GLfloat d) { float v[4] = { a, b, c, d }; set_uniform(l, v, 4); }
void APIENTRY Uniform1i(GLint l, GLint a) { float f = (float)a; set_uniform(l, &f, 1); }
void APIENTRY Uniform1iv(GLint l, GLsizei n, const GLint *a)
{
	std::vector<float> v(a, a + n);
	set_uniform(l, v.data(), n);
}
void APIENTRY UniformMatrix4fv(GLint l, GLsizei n, GLboolean, const GLfloat *v) { set_uniform(l, v, 16 * n); }

void APIENTRY BindAttribLocation(GLuint, GLuint, const GLchar *) {}
void APIENTRY EnableVertexAttribArray(GLuint i) { if (i < 4) attribs[i].enabled = true; }
void APIENTRY DisableVertexAttribArray(GLuint i) { if (i < 4) attribs[i].enabled = false; }
void APIENTRY VertexAttribPointer(GLuint i, GLint size, GLenum type, GLboolean, GLsizei stride, const GLvoid *ptr)
{
	if (i >= 4)
		return;
	Attrib &a = attribs[i];
	a.size = size;
	a.type = type;
	a.stride = stride;
	a.offset = (uintptr_t)ptr;
	a.buffer = array_buffer;
}

void APIENTRY ReleaseShaderCompiler(void) {}
void APIENTRY BindFramebuffer(GLenum, GLuint id) { cur_fbo = id; }
void APIENTRY DeleteFramebuffers(GLsizei n, const GLuint *ids) { for (GLsizei i = 0; i < n; i++) fbos.erase(ids[i]); }
void APIENTRY FramebufferTexture2D(GLenum, GLenum, GLenum, GLuint tex, GLint) { fbos[cur_fbo] = tex; }

struct Entry { const char *name; void *fn; };
const Entry table[] = {
#define E(n, f) { "gl" #n, (void *)&f }
	E(GetError, GetError), E(ClearColor, ClearColor), E(Clear, Clear),
	E(GetString, GetString), E(GetIntegerv, GetIntegerv), E(PixelStorei, PixelStorei),
	E(ReadPixels, ReadPixels), E(Enable, Enable), E(Disable, Disable),
	E(Scissor, Scissor), E(Viewport, Viewport), E(BlendFunc, BlendFunc),
	E(BlendFuncSeparate, BlendFuncSeparate), E(BlendEquation, BlendEquation),
	E(DrawElements, DrawElements),
	E(GenTextures, GenObjects), E(DeleteTextures, DeleteTextures), E(BindTexture, BindTexture),
	E(TexImage2D, TexImage2D), E(TexSubImage2D, TexSubImage2D), E(TexParameteri, TexParameteri),
	E(ActiveTexture, ActiveTexture), E(GenerateMipmap, GenerateMipmap),
	E(GenerateTextureMipmap, GenerateTextureMipmap),
	E(GenBuffers, GenObjects), E(DeleteBuffers, DeleteBuffers), E(BindBuffer, BindBuffer),
	E(BufferData, BufferData), E(BufferSubData, BufferSubData),
	E(CreateShader, CreateShader), E(DeleteShader, DeleteShader), E(ShaderSource, ShaderSource),
	E(CompileShader, CompileShader), E(AttachShader, AttachShader), E(GetShaderiv, GetShaderiv),
	E(GetShaderInfoLog, GetInfoLog), E(CreateProgram, CreateProgram), E(DeleteProgram, DeleteProgram),
	E(UseProgram, UseProgram), E(LinkProgram, LinkProgram), E(GetProgramiv, GetProgramiv),
	E(GetProgramInfoLog, GetInfoLog), E(GetUniformLocation, GetUniformLocation),
	E(Uniform1f, Uniform1f), E(Uniform2f, Uniform2f), E(Uniform4f, Uniform4f),
	E(Uniform1i, Uniform1i), E(Uniform1iv, Uniform1iv), E(UniformMatrix4fv, UniformMatrix4fv),
	E(BindAttribLocation, BindAttribLocation), E(EnableVertexAttribArray, EnableVertexAttribArray),
	E(DisableVertexAttribArray, DisableVertexAttribArray), E(VertexAttribPointer, VertexAttribPointer),
	E(ReleaseShaderCompiler, ReleaseShaderCompiler),
	E(GenFramebuffers, GenObjects), E(DeleteFramebuffers, DeleteFramebuffers),
	E(BindFramebuffer, BindFramebuffer), E(FramebufferTexture2D, FramebufferTexture2D),
#undef E
};

} // namespace

extern "C" void *mkxp3ds_GL_GetProcAddress(const char *proc)
{
	c3d_init();
	for (const Entry &e : table)
		if (!strcmp(e.name, proc))
			return e.fn;
	return nullptr;
}

extern "C" void mkxp3ds_GL_SwapWindow(struct SDL_Window *)
{
	// Fin de l'image : citro3d envoie le framebuffer de l'écran du haut à l'affichage.
	if (!c3d_ready)
		return;
	if (in_frame) {
		C3D_FrameEnd(0);
		in_frame = false;
	}
	for (auto &kv : textures)
		kv.second.gpu_used = false;
}
