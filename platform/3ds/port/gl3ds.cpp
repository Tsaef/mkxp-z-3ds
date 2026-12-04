// Couche "OpenGL ES 2.0" de mkxp-z pour la 3DS.
// mkxp-z appelle OpenGL via une table de pointeurs remplie par SDL_GL_GetProcAddress
// (display/gl/gl-fun.cpp). On fournit ces fonctions nous-mêmes.
//
// Phase A : implémentations neutres (aucun rendu) pour faire tourner les scripts du
// jeu. Phase B : rendu réel avec citro3d (textures, FBO -> render targets, shaders
// GLSL -> combineurs TEV).

#include <SDL_opengl.h>
#include <stdio.h>
#include <string.h>
#include <map>
#include <string>

#include "mkxp3ds.h"

namespace {

GLuint next_id = 1;
std::map<std::string, GLint> uniform_ids;

GLenum APIENTRY GetError(void) { return GL_NO_ERROR; }
void APIENTRY ClearColor(GLclampf, GLclampf, GLclampf, GLclampf) {}
void APIENTRY Clear(GLbitfield) {}

const GLubyte *APIENTRY GetString(GLenum name)
{
	switch (name) {
	case GL_VENDOR: return (const GLubyte *)"mkxp-z-3ds";
	case GL_RENDERER: return (const GLubyte *)"PICA200 (citro3d)";
	case GL_VERSION: return (const GLubyte *)"OpenGL ES 2.0 mkxp-z-3ds";
	case GL_SHADING_LANGUAGE_VERSION: return (const GLubyte *)"OpenGL ES GLSL ES 1.00";
	case GL_EXTENSIONS: return (const GLubyte *)"GL_OES_vertex_array_object GL_EXT_unpack_subimage";
	default: return (const GLubyte *)"";
	}
}

void APIENTRY GetIntegerv(GLenum pname, GLint *params)
{
	switch (pname) {
	case GL_MAX_TEXTURE_SIZE: *params = 1024; break;
	case GL_MAX_TEXTURE_IMAGE_UNITS: *params = 3; break;
	case GL_VIEWPORT: params[0] = params[1] = 0; params[2] = 400; params[3] = 240; break;
	default: *params = 0; break;
	}
}

void APIENTRY PixelStorei(GLenum, GLint) {}
void APIENTRY ReadPixels(GLint, GLint, GLsizei w, GLsizei h, GLenum, GLenum, GLvoid *pixels)
{
	if (pixels && w > 0 && h > 0)
		memset(pixels, 0, (size_t)w * h * 4);
}
void APIENTRY Enable(GLenum) {}
void APIENTRY Disable(GLenum) {}
void APIENTRY Scissor(GLint, GLint, GLsizei, GLsizei) {}
void APIENTRY Viewport(GLint, GLint, GLsizei, GLsizei) {}
void APIENTRY BlendFunc(GLenum, GLenum) {}
void APIENTRY BlendFuncSeparate(GLenum, GLenum, GLenum, GLenum) {}
void APIENTRY BlendEquation(GLenum) {}
void APIENTRY DrawElements(GLenum, GLsizei, GLenum, const GLvoid *) {}

void APIENTRY GenObjects(GLsizei n, GLuint *ids) { for (GLsizei i = 0; i < n; i++) ids[i] = next_id++; }
void APIENTRY DeleteObjects(GLsizei, const GLuint *) {}
void APIENTRY BindTexture(GLenum, GLuint) {}
void APIENTRY TexImage2D(GLenum, GLint, GLint, GLsizei, GLsizei, GLint, GLenum, GLenum, const GLvoid *) {}
void APIENTRY TexSubImage2D(GLenum, GLint, GLint, GLint, GLsizei, GLsizei, GLenum, GLenum, const GLvoid *) {}
void APIENTRY TexParameteri(GLenum, GLenum, GLint) {}
void APIENTRY ActiveTexture(GLenum) {}
void APIENTRY GenerateMipmap(GLenum) {}
void APIENTRY GenerateTextureMipmap(GLuint) {}

void APIENTRY BindBuffer(GLenum, GLuint) {}
void APIENTRY BufferData(GLenum, GLsizeiptr, const GLvoid *, GLenum) {}
void APIENTRY BufferSubData(GLenum, GLintptr, GLsizeiptr, const GLvoid *) {}

GLuint APIENTRY CreateObject(GLenum) { return next_id++; }
GLuint APIENTRY CreateProgram(void) { return next_id++; }
void APIENTRY DeleteObject(GLuint) {}
void APIENTRY ShaderSource(GLuint, GLsizei, const GLchar *const *, const GLint *) {}
void APIENTRY CompileShader(GLuint) {}
void APIENTRY AttachShader(GLuint, GLuint) {}
void APIENTRY GetShaderiv(GLuint, GLenum pname, GLint *params)
{
	*params = (pname == GL_COMPILE_STATUS) ? GL_TRUE : 0;
}
void APIENTRY GetInfoLog(GLuint, GLsizei bufSize, GLsizei *length, GLchar *log)
{
	if (length) *length = 0;
	if (log && bufSize > 0) log[0] = 0;
}
void APIENTRY UseProgram(GLuint) {}
void APIENTRY LinkProgram(GLuint) {}
void APIENTRY GetProgramiv(GLuint, GLenum pname, GLint *params)
{
	*params = (pname == GL_LINK_STATUS) ? GL_TRUE : 0;
}

GLint APIENTRY GetUniformLocation(GLuint program, const GLchar *name)
{
	std::string key = std::to_string(program) + ":" + name;
	auto it = uniform_ids.find(key);
	if (it != uniform_ids.end())
		return it->second;
	GLint id = (GLint)uniform_ids.size();
	uniform_ids[key] = id;
	return id;
}
void APIENTRY Uniform1f(GLint, GLfloat) {}
void APIENTRY Uniform2f(GLint, GLfloat, GLfloat) {}
void APIENTRY Uniform4f(GLint, GLfloat, GLfloat, GLfloat, GLfloat) {}
void APIENTRY Uniform1i(GLint, GLint) {}
void APIENTRY Uniform1iv(GLint, GLsizei, const GLint *) {}
void APIENTRY UniformMatrix4fv(GLint, GLsizei, GLboolean, const GLfloat *) {}

void APIENTRY BindAttribLocation(GLuint, GLuint, const GLchar *) {}
void APIENTRY EnableVertexAttribArray(GLuint) {}
void APIENTRY DisableVertexAttribArray(GLuint) {}
void APIENTRY VertexAttribPointer(GLuint, GLint, GLenum, GLboolean, GLsizei, const GLvoid *) {}

void APIENTRY ReleaseShaderCompiler(void) {}
void APIENTRY BindFramebuffer(GLenum, GLuint) {}
void APIENTRY FramebufferTexture2D(GLenum, GLenum, GLenum, GLuint, GLint) {}
void APIENTRY BindVertexArray(GLuint) {}

struct Entry { const char *name; void *fn; };
const Entry table[] = {
#define E(n, f) { "gl" #n, (void *)&f }
	E(GetError, GetError), E(ClearColor, ClearColor), E(Clear, Clear),
	E(GetString, GetString), E(GetIntegerv, GetIntegerv), E(PixelStorei, PixelStorei),
	E(ReadPixels, ReadPixels), E(Enable, Enable), E(Disable, Disable),
	E(Scissor, Scissor), E(Viewport, Viewport), E(BlendFunc, BlendFunc),
	E(BlendFuncSeparate, BlendFuncSeparate), E(BlendEquation, BlendEquation),
	E(DrawElements, DrawElements),
	E(GenTextures, GenObjects), E(DeleteTextures, DeleteObjects), E(BindTexture, BindTexture),
	E(TexImage2D, TexImage2D), E(TexSubImage2D, TexSubImage2D), E(TexParameteri, TexParameteri),
	E(ActiveTexture, ActiveTexture), E(GenerateMipmap, GenerateMipmap),
	E(GenerateTextureMipmap, GenerateTextureMipmap),
	E(GenBuffers, GenObjects), E(DeleteBuffers, DeleteObjects), E(BindBuffer, BindBuffer),
	E(BufferData, BufferData), E(BufferSubData, BufferSubData),
	E(CreateShader, CreateObject), E(DeleteShader, DeleteObject), E(ShaderSource, ShaderSource),
	E(CompileShader, CompileShader), E(AttachShader, AttachShader), E(GetShaderiv, GetShaderiv),
	E(GetShaderInfoLog, GetInfoLog), E(CreateProgram, CreateProgram), E(DeleteProgram, DeleteObject),
	E(UseProgram, UseProgram), E(LinkProgram, LinkProgram), E(GetProgramiv, GetProgramiv),
	E(GetProgramInfoLog, GetInfoLog), E(GetUniformLocation, GetUniformLocation),
	E(Uniform1f, Uniform1f), E(Uniform2f, Uniform2f), E(Uniform4f, Uniform4f),
	E(Uniform1i, Uniform1i), E(Uniform1iv, Uniform1iv), E(UniformMatrix4fv, UniformMatrix4fv),
	E(BindAttribLocation, BindAttribLocation), E(EnableVertexAttribArray, EnableVertexAttribArray),
	E(DisableVertexAttribArray, DisableVertexAttribArray), E(VertexAttribPointer, VertexAttribPointer),
	E(ReleaseShaderCompiler, ReleaseShaderCompiler),
	E(GenFramebuffers, GenObjects), E(DeleteFramebuffers, DeleteObjects),
	E(BindFramebuffer, BindFramebuffer), E(FramebufferTexture2D, FramebufferTexture2D),
	E(GenVertexArraysOES, GenObjects), E(DeleteVertexArraysOES, DeleteObjects),
	E(BindVertexArrayOES, BindVertexArray),
#undef E
};

} // namespace

extern "C" void *mkxp3ds_GL_GetProcAddress(const char *proc)
{
	for (const Entry &e : table)
		if (!strcmp(e.name, proc))
			return e.fn;
	return nullptr;
}

extern "C" void mkxp3ds_GL_SwapWindow(struct SDL_Window *)
{
	// Phase B : présentation de l'image (citro3d) sur l'écran du haut.
}
