// MarmaladeSkies: audio-reactive 3D GLSL sky visualizer for Tribes 1.40 (AfterHope 1.41 exe).
//
// Features:
//  - Hooks Sky::render via its vtable slot (0x0065f7a0 -> 0x004d8570), chaining with prior
//    Sky::render hooks and preserving compatibility with stock skies, StarFix140, and xSky.
//  - Captures Windows audio via WASAPI loopback (excluding Tribes.exe's own SFX on
//    supported Windows builds, with automatic fallback to 48 kHz autoconverted
//    system loopback and automatic default-device switch recovery).
//  - Runs a precomputed-table 1024-point FFT + framerate-independent AGC + pre-AGC beat
//    detector (only re-running FFT when new audio arrives) and uploads a 512x2
//    Shadertoy-compatible audio texture (row 0 = FFT spectrum, row 1 = waveform), plus
//    band levels (uBass/uMid/uTreble/uEnergy/uBeat) and double-accumulated audio clocks
//    (uBassTime/uMidTime/uTrebleTime/uBeatTime).
//  - Reconstructs exact world-space camera rays from TS::Camera (fTCW, fWs, fWc, fNearDist)
//    so 3D sky shaders track yaw, pitch, roll, and sniper zoom seamlessly.
//  - 4-slot 16-bit half-float HDR ping-pong FBOs (GL_RGBA16F, 1024x1024, fallback GL_RGBA8)
//    so both outgoing and incoming feedback shaders animate live during crossfades, with
//    conformal stereographic dome, seamless mirrored cube, or screen-space projection.
//  - Reads Tribes' live fog/haze color (surface + 0x30) into uHazeColor for natural horizon
//    blending, and supports MarmaladeSkies::SetHaze(r, g, b) / ResetHaze().
//  - Smooth preset crossfading (default 2.0s) with exact alpha math and GL_CONSTANT_ALPHA
//    blending across 3D, feedback, and Shadertoy shaders.
//  - Direct Shadertoy compatibility: drop any `void mainImage(out vec4, in vec2)` audio
//    shader into plugins\MarmaladeSkies\ and it compiles under GLSL 330 compatibility
//    (2D Shadertoy shaders automatically project onto the 3D sky dome).
//  - Renders 3D skies at most gSkyRate times a second into a screen-resolution image with a
//    small border, and reprojects it onto the live camera every game frame.
//
// Commands are registered in addCommands() and documented in README.md. Settings load from
// plugins\MarmaladeSkies.ini.

#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <gl/GL.h>
#include <ctype.h>
#include <float.h>
#include <limits.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <algorithm>
#include <map>
#include <sstream>
#include <string>
#include <vector>

#include "audio.h"

#pragma comment(lib, "opengl32.lib")

static const char* VERSION = "0.8.2";

// ---------------------------------------------------------------------------------------
// Tribes 1.40 addresses (AfterHope 1.41 exe, image base 0x400000).

static void** const CONSOLE = (void**)0x006e284c;
static void** const ENDFRAME_SLOT = (void**)0x00660c64;   // SimGame::endFrame vtable slot
static void** const SKY_RENDER_SLOT = (void**)0x0065f7a0;       // Sky::render vtable slot
static void* const SKY_RENDER_ORIG = (void*)0x004d8570;         // Sky::render
static void** const PLANET_RENDER_SLOT = (void**)0x0065ccb0;    // Planet::PlanetRenderImage::render vtable slot
static void* const PLANET_RENDER_ORIG = (void*)0x004aa740;      // Planet::PlanetRenderImage::render
static void** const LENSFLARE_RENDER_SLOT = (void**)0x0065cccc; // Planet::LensFlare::render vtable slot
static void* const LENSFLARE_RENDER_ORIG = (void*)0x004a9880;   // Planet::LensFlare::render
static void* const SET_DEPTH_MODE = (void*)0x00423390;          // OpenGL GFXSurface vtable +0x144
static void* const SET_HAZE_COLOR = (void*)0x004207c0;          // GFXSurface::setHazeColor(float rgb[3])
static void* const PLANET_PROCESS_QUERY = (void*)0x004ab4c0;    // Planet::processQuery (vtable +0x24)

typedef void(__cdecl* PrintFn)(void* console, int level, const char* format, ...);
typedef void(__stdcall* SetVariableFn)(const char* name, const char* value);
typedef const char*(__cdecl* CommandFn)(void* console, int id, int argc, const char** argv);
typedef void(__thiscall* AddCommandFn)(void* console, int id, const char* name, CommandFn fn, int priv);
typedef void(__thiscall* SkyRenderFn)(void* self, void* rc);
typedef void(__thiscall* SetHazeColorFn)(void* surface, const float* rgb);

static const PrintFn consolePrintf = (PrintFn)0x00403a10;
static const SetVariableFn setVariable = (SetVariableFn)0x00403310;
static const AddCommandFn addCommand = (AddCommandFn)0x00403600;
static const SetHazeColorFn setSurfaceHazeColor = (SetHazeColorFn)SET_HAZE_COLOR;

static HMODULE gDllModule = NULL;

static bool isSupportedTribesExe() {
	static const BYTE expectedSky[10] = { 0x83, 0xec, 0x1c, 0x56, 0x8b, 0xf1, 0x80, 0x7e, 0x40, 0x00 };
	static const BYTE expectedDepth[4] = { 0x8b, 0x44, 0x24, 0x04 };
	if ((DWORD)GetModuleHandleA(NULL) != 0x400000) return false;
	if (memcmp(SKY_RENDER_ORIG, expectedSky, sizeof(expectedSky)) != 0) return false;
	if (memcmp(SET_DEPTH_MODE, expectedDepth, sizeof(expectedDepth)) != 0) return false;
	return true;
}

static bool hasExpectedPlanetRender() {
	static const BYTE expectedPlanet[10] = { 0x81, 0xec, 0xd8, 0x00, 0x00, 0x00, 0x53, 0x55, 0x56, 0x57 };
	return memcmp(PLANET_RENDER_ORIG, expectedPlanet, sizeof(expectedPlanet)) == 0;
}

static bool hasExpectedLensFlareRender() {
	static const BYTE expectedFlare[10] = { 0x64, 0xa1, 0x00, 0x00, 0x00, 0x00, 0x6a, 0xff, 0x68, 0xfb };
	return memcmp(LENSFLARE_RENDER_ORIG, expectedFlare, sizeof(expectedFlare)) == 0;
}

static void print(const char* fmt, const char* a = "", const char* b = "") {
#ifdef MARMALADE_TEST
	fprintf(stderr, fmt, a, b);
	fputc('\n', stderr);
#else
	if (*CONSOLE)
		consolePrintf(*CONSOLE, 1, fmt, a, b);
#endif
}

// ---------------------------------------------------------------------------------------
// Minimal OpenGL 2.0 + FBO + Half-Float + BlendColor extension loader.

#ifndef GL_FRAGMENT_SHADER
#define GL_FRAGMENT_SHADER                0x8B30
#define GL_VERTEX_SHADER                  0x8B31
#define GL_COMPILE_STATUS                 0x8B81
#define GL_LINK_STATUS                    0x8B82
#define GL_INFO_LOG_LENGTH                0x8B84
#define GL_ACTIVE_UNIFORMS                0x8B86
#define GL_CURRENT_PROGRAM                0x8B8D
#define GL_FLOAT_VEC2                     0x8B50
#define GL_FLOAT_VEC3                     0x8B51
#define GL_TEXTURE0                       0x84C0
#define GL_TEXTURE1                       0x84C1
#define GL_ACTIVE_TEXTURE                 0x84E0
#define GL_CLAMP_TO_EDGE                  0x812F
#define GL_MIRRORED_REPEAT                0x8370
#define GL_FRAMEBUFFER                    0x8D40
#define GL_FRAMEBUFFER_BINDING            0x8CA6
#define GL_COLOR_ATTACHMENT0              0x8CE0
#define GL_FRAMEBUFFER_COMPLETE           0x8CD5
#endif
#ifndef GL_RGBA16F
#define GL_RGBA16F                        0x881A
#define GL_RGBA32F                        0x8814
#define GL_HALF_FLOAT                     0x140B
#endif
#ifndef GL_CONSTANT_ALPHA
#define GL_CONSTANT_ALPHA                 0x8003
#define GL_ONE_MINUS_CONSTANT_ALPHA       0x8004
#define GL_BLEND_COLOR                    0x8005
#endif
#ifndef GL_PIXEL_PACK_BUFFER
#define GL_PIXEL_PACK_BUFFER              0x88EB
#define GL_PIXEL_PACK_BUFFER_BINDING      0x88ED
#define GL_STREAM_READ                    0x88E1
#define GL_TEXTURE_3D                     0x806F
#define GL_TEXTURE_BINDING_3D             0x806A
#define GL_RGBA16                         0x805B
#define GL_TIME_ELAPSED                   0x88BF
#define GL_QUERY_COUNTER_BITS             0x8864
#define GL_CURRENT_QUERY                  0x8865
#define GL_QUERY_RESULT                   0x8866
#define GL_QUERY_RESULT_AVAILABLE         0x8867
#endif

typedef char GLchar;
typedef GLuint(APIENTRY* PFNGLCREATESHADERPROC)(GLenum);
typedef void(APIENTRY* PFNGLSHADERSOURCEPROC)(GLuint, GLsizei, const GLchar**, const GLint*);
typedef void(APIENTRY* PFNGLCOMPILESHADERPROC)(GLuint);
typedef void(APIENTRY* PFNGLGETSHADERIVPROC)(GLuint, GLenum, GLint*);
typedef void(APIENTRY* PFNGLGETSHADERINFOLOGPROC)(GLuint, GLsizei, GLsizei*, GLchar*);
typedef void(APIENTRY* PFNGLDELETESHADERPROC)(GLuint);
typedef GLuint(APIENTRY* PFNGLCREATEPROGRAMPROC)(void);
typedef void(APIENTRY* PFNGLATTACHSHADERPROC)(GLuint, GLuint);
typedef void(APIENTRY* PFNGLLINKPROGRAMPROC)(GLuint);
typedef void(APIENTRY* PFNGLGETPROGRAMIVPROC)(GLuint, GLenum, GLint*);
typedef void(APIENTRY* PFNGLGETPROGRAMINFOLOGPROC)(GLuint, GLsizei, GLsizei*, GLchar*);
typedef void(APIENTRY* PFNGLUSEPROGRAMPROC)(GLuint);
typedef void(APIENTRY* PFNGLDELETEPROGRAMPROC)(GLuint);
typedef GLint(APIENTRY* PFNGLGETUNIFORMLOCATIONPROC)(GLuint, const GLchar*);
typedef void(APIENTRY* PFNGLGETACTIVEUNIFORMPROC)(GLuint, GLuint, GLsizei, GLsizei*, GLint*, GLenum*, GLchar*);
typedef void(APIENTRY* PFNGLUNIFORM1FPROC)(GLint, GLfloat);
typedef void(APIENTRY* PFNGLUNIFORM1IPROC)(GLint, GLint);
typedef void(APIENTRY* PFNGLUNIFORM2FPROC)(GLint, GLfloat, GLfloat);
typedef void(APIENTRY* PFNGLUNIFORM3FPROC)(GLint, GLfloat, GLfloat, GLfloat);
typedef void(APIENTRY* PFNGLUNIFORM4FPROC)(GLint, GLfloat, GLfloat, GLfloat, GLfloat);
typedef void(APIENTRY* PFNGLUNIFORM3FVPROC)(GLint, GLsizei, const GLfloat*);
typedef void(APIENTRY* PFNGLACTIVETEXTUREPROC)(GLenum);
typedef void(APIENTRY* PFNGLBLENDCOLORPROC)(GLclampf, GLclampf, GLclampf, GLclampf);
typedef void(APIENTRY* PFNGLGENFRAMEBUFFERSPROC)(GLsizei, GLuint*);
typedef void(APIENTRY* PFNGLBINDFRAMEBUFFERPROC)(GLenum, GLuint);
typedef void(APIENTRY* PFNGLFRAMEBUFFERTEXTURE2DPROC)(GLenum, GLenum, GLenum, GLuint, GLint);
typedef GLenum(APIENTRY* PFNGLCHECKFRAMEBUFFERSTATUSPROC)(GLenum);
typedef void(APIENTRY* PFNGLDELETEFRAMEBUFFERSPROC)(GLsizei, const GLuint*);
typedef void(APIENTRY* PFNGLGENBUFFERSPROC)(GLsizei, GLuint*);
typedef void(APIENTRY* PFNGLBINDBUFFERPROC)(GLenum, GLuint);
typedef void(APIENTRY* PFNGLBUFFERDATAPROC)(GLenum, ptrdiff_t, const void*, GLenum);
typedef void(APIENTRY* PFNGLGETBUFFERSUBDATAPROC)(GLenum, ptrdiff_t, ptrdiff_t, void*);
typedef void(APIENTRY* PFNGLTEXIMAGE3DPROC)(GLenum, GLint, GLint, GLsizei, GLsizei, GLsizei, GLint, GLenum, GLenum, const void*);
typedef void(APIENTRY* PFNGLCOPYTEXSUBIMAGE3DPROC)(GLenum, GLint, GLint, GLint, GLint, GLint, GLint, GLsizei, GLsizei);
typedef void(APIENTRY* PFNGLGENQUERIESPROC)(GLsizei, GLuint*);
typedef void(APIENTRY* PFNGLBEGINQUERYPROC)(GLenum, GLuint);
typedef void(APIENTRY* PFNGLENDQUERYPROC)(GLenum);
typedef void(APIENTRY* PFNGLGETQUERYIVPROC)(GLenum, GLenum, GLint*);
typedef void(APIENTRY* PFNGLGETQUERYOBJECTIVPROC)(GLuint, GLenum, GLint*);

struct GLFuncs {
	PFNGLCREATESHADERPROC glCreateShader;
	PFNGLSHADERSOURCEPROC glShaderSource;
	PFNGLCOMPILESHADERPROC glCompileShader;
	PFNGLGETSHADERIVPROC glGetShaderiv;
	PFNGLGETSHADERINFOLOGPROC glGetShaderInfoLog;
	PFNGLDELETESHADERPROC glDeleteShader;
	PFNGLCREATEPROGRAMPROC glCreateProgram;
	PFNGLATTACHSHADERPROC glAttachShader;
	PFNGLLINKPROGRAMPROC glLinkProgram;
	PFNGLGETPROGRAMIVPROC glGetProgramiv;
	PFNGLGETPROGRAMINFOLOGPROC glGetProgramInfoLog;
	PFNGLUSEPROGRAMPROC glUseProgram;
	PFNGLDELETEPROGRAMPROC glDeleteProgram;
	PFNGLGETUNIFORMLOCATIONPROC glGetUniformLocation;
	PFNGLGETACTIVEUNIFORMPROC glGetActiveUniform;
	PFNGLUNIFORM1FPROC glUniform1f;
	PFNGLUNIFORM1IPROC glUniform1i;
	PFNGLUNIFORM2FPROC glUniform2f;
	PFNGLUNIFORM3FPROC glUniform3f;
	PFNGLUNIFORM4FPROC glUniform4f;
	PFNGLUNIFORM3FVPROC glUniform3fv;
	PFNGLACTIVETEXTUREPROC glActiveTexture;
	PFNGLBLENDCOLORPROC glBlendColor;
	PFNGLGENFRAMEBUFFERSPROC glGenFramebuffers;
	PFNGLBINDFRAMEBUFFERPROC glBindFramebuffer;
	PFNGLFRAMEBUFFERTEXTURE2DPROC glFramebufferTexture2D;
	PFNGLCHECKFRAMEBUFFERSTATUSPROC glCheckFramebufferStatus;
	PFNGLDELETEFRAMEBUFFERSPROC glDeleteFramebuffers;
	PFNGLGENBUFFERSPROC glGenBuffers;
	PFNGLBINDBUFFERPROC glBindBuffer;
	PFNGLBUFFERDATAPROC glBufferData;
	PFNGLGETBUFFERSUBDATAPROC glGetBufferSubData;
	PFNGLTEXIMAGE3DPROC glTexImage3D;
	PFNGLCOPYTEXSUBIMAGE3DPROC glCopyTexSubImage3D;
	PFNGLGENQUERIESPROC glGenQueries;
	PFNGLBEGINQUERYPROC glBeginQuery;
	PFNGLENDQUERYPROC glEndQuery;
	PFNGLGETQUERYIVPROC glGetQueryiv;
	PFNGLGETQUERYOBJECTIVPROC glGetQueryObjectiv;
	bool hasShaders;
	bool hasFbo;
	bool hasPbo;
	bool hasNoise; // the shared noise texture can be made (see bakeNoise)
	bool hasShapes; // the shape maps can be made (see useShapes)
	bool hasTimer; // GPU timer queries
};

static GLFuncs glfn;

static PROC validGLProc(PROC proc) {
	const ULONG_PTR value = (ULONG_PTR)proc;
	return value <= 3 || value == (ULONG_PTR)-1 ? NULL : proc;
}

static PROC getGLProc(const char* name, const char* alternate = NULL) {
	PROC proc = validGLProc(wglGetProcAddress(name));
	if (!proc && alternate) proc = validGLProc(wglGetProcAddress(alternate));
	return proc;
}

static bool loadGLFuncs() {
	memset(&glfn, 0, sizeof(glfn));
#define LOAD_GL(name, type) glfn.name = (type)getGLProc(#name)
	LOAD_GL(glCreateShader, PFNGLCREATESHADERPROC);
	LOAD_GL(glShaderSource, PFNGLSHADERSOURCEPROC);
	LOAD_GL(glCompileShader, PFNGLCOMPILESHADERPROC);
	LOAD_GL(glGetShaderiv, PFNGLGETSHADERIVPROC);
	LOAD_GL(glGetShaderInfoLog, PFNGLGETSHADERINFOLOGPROC);
	LOAD_GL(glDeleteShader, PFNGLDELETESHADERPROC);
	LOAD_GL(glCreateProgram, PFNGLCREATEPROGRAMPROC);
	LOAD_GL(glAttachShader, PFNGLATTACHSHADERPROC);
	LOAD_GL(glLinkProgram, PFNGLLINKPROGRAMPROC);
	LOAD_GL(glGetProgramiv, PFNGLGETPROGRAMIVPROC);
	LOAD_GL(glGetProgramInfoLog, PFNGLGETPROGRAMINFOLOGPROC);
	LOAD_GL(glUseProgram, PFNGLUSEPROGRAMPROC);
	LOAD_GL(glDeleteProgram, PFNGLDELETEPROGRAMPROC);
	LOAD_GL(glGetUniformLocation, PFNGLGETUNIFORMLOCATIONPROC);
	LOAD_GL(glGetActiveUniform, PFNGLGETACTIVEUNIFORMPROC);
	LOAD_GL(glUniform1f, PFNGLUNIFORM1FPROC);
	LOAD_GL(glUniform1i, PFNGLUNIFORM1IPROC);
	LOAD_GL(glUniform2f, PFNGLUNIFORM2FPROC);
	LOAD_GL(glUniform3f, PFNGLUNIFORM3FPROC);
	LOAD_GL(glUniform4f, PFNGLUNIFORM4FPROC);
	LOAD_GL(glUniform3fv, PFNGLUNIFORM3FVPROC);
	LOAD_GL(glActiveTexture, PFNGLACTIVETEXTUREPROC);
	LOAD_GL(glGenBuffers, PFNGLGENBUFFERSPROC);
	LOAD_GL(glBindBuffer, PFNGLBINDBUFFERPROC);
	LOAD_GL(glBufferData, PFNGLBUFFERDATAPROC);
	LOAD_GL(glGetBufferSubData, PFNGLGETBUFFERSUBDATAPROC);
	LOAD_GL(glTexImage3D, PFNGLTEXIMAGE3DPROC);
	LOAD_GL(glCopyTexSubImage3D, PFNGLCOPYTEXSUBIMAGE3DPROC);
	LOAD_GL(glGenQueries, PFNGLGENQUERIESPROC);
	LOAD_GL(glBeginQuery, PFNGLBEGINQUERYPROC);
	LOAD_GL(glEndQuery, PFNGLENDQUERYPROC);
	LOAD_GL(glGetQueryiv, PFNGLGETQUERYIVPROC);
	LOAD_GL(glGetQueryObjectiv, PFNGLGETQUERYOBJECTIVPROC);

#define LOAD_GL_EXT(name, type) glfn.name = (type)getGLProc(#name, #name "EXT")
	LOAD_GL_EXT(glBlendColor, PFNGLBLENDCOLORPROC);
	LOAD_GL_EXT(glGenFramebuffers, PFNGLGENFRAMEBUFFERSPROC);
	LOAD_GL_EXT(glBindFramebuffer, PFNGLBINDFRAMEBUFFERPROC);
	LOAD_GL_EXT(glFramebufferTexture2D, PFNGLFRAMEBUFFERTEXTURE2DPROC);
	LOAD_GL_EXT(glCheckFramebufferStatus, PFNGLCHECKFRAMEBUFFERSTATUSPROC);
	LOAD_GL_EXT(glDeleteFramebuffers, PFNGLDELETEFRAMEBUFFERSPROC);
#undef LOAD_GL_EXT
#undef LOAD_GL

	glfn.hasShaders = glfn.glCreateShader && glfn.glShaderSource && glfn.glCompileShader &&
		glfn.glGetShaderiv && glfn.glGetShaderInfoLog && glfn.glDeleteShader &&
		glfn.glCreateProgram && glfn.glAttachShader && glfn.glLinkProgram &&
		glfn.glGetProgramiv && glfn.glGetProgramInfoLog && glfn.glUseProgram &&
		glfn.glDeleteProgram && glfn.glGetUniformLocation && glfn.glUniform1f &&
		glfn.glUniform1i && glfn.glUniform2f && glfn.glUniform3f && glfn.glActiveTexture;

	glfn.hasFbo = glfn.hasShaders && glfn.glGenFramebuffers && glfn.glBindFramebuffer &&
		glfn.glFramebufferTexture2D && glfn.glCheckFramebufferStatus && glfn.glDeleteFramebuffers;

	glfn.hasPbo = glfn.hasFbo && glfn.glGenBuffers && glfn.glBindBuffer && glfn.glBufferData &&
		glfn.glGetBufferSubData;

	glfn.hasNoise = glfn.hasFbo && glfn.glTexImage3D && glfn.glCopyTexSubImage3D;
	glfn.hasShapes = glfn.hasFbo;

	// GL_TIME_ELAPSED came with OpenGL 3.3 or ARB_timer_query; without it the drivers leave a zero counter size.
	GLint timerBits = 0;
	if (glfn.glGenQueries && glfn.glBeginQuery && glfn.glEndQuery && glfn.glGetQueryiv && glfn.glGetQueryObjectiv) {
		const char* ext = (const char*)glGetString(GL_EXTENSIONS);
		if (ext && strstr(ext, "GL_ARB_timer_query")) glfn.glGetQueryiv(GL_TIME_ELAPSED, GL_QUERY_COUNTER_BITS, &timerBits);
	}
	glfn.hasTimer = timerBits > 0;

	return glfn.hasShaders;
}

// ---------------------------------------------------------------------------------------
// Built-in shaders (GLSL 120 & GLSL 330 compatibility vertex shaders, projection shader,
// Shadertoy wrapper, and built-in fallback).

static const char* VERTEX_SHADER_120_SRC =
"#version 120\n"
"uniform vec3 uCamForward;\n"
"uniform vec3 uCamRight;\n"
"uniform vec3 uCamUp;\n"
"varying vec2 vUv;\n"
"varying vec2 vNdc;\n"
"varying vec3 vRay;\n"
"void main() {\n"
"    vUv = gl_Vertex.xy * 0.5 + 0.5;\n"
"    vNdc = gl_Vertex.xy;\n"
"    vRay = uCamForward + vNdc.x * uCamRight + vNdc.y * uCamUp;\n"
"    gl_Position = vec4(gl_Vertex.xy, 0.0, 1.0);\n"
"}\n";

static const char* VERTEX_SHADER_330_SRC =
"#version 330 compatibility\n"
"uniform vec3 uCamForward;\n"
"uniform vec3 uCamRight;\n"
"uniform vec3 uCamUp;\n"
"out vec2 vUv;\n"
"out vec2 vNdc;\n"
"out vec3 vRay;\n"
"void main() {\n"
"    vUv = gl_Vertex.xy * 0.5 + 0.5;\n"
"    vNdc = gl_Vertex.xy;\n"
"    vRay = uCamForward + vNdc.x * uCamRight + vNdc.y * uCamUp;\n"
"    gl_Position = vec4(gl_Vertex.xy, 0.0, 1.0);\n"
"}\n";

// Preamble prepended to Shadertoy-format shaders (those defining `mainImage(`).
static const char* SHADERTOY_UNIFORMS =
"uniform float iTime;\n"
"uniform float iTimeDelta;\n"
"uniform int iFrame;\n"
"uniform vec3 iResolution;\n"
"uniform vec4 iMouse;\n"
"uniform vec4 iDate;\n"
"uniform float iSampleRate;\n"
"uniform vec3 iChannelResolution[4];\n"
"uniform sampler2D iChannel0;\n"
"uniform float uBass, uMid, uTreble, uEnergy, uBeat;\n"
"uniform float uBassTime, uMidTime, uTrebleTime, uBeatTime;\n"
"uniform vec3 uHazeColor;\n"
"uniform float uHorizonBlend;\n"
"uniform float uAlpha;\n"
"uniform vec3 uCamForward, uCamRight, uCamUp;\n"
"in vec2 vUv;\n"
"in vec2 vNdc;\n"
"in vec3 vRay;\n";

static const std::string SHADERTOY_HEADER_SRC =
	std::string("#version 330 compatibility\n") + SHADERTOY_UNIFORMS;

static const char* SHADERTOY_FOOTER_SRC =
"\nvoid main() {\n"
"    vec4 _msOut = vec4(0.0, 0.0, 0.0, 1.0);\n"
"    mainImage(_msOut, gl_FragCoord.xy);\n"
"    gl_FragColor = vec4(_msOut.rgb, uAlpha);\n"
"}\n";

// Use the same angular warp in both directions. Concentrate texels near the
// selected heading without cropping the sides or repeating the center behind us.
#define SKY_WARP "const vec2 skyScale = vec2(2.25, 4.5);\n" \
                 "const float skyRange = atan(2.25 * 3.141592654);\n"
static const char* SKY_RAY_SRC =
SKY_WARP
"vec3 msSkyRay(vec2 uv) {\n"
"    vec2 a = tan((2.0 * uv - 1.0) * skyRange) / skyScale;\n"
"    return vec3(sin(a.x)*cos(a.y), sin(a.y), -cos(a.x)*cos(a.y));\n"
"}\n";

// Projects a 2D HDR feedback or 2D Shadertoy FBO onto the 3D sky with conformal
// stereographic dome, seamless mirrored kaleidoscope cube, or screen-space projection
// + optional ACES tonemapping (HDR only) + horizon fog blend.
static const char* PROJECT_SHADER_SRC =
"#version 120\n"
"uniform sampler2D uTex;\n"
"uniform int uProjection;\n"
"uniform vec3 uSkyAxis;\n"
SKY_WARP
"uniform int uHdr;\n"
"uniform float uAlpha;\n"
"uniform vec3 uHazeColor;\n"
"uniform float uHorizonBlend;\n"
"varying vec2 vUv;\n"
"varying vec3 vRay;\n"
"vec3 aces(vec3 x) {\n"
"    return clamp((x * (2.51 * x + 0.03)) / (x * (2.43 * x + 0.59) + 0.14), 0.0, 1.0);\n"
"}\n"
"void main() {\n"
"    vec3 d = normalize(vRay);\n"
"    vec2 uv = vUv;\n"
"    if (uProjection == 0) {\n"
"        // Conformal stereographic zenith dome: angle-preserving, zero polar pinch.\n"
"        vec2 stereo = d.xy / (abs(d.z) + 1.0);\n"
"        uv = vec2(0.5) + stereo * 0.49;\n"
"    } else if (uProjection == 1) {\n"
"        // Seamless mirrored kaleidoscope cube around the equator.\n"
"        vec3 a = abs(d);\n"
"        if (a.x >= a.y && a.x >= a.z) {\n"
"            uv = vec2(d.y / a.x, d.z / a.x) * 0.5 + 0.5;\n"
"            if (d.x < 0.0) uv.x = 1.0 - uv.x;\n"
"        } else if (a.y >= a.x && a.y >= a.z) {\n"
"            uv = vec2(d.x / a.y, d.z / a.y) * 0.5 + 0.5;\n"
"            if (d.y < 0.0) uv.x = 1.0 - uv.x;\n"
"        } else {\n"
"            uv = vec2(d.x / a.z, d.y / a.z) * 0.5 + 0.5;\n"
"            if (d.z < 0.0) uv.y = 1.0 - uv.y;\n"
"        }\n"
"        uv = clamp(uv, 0.002, 0.998);\n"
"    } else if (uProjection == 3) {\n"
"        vec3 right = normalize(vec3(uSkyAxis.y, -uSkyAxis.x, 0.0));\n"
"        vec3 up = cross(right, uSkyAxis);\n"
"        vec2 horizontal = vec2(dot(d, uSkyAxis), dot(d, right));\n"
"        float yaw = dot(horizontal,horizontal) < 1e-12 ? 0.0 : atan(horizontal.y, horizontal.x);\n"
"        vec2 a = vec2(yaw, asin(clamp(dot(d, up), -1.0, 1.0)));\n"
"        uv = 0.5 + 0.5 * atan(skyScale * a) / skyRange;\n"
"    }\n"
"    vec3 col = texture2D(uTex, uv).rgb;\n"
"    if (uHdr != 0) col = aces(col);\n"
"    if (uHorizonBlend > 0.001 && uProjection != 2) {\n"
"        // Exactly the haze colour at the horizon, fading into the sky's own over 12 degrees (d.z 0.208).\n"
"        float fog = max(exp(-max(d.z, 0.0) * 6.5) * uHorizonBlend, (1.0 - smoothstep(0.0, 0.208, d.z)) * min(uHorizonBlend * 4.0, 1.0));\n"
"        col = mix(col, uHazeColor, clamp(fog, 0.0, 1.0));\n"
"    }\n"
"    gl_FragColor = vec4(col, uAlpha);\n"
"}\n";

#undef SKY_WARP

// Reprojects the cached sky view onto the live camera. The camera vectors are given in the cached camera's own basis, so
// an unmoved camera samples exact texel centers. uFit: half the part of the texture in use, and how far out the centres
// of its edge pixels are, which repeat beyond it.
static const char* VIEW_PROJECT_SHADER_SRC =
"#version 120\n"
"uniform sampler2D uTex;\n"
"uniform vec4 uFit;\n"
"uniform float uAlpha;\n"
"varying vec3 vRay;\n"
"void main() {\n"
"    vec2 ndc = clamp(vRay.xy / max(vRay.z, 1e-5), -uFit.zw, uFit.zw);\n"
"    gl_FragColor = vec4(texture2D(uTex, ndc * uFit.xy + uFit.xy).rgb, uAlpha);\n"
"}\n";

// The shape map, for skies that name MARMALADE_SHAPES. Their function shapes(p, layer), p in km from the camera across
// the cloud deck, is drawn into a texture once per redraw, and the march looks it up as shapeMap(p, layer) instead of
// working it out at every step. A "shapes" tag asks for more than one layer. The map runs round the camera and outwards
// by the log of the distance: about a screen pixel a texel at any distance, up to 511 km. It holds values from -4 to 4
// in 16 bits: half floats are coarser near 1.
static const char SHAPE_LOOKUP_SRC[] =
"#define MARMALADE_SHAPES\n"
"uniform sampler2D uShapes;\n"
"vec4 shapeMap(vec2 p, float layer) {\n"
"    float s = abs(p.x) + abs(p.y) + 1e-6, a = p.x / s;\n"
"    float v = layer + max(log2(s * 2.0 + 1.0) * 0.1, 0.0005);\n" // half a row in from the layer below
"    return texture2D(uShapes, vec2((p.y < 0.0 ? 3.0 + a : 1.0 - a) * 0.25, v / SHAPE_LAYERS)) * 8.0 - 4.0;\n"
"}\n";
static const char SHAPE_DRAW_HEAD_SRC[] =
"#define main skyMain\n"
"varying vec2 vUv;\n";
static const char SHAPE_DRAW_MAIN_SRC[] =
"\n#undef main\n"
"void main() {\n"
"    float a = vUv.x * 4.0, v = vUv.y * SHAPE_LAYERS, layer = floor(v);\n"
"    float x = a < 2.0 ? 1.0 - a : a - 3.0, s = (exp2((v - layer) * 10.0) - 1.0) * 0.5;\n"
"    gl_FragColor = shapes(vec2(x, a < 2.0 ? 1.0 - abs(x) : abs(x) - 1.0) * s, layer) * 0.125 + 0.5;\n"
"}\n";

// Built-in fallback shader used if plugins\MarmaladeSkies\ has no .frag files.
static const char* FALLBACK_SKY_SRC =
"#version 120\n"
"uniform float iTime, uBassTime;\n"
"uniform sampler2D iChannel0;\n"
"uniform float uBass, uMid, uTreble, uBeat, uAlpha, uHorizonBlend;\n"
"uniform vec3 uHazeColor;\n"
"varying vec3 vRay;\n"
"void main() {\n"
"    vec3 d = normalize(vRay);\n"
"    float az = atan(d.y, d.x);\n"
"    float el = asin(clamp(d.z, -1.0, 1.0));\n"
"    float spec = texture2D(iChannel0, vec2(clamp(abs(az) / 3.14159265, 0.0, 1.0), 0.25)).r;\n"
"    float wave = sin(az * 6.0 + uBassTime * 0.8) * cos(el * 5.0 - iTime * 0.5);\n"
"    float ribbon = exp(-abs(el - 0.35 - 0.25 * wave - 0.2 * spec) * 9.0);\n"
"    vec3 bg = mix(vec3(0.02, 0.03, 0.08), vec3(0.06, 0.02, 0.14), clamp(d.z * 0.5 + 0.5, 0.0, 1.0));\n"
"    vec3 aurora = mix(vec3(0.1, 0.9, 0.7), vec3(0.9, 0.2, 0.8), 0.5 + 0.5 * sin(az * 2.0 + iTime));\n"
"    vec3 col = bg + aurora * ribbon * (0.65 + uBass * 0.9 + uBeat * 0.6);\n"
"    col = mix(col, uHazeColor, clamp(exp(-max(d.z, 0.0) * 6.5) * uHorizonBlend, 0.0, 1.0));\n"
"    gl_FragColor = vec4(col, uAlpha);\n"
"}\n";

// ---------------------------------------------------------------------------------------
// Shader program & renderer state.

struct ShaderProgram {
	GLuint program;
	bool usesFeedback;
	bool isShadertoy;
	bool resIsVec3;   // true if iResolution was declared as vec3
	bool music;       // reads the music: its levels, its clocks or the audio texture
	// Cached uniform locations
	GLint locTime, locTimeDelta, locFrame, locRes, locMouse, locDate, locSampleRate, locChanRes;
	GLint locAudio, locPrevFrame;
	GLint locBass, locMid, locTreble, locEnergy, locBeat;
	GLint locBassTime, locMidTime, locTrebleTime, locBeatTime;
	GLint locHazeColor, locHorizonBlend, locAlpha, locProjection;
	GLint locCamFwd, locCamRight, locCamUp;
	GLint locNoise, locShapes;
};

struct ToyPass : ShaderProgram {
	int slot; // A..D = 0..3, Image = 4
	char inputs[4];
	GLint locChannel[4], locFrameRate;
	float resolutions[12];
};

struct ShaderEntry : ShaderProgram {
	ShaderProgram shapes; // draws this sky's shape map; program 0: it has none
	int shapeLayers;
	std::string name;
	std::string path;
	bool project2D;
	bool useViewCache; // pure 3D vRay shader, safe to render rate-limited and reproject
	int viewQuality;   // "MarmaladeSkies quality N" in the source: percent for soft skies, 0 = 100
	int viewRate;      // "MarmaladeSkies rate N" in the source: redraws a second its slow clouds need at Speed 1, 0 = gSkyRate
	bool hasHaze;      // "MarmaladeSkies haze r g b" in the source: the sky's own horizon colour, for the fog
	float haze[3];
	bool liveHaze;     // "live" after that tag: the colour changes, so follow it (haze is where it starts)
	bool hasLight;     // "MarmaladeSkies light dx dy dz sr sg sb ar ag ab": sun dir, sun & ambient RGB (0..255)
	float lightDir[3];
	float lightSun[3];
	float lightAmb[3];
	std::vector<ToyPass> passes; // empty for ordinary .frag files
	int width, height;
	bool worldSky;
	GLint locSkyAxis;
	float elevation;
	int updateHz;
	int loopFrames;
};

static AudioCapture gAudio;
static AudioSnapshot gSnap;
static std::vector<ShaderEntry> gShaders;
static int gCurrentShader = 0;
static std::string gDesiredShaderName; // preserved across Alt-Tab & syntax-error reloads
static bool gEverLoaded = false;

// Smooth crossfade state
static int gPrevShader = -1;
static float gFadeSec = 2.0f;
static float gFadeT = 1.0f;

static bool gEnabled = true;
static float gAlpha = 1.0f;
static int gBlendMode = 0;         // 0 = normal/opaque, 1 = additive
static float gGain = 1.0f;
static float gSpeed = 1.0f;
static int gProjection = 0;        // 0 = stereographic dome, 1 = cube, 2 = screen
static bool gExcludeGameAudio = true;
static float gHorizonBlend = 0.35f;
static int gSkyRate = 60;          // Hz cap for expensive sky/feedback updates (0 = every frame)
static int gSkyQuality = 100;      // cached 3D sky resolution, percent of the screen
static bool gHidePlanets = true;   // hide stock Tribes 1-bit chromakey planets & lens flares over opaque sky
// Follow the map: each new map picks the sky named "stock_" + its sky file ("litesky.dml" -> stock_litesky),
// or shows the map's own sky when there is none. Any sky picked by hand holds until the next map.
static bool gFollowMap = false;
static bool gMapStock = false;          // following, and this map's sky has no HD version: draw nothing
static const void* gMapSkyObj = NULL;   // the Sky object and dml name last followed (a new map makes a new Sky)
static const char* gMapSkyDml = NULL;
static std::string gMapSkyName;         // e.g. "litesky", for Info and the picker

// Map haze/fog state
static float gMapHaze[3] = { 0.05f, 0.06f, 0.10f };
static bool gCustomHazeOn = false;
static bool gMapHazeOnly = false; // SetHaze(map): ignore the skies' own horizon colours
static float gCustomHaze[3] = { 0.04f, 0.03f, 0.08f };

// Sky lighting state (exported to TangerineTrees and synced to the map's Planet light for shapes).
struct SkyLightingInfo {
	unsigned int size;
	int active;
	float sunDir[3];
	float sunColor[3];
	float ambientColor[3];
	float weight;
	int hasMapLight;
	float mapSunColor[3];
	float mapAmbientColor[3];
};

static bool gCustomLightOn = false;
static bool gMapLightOnly = false; // SetLight(map): ignore the skies' own lighting tags
static float gLightStrength = 1.0f; // SetLightStrength(0..1), LightStrength= ini
static float gLightStrengthApplied = 0.0f; // eased in hookSkyRender over kLightEaseSec
static const float kLightEaseSec = 0.5f;
static bool gLightEaseTimerInit = false;
static LARGE_INTEGER gLightEaseLastTick = {};
static bool gLastLightValid = false;
static float gLastLightDir[3] = { -0.6124f, 0.3536f, 0.7071f };
static float gLastLightSun[3] = { 0.72f, 0.70f, 0.67f };
static float gLastLightAmb[3] = { 0.21f, 0.26f, 0.28f };
static float gLastLightRawWeight = 0.0f;
static bool gCustomLightHasDir = false;
static float gCustomLightDir[3] = { -0.6124f, 0.3536f, 0.7071f };
static float gCustomLightSun[3] = { 0.72f, 0.70f, 0.67f };
static float gCustomLightAmb[3] = { 0.21f, 0.26f, 0.28f };

struct SavedPlanetLight {
	void* planet;
	float origDiffuse[3];
	float origAmbient[3];
	float lastWrittenAmbient[3];
	bool dirty;
};
static const void* gLightSkyObj = NULL;
static SavedPlanetLight gSavedPlanets[4] = {};
static int gSavedPlanetCount = 0;
static bool gHasMapLight = false;
static float gMapSunColor[3] = { 0.0f, 0.0f, 0.0f };
static float gMapAmbColor[3] = { 0.0f, 0.0f, 0.0f };

static HGLRC gLastCtx = NULL;
static bool gGlReady = false;
static std::string gGlVersionStr;
static std::string gGlRendererStr;
static GLuint gAudioTex = 0;
static GLuint gProjectProg = 0;
static GLint gProjLocTex = -1, gProjLocMode = -1, gProjLocHdr = -1, gProjLocAlpha = -1;
static GLint gProjLocHaze = -1, gProjLocHorizon = -1;
static GLint gProjLocFwd = -1, gProjLocRight = -1, gProjLocUp = -1;
static GLint gProjLocAxis = -1;

static GLuint gViewProg = 0;
static GLint gViewLocTex = -1, gViewLocAlpha = -1;
static GLint gViewLocFit = -1;
static GLint gViewLocFwd = -1, gViewLocRight = -1, gViewLocUp = -1;

// High-range OpenGL texture IDs ("MS" = 0x4D53xxxx).
// Tribes 1.40 assigns its own low texture IDs without calling glGenTextures(), so using
// glGenTextures() collides with Tribes' HUD and world texture cache!
static const GLuint TEX_ID_AUDIO = 0x4D530001u;
static const GLuint TEX_ID_FBO_BASE = 0x4D530010u;
static const GLuint TEX_ID_VIEW_BASE = 0x4D530040u;

// Noise for the cloud skies: each texel of a 128 cube holds hash3 of its own point and of the next ones along x, y and
// both, so two lookups replace eight hashes. The shader blends them: the hardware's filter has only 256 steps between
// two texels, and slow clouds visibly crawl through them. Shaders compiled with MARMALADE_NOISE defined read it as uNoise.
static const GLuint TEX_ID_NOISE = 0x4D530060u, TEX_ID_NOISE_SLICE = 0x4D530061u;
static const int NOISE_UNIT = 2, NOISE_SIZE = 128;
static bool gNoiseBaked = false;

// Each pair's shape map (see SHAPE_LOOKUP_SRC). Unit 1 is free in the skies that use one: only feedback skies read it.
static const GLuint TEX_ID_SHAPES_BASE = 0x4D530070u;
static const int SHAPES_UNIT = 1, SHAPES_W = 2048, SHAPES_H = 1024; // the size of one layer
static GLuint gShapesFbo[2] = { 0, 0 };
static int gShapesLayers[2] = { 0, 0 }; // how many each pair's texture has room for

// 4-slot 1024x1024 HDR FBO pool (2 ping-pong pairs) so both outgoing and incoming
// feedback shaders stay live and animate smoothly during crossfades.
static const int FBO_SIZE = 1024;
static const int FBO_SLOTS = 4;
static GLuint gFbo[FBO_SLOTS] = { 0, 0, 0, 0 };
static GLuint gFboTex[FBO_SLOTS] = { 0, 0, 0, 0 };
static int gPairPing[2] = { 0, 2 };
static int gPairPong[2] = { 1, 3 };
static int gPairFrame[2] = { 0, 0 }; // same lifetime as each live shader, including direct passes
static double gPairAccumDt[2] = { 0.0, 0.0 }; // rate-limit accumulator, see updateDue()
static int gActivePair = 0;
static int gPrevPair = 1;
static unsigned int gPendingFboClearMask = 0;
static bool gFboReady = false;
static bool gFboHdr = false;

// Per-pair cached 3D sky view. Expensive skies render here at most gSkyRate times a second,
// slightly wider than the screen, so the GPU is not saturated at uncapped FPS while mouse look
// stays smooth. Rendering at screen resolution keeps the sky as sharp as a direct draw.
// A redraw is spread over a few frames, strip by strip, into the hidden texture, and shown
// only when complete, so no single frame pays for the whole sky.
struct ViewBasis {
	float invX[3], invY[3], invZ[3]; // inverse of the cached camera basis
	float scale[2];                  // how much wider than the screen that basis is
	int width, height;               // the pixels it fills, from the texture's corner
};
struct SkyView {
	GLuint fbo[2], tex[2];           // tex[front] is shown, the other one is being drawn
	GLuint audioTex;                 // the audio texture as it was when the redraw started
	int front;
	int width, height;
	ViewBasis shown, next;
	bool drawing;                    // a redraw is in progress
	bool urgent;                     // the camera is waiting for it
	int layers;                      // of the sky's shape map, 0 without one: a redraw starts with them
	int strip;                       // strips of it already drawn; below 0, those of the shape map still to draw
	float owed;                      // strips its pace has asked for and not been given
	float fwd[3], right[3], up[3];   // its camera, time and audio
	double elapsed;
	AudioSnapshot snap;
	float haze[3];
	float dt;
	int frame;
	// The live camera (forward, right, up): last frame's, how fast it changes a second, and how long it has held still.
	float seen[3][3], turn[3][3];
	float drawn[3][3];               // the live camera when the last redraw started
	bool exact;                      // it was holding still then: that picture has the screen's resolution, for just this view
	float heldFor;
	GLuint timer;                    // GPU timer query, and the full-size strips it is timing (0: none)
	float timed;
	float stripSec, fine;            // GPU time of one full-size strip, 0 until measured; this redraw's share of that
	float lastSec;                   // GPU time of the strips drawn last frame
};
static const int VIEW_STRIPS = 64;
static SkyView gSkyView[2] = {};

// The live horizon colour of each pair's sky, for skies whose haze tag says "live". The sky is drawn small, all round
// at 0-2 degrees up and without its fog, and read back a few frames later (measureLiveHaze). Two smoothing stages
// follow it (stepLiveHaze): the fog drifts after the sky, and a beat does not show in it.
struct LiveHaze {
	int shader = -1;                 // the sky this belongs to
	float target[3] = {}, mid[3] = {}, color[3] = {}; // last measured, first stage, the fog's colour
	GLuint pbo = 0;
	bool pending = false;            // a readback is on its way
	unsigned askedAt = 0;
	double sinceAsked = 0.0;
};
static LiveHaze gLiveHaze[2];
static const float LIVE_HAZE_TAU = 0.35f;      // seconds, each of the two stages: the fog trails the sky by 0.7 s
static const double LIVE_HAZE_INTERVAL = 0.05; // seconds between measurements
static const int LIVE_HAZE_W = 128, LIVE_HAZE_H = 4, LIVE_HAZE_FACES = 8;
static const GLuint TEX_ID_LIVE_HAZE = 0x4D530050u;
static GLuint gLiveHazeFbo = 0;
static bool gListening = false;             // a sky on screen reads the music (see listen, hearMusic)
static double gMusicDt = 0.0;               // seconds gSnap is behind
static double gLastAudioUploadTime = -1.0;
static bool gCovered = false;               // the last frame's sky filled the screen, whatever its shader left out

static LARGE_INTEGER gFreq, gLastTime;
static bool gTimerInit = false;
static double gElapsed = 0.0;
static double gWallClockSec = 0.0;
static unsigned int gFrameCounter = 0; // entropy for Random(), independent of shader iFrame
static float gAutoCycleSec = 0.0f;
static float gAutoCycleAccum = 0.0f;
static bool gReloadPending = false;
static char gResultBuf[128];

// ---------------------------------------------------------------------------------------
// Utility helpers

static std::string stripGlslComments(const std::string& src) {
	std::string out;
	out.reserve(src.size());
	const size_t n = src.size();
	bool inLine = false;
	bool inBlock = false;
	for (size_t i = 0; i < n; i++) {
		char c = src[i];
		char next = (i + 1 < n) ? src[i + 1] : '\0';
		if (inLine) {
			if (c == '\n') {
				inLine = false;
				out.push_back('\n');
			} else {
				out.push_back(' ');
			}
		} else if (inBlock) {
			if (c == '*' && next == '/') {
				inBlock = false;
				out.push_back(' ');
				out.push_back(' ');
				i++;
			} else if (c == '\n') {
				out.push_back('\n');
			} else {
				out.push_back(' ');
			}
		} else {
			if (c == '/' && next == '/') {
				inLine = true;
				out.push_back(' ');
				out.push_back(' ');
				i++;
			} else if (c == '/' && next == '*') {
				inBlock = true;
				out.push_back(' ');
				out.push_back(' ');
				i++;
			} else {
				out.push_back(c);
			}
		}
	}
	return out;
}

static int countIdentifier(const std::string& code, const char* ident) {
	const size_t len = strlen(ident);
	size_t pos = 0;
	int count = 0;
	while ((pos = code.find(ident, pos)) != std::string::npos) {
		bool leftOk = (pos == 0) || !(isalnum((unsigned char)code[pos - 1]) || code[pos - 1] == '_');
		size_t after = pos + len;
		bool rightOk = (after >= code.size()) || !(isalnum((unsigned char)code[after]) || code[after] == '_');
		if (leftOk && rightOk) ++count;
		pos = after;
	}
	return count;
}

static bool containsIdentifier(const std::string& code, const char* ident) {
	return countIdentifier(code, ident) > 0;
}

static bool containsCaseInsensitive(const char* haystack, const char* needle) {
	if (!haystack || !needle || !*needle) return false;
	const size_t nlen = strlen(needle);
	for (const char* p = haystack; *p; p++) {
		if (_strnicmp(p, needle, nlen) == 0) return true;
	}
	return false;
}

static void resolveShaderDirs(std::string& mainDir, std::string& legacyDir) {
#ifdef MARMALADE_TEST
	mainDir = "shaders";
	legacyDir = "shaders\\legacy";
#else
	char modPath[MAX_PATH];
	DWORD len = gDllModule ? GetModuleFileNameA(gDllModule, modPath, MAX_PATH) : 0;
	if (len > 0 && len < MAX_PATH) {
		std::string dir(modPath, len);
		size_t slash = dir.find_last_of("\\/");
		if (slash != std::string::npos) {
			dir.resize(slash);
			mainDir = dir + "\\MarmaladeSkies";
			legacyDir = mainDir + "\\legacy";
			return;
		}
	}
	mainDir = "plugins\\MarmaladeSkies";
	legacyDir = "plugins\\MarmaladeSkies\\legacy";
#endif
}

// ---------------------------------------------------------------------------------------
// Shader compilation & loading

static GLuint compileStage(GLenum type, const char* src, const char* label) {
	GLuint sh = glfn.glCreateShader(type);
	glfn.glShaderSource(sh, 1, &src, NULL);
	glfn.glCompileShader(sh);
	GLint ok = 0;
	glfn.glGetShaderiv(sh, GL_COMPILE_STATUS, &ok);
	if (!ok) {
		char log[512];
		GLsizei len = 0;
		glfn.glGetShaderInfoLog(sh, sizeof(log) - 1, &len, log);
		log[len] = 0;
		print("MarmaladeSkies: compile error in %s: %s", label, log);
		glfn.glDeleteShader(sh);
		return 0;
	}
	return sh;
}

static GLuint linkProgram(const char* vertSrc, const char* fragSrc, const char* label) {
	GLuint vs = compileStage(GL_VERTEX_SHADER, vertSrc, label);
	if (!vs) return 0;
	GLuint fs = compileStage(GL_FRAGMENT_SHADER, fragSrc, label);
	if (!fs) {
		glfn.glDeleteShader(vs);
		return 0;
	}
	GLuint prog = glfn.glCreateProgram();
	glfn.glAttachShader(prog, vs);
	glfn.glAttachShader(prog, fs);
	glfn.glLinkProgram(prog);
	glfn.glDeleteShader(vs);
	glfn.glDeleteShader(fs);

	GLint ok = 0;
	glfn.glGetProgramiv(prog, GL_LINK_STATUS, &ok);
	if (!ok) {
		char log[512];
		GLsizei len = 0;
		glfn.glGetProgramInfoLog(prog, sizeof(log) - 1, &len, log);
		log[len] = 0;
		print("MarmaladeSkies: link error in %s: %s", label, log);
		glfn.glDeleteProgram(prog);
		return 0;
	}
	return prog;
}

static void populateUniforms(ShaderProgram& e) {
	GLuint p = e.program;
	e.locTime = glfn.glGetUniformLocation(p, "iTime");
	e.locTimeDelta = glfn.glGetUniformLocation(p, "iTimeDelta");
	e.locFrame = glfn.glGetUniformLocation(p, "iFrame");
	e.locRes = glfn.glGetUniformLocation(p, "iResolution");
	e.locMouse = glfn.glGetUniformLocation(p, "iMouse");
	e.locDate = glfn.glGetUniformLocation(p, "iDate");
	e.locSampleRate = glfn.glGetUniformLocation(p, "iSampleRate");
	e.locChanRes = glfn.glGetUniformLocation(p, "iChannelResolution");
	e.locAudio = glfn.glGetUniformLocation(p, "iChannel0");
	e.locPrevFrame = glfn.glGetUniformLocation(p, "uPrevFrame");
	e.locBass = glfn.glGetUniformLocation(p, "uBass");
	e.locMid = glfn.glGetUniformLocation(p, "uMid");
	e.locTreble = glfn.glGetUniformLocation(p, "uTreble");
	e.locEnergy = glfn.glGetUniformLocation(p, "uEnergy");
	e.locBeat = glfn.glGetUniformLocation(p, "uBeat");
	e.locBassTime = glfn.glGetUniformLocation(p, "uBassTime");
	e.locMidTime = glfn.glGetUniformLocation(p, "uMidTime");
	e.locTrebleTime = glfn.glGetUniformLocation(p, "uTrebleTime");
	e.locBeatTime = glfn.glGetUniformLocation(p, "uBeatTime");
	e.locHazeColor = glfn.glGetUniformLocation(p, "uHazeColor");
	e.locHorizonBlend = glfn.glGetUniformLocation(p, "uHorizonBlend");
	e.locProjection = glfn.glGetUniformLocation(p, "uProjection");
	e.locAlpha = glfn.glGetUniformLocation(p, "uAlpha");
	e.locCamFwd = glfn.glGetUniformLocation(p, "uCamForward");
	e.locCamRight = glfn.glGetUniformLocation(p, "uCamRight");
	e.locCamUp = glfn.glGetUniformLocation(p, "uCamUp");
	e.locNoise = glfn.glGetUniformLocation(p, "uNoise");
	e.locShapes = glfn.glGetUniformLocation(p, "uShapes");
	e.usesFeedback = (e.locPrevFrame >= 0);
	// iChannel0 is not always the audio texture, so the callers add that themselves.
	for (GLint loc : { e.locSampleRate, e.locBass, e.locMid, e.locTreble, e.locEnergy, e.locBeat,
		e.locBassTime, e.locMidTime, e.locTrebleTime, e.locBeatTime })
		if (loc >= 0) e.music = true;

	// Inspect actual GLSL type of iResolution instead of guessing from isShadertoy.
	e.resIsVec3 = e.isShadertoy;
	if (e.locRes >= 0 && glfn.glGetActiveUniform) {
		GLint count = 0;
		glfn.glGetProgramiv(p, GL_ACTIVE_UNIFORMS, &count);
		for (GLint i = 0; i < count; i++) {
			char uname[64];
			GLsizei ulen = 0;
			GLint usize = 0;
			GLenum utype = 0;
			glfn.glGetActiveUniform(p, (GLuint)i, sizeof(uname) - 1, &ulen, &usize, &utype, uname);
			uname[ulen] = 0;
			if (strcmp(uname, "iResolution") == 0) {
				e.resIsVec3 = (utype == GL_FLOAT_VEC3);
				break;
			}
		}
	}
}

static void releaseToyTargets(int pair, bool deleteGL);

static void deletePrograms(const ShaderEntry& s) {
	if (s.program) glfn.glDeleteProgram(s.program);
	if (s.shapes.program) glfn.glDeleteProgram(s.shapes.program);
	for (const auto& pass : s.passes)
		if (pass.program) glfn.glDeleteProgram(pass.program);
}

static void clearShaders(bool deleteGL) {
	if (deleteGL && glfn.hasShaders) {
		for (const auto& s : gShaders) deletePrograms(s);
	}
	for (int pair = 0; pair < 2; ++pair) releaseToyTargets(pair, deleteGL);
	gShaders.clear();
	gPrevShader = -1;
	gFadeT = 1.0f;
}

static std::string readTextFile(const char* path) {
	FILE* f = NULL;
	if (fopen_s(&f, path, "rb") != 0 || !f) return "";
	fseek(f, 0, SEEK_END);
	long sz = ftell(f);
	fseek(f, 0, SEEK_SET);
	if (sz <= 0 || sz > 1024 * 1024) {
		fclose(f);
		return "";
	}
	std::string text((size_t)sz, '\0');
	fread(&text[0], 1, (size_t)sz, f);
	fclose(f);
	// Strip UTF-8 BOM if present (e.g. files saved in Notepad).
	if (text.size() >= 3 &&
		(unsigned char)text[0] == 0xEF &&
		(unsigned char)text[1] == 0xBB &&
		(unsigned char)text[2] == 0xBF) {
		text.erase(0, 3);
	}
	return text;
}

static size_t findVersionDirective(const std::string& uncommented) {
	size_t pos = 0;
	while ((pos = uncommented.find("#version", pos)) != std::string::npos) {
		size_t lineStart = uncommented.rfind('\n', pos);
		size_t i = (lineStart == std::string::npos) ? 0 : lineStart + 1;
		bool onlyWs = true;
		while (i < pos) {
			if (uncommented[i] != ' ' && uncommented[i] != '\t' && uncommented[i] != '\r') {
				onlyWs = false;
				break;
			}
			i++;
		}
		if (onlyWs) return pos;
		pos += 8;
	}
	return std::string::npos;
}

static bool detectShadertoyMainImage(const std::string& uncommented) {
	size_t pos = 0;
	while ((pos = uncommented.find("mainImage", pos)) != std::string::npos) {
		bool leftOk = (pos == 0) || !(isalnum((unsigned char)uncommented[pos - 1]) || uncommented[pos - 1] == '_');
		size_t i = pos + 9;
		while (i < uncommented.size() && (uncommented[i] == ' ' || uncommented[i] == '\t' || uncommented[i] == '\r' || uncommented[i] == '\n'))
			i++;
		if (leftOk && i < uncommented.size() && uncommented[i] == '(')
			return true;
		pos += 9;
	}
	return false;
}

static int clampQuality(float percent) {
	return percent < 25.0f ? 25 : percent > 100.0f ? 100 : (int)(percent + 0.5f);
}

static void scanShaderDir(const char* dir, const char* namePrefix) {
	std::vector<std::string> files;
	std::string pattern = std::string(dir) + "\\*.frag";
	WIN32_FIND_DATAA fd;
	HANDLE h = FindFirstFileA(pattern.c_str(), &fd);
	if (h != INVALID_HANDLE_VALUE) {
		do {
			if (!(fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY))
				files.push_back(fd.cFileName);
		} while (FindNextFileA(h, &fd));
		FindClose(h);
	}
	std::sort(files.begin(), files.end());

	for (const auto& fn : files) {
		std::string fullPath = std::string(dir) + "\\" + fn;
		std::string src = readTextFile(fullPath.c_str());
		if (src.empty()) continue;

		std::string code = stripGlslComments(src);
		bool isShadertoy = detectShadertoyMainImage(code);
		bool uses3DRay = containsIdentifier(code, "vRay") || containsIdentifier(code, "uCamForward");
		size_t verPos = findVersionDirective(code);
		const char* vertSrc = VERTEX_SHADER_120_SRC;

		if (isShadertoy) {
			// Strip any #version line from a raw Shadertoy snippet so our 330 header stays on line 1.
			if (verPos != std::string::npos) {
				size_t nl = src.find('\n', verPos);
				if (nl != std::string::npos) src.erase(verPos, nl - verPos + 1);
				else src.erase(verPos);
			}
			src = SHADERTOY_HEADER_SRC + src + SHADERTOY_FOOTER_SRC;
			vertSrc = VERTEX_SHADER_330_SRC;
		} else if (verPos != std::string::npos) {
			int ver = atoi(code.c_str() + verPos + 8);
			if (ver >= 150) vertSrc = VERTEX_SHADER_330_SRC;
		} else {
			src = "#version 120\n" + src;
		}
		if (glfn.hasNoise && !isShadertoy && containsIdentifier(code, "MARMALADE_NOISE")) {
			const size_t nl = src.find('\n', findVersionDirective(stripGlslComments(src)));
			if (nl != std::string::npos) src.insert(nl + 1, "#define MARMALADE_NOISE\n#line 1\n");
		}

		std::string label = std::string(namePrefix) + fn;
		ShaderEntry entry = {};
		if (glfn.hasShapes && !isShadertoy && containsIdentifier(code, "MARMALADE_SHAPES")) {
			static const char SHAPES_TAG[] = "MarmaladeSkies shapes ";
			const size_t tag = src.find(SHAPES_TAG);
			entry.shapeLayers = tag == std::string::npos ? 1 :
				(std::max)(1, (std::min)(4, atoi(src.c_str() + tag + sizeof(SHAPES_TAG) - 1)));
			const std::string layers = "#define SHAPE_LAYERS " + std::to_string(entry.shapeLayers) + ".0\n";
			const size_t nl = src.find('\n', findVersionDirective(stripGlslComments(src)));
			if (nl != std::string::npos) {
				std::string map = src + SHAPE_DRAW_MAIN_SRC;
				map.insert(nl + 1, layers + SHAPE_DRAW_HEAD_SRC + "#line 1\n");
				entry.shapes.program = linkProgram(vertSrc, map.c_str(), label.c_str());
				if (entry.shapes.program) {
					populateUniforms(entry.shapes);
					src.insert(nl + 1, layers + SHAPE_LOOKUP_SRC + "#line 1\n");
				}
			}
		}
		GLuint prog = linkProgram(vertSrc, src.c_str(), label.c_str());
		if (!prog) {
			deletePrograms(entry);
			continue;
		}

		entry.name = label;
		size_t dot = entry.name.rfind('.');
		if (dot != std::string::npos) entry.name.resize(dot);
		entry.path = fullPath;
		entry.program = prog;
		entry.isShadertoy = isShadertoy;
		entry.project2D = false;
		entry.resIsVec3 = false;
		populateUniforms(entry);
		if (entry.locAudio >= 0 || entry.shapes.music) entry.music = true;

		// Skip feedback shaders cleanly if FBOs or projection shader are unavailable,
		// instead of silently feeding gAudioTex as uPrevFrame.
		if (entry.usesFeedback && (!gFboReady || !gProjectProg)) {
			glfn.glDeleteProgram(prog);
			print("MarmaladeSkies: skipping feedback shader %s (FBO unavailable).", entry.name.c_str());
			continue;
		}

		// Route unmodified 2D Shadertoy shaders (not reading vRay) through the 3D sky dome projection.
		entry.project2D = (isShadertoy && !uses3DRay && !entry.usesFeedback && gFboReady && gProjectProg);
		// Only shaders that depend on the ray alone can be rendered once and reprojected.
		bool usesScreenCoords = containsIdentifier(code, "vUv") || containsIdentifier(code, "vNdc") ||
			containsIdentifier(code, "gl_FragCoord") || containsIdentifier(code, "iResolution") ||
			containsIdentifier(code, "uCamForward") ||
			(countIdentifier(code, "fragCoord") > (isShadertoy ? 1 : 0));
		entry.useViewCache = (containsIdentifier(code, "vRay") && !usesScreenCoords &&
			!entry.usesFeedback && !entry.project2D);
		static const char QUALITY_TAG[] = "MarmaladeSkies quality ";
		size_t tag = src.find(QUALITY_TAG);
		if (tag != std::string::npos)
			entry.viewQuality = clampQuality((float)atoi(src.c_str() + tag + sizeof(QUALITY_TAG) - 1));
		static const char RATE_TAG[] = "MarmaladeSkies rate ";
		tag = src.find(RATE_TAG);
		if (tag != std::string::npos)
			entry.viewRate = (std::max)(0, (std::min)(240, atoi(src.c_str() + tag + sizeof(RATE_TAG) - 1)));
		static const char HAZE_TAG[] = "MarmaladeSkies haze ";
		tag = src.find(HAZE_TAG);
		int hr = 0, hg = 0, hb = 0;
		char live[8] = "";
		if (tag != std::string::npos &&
			sscanf_s(src.c_str() + tag + sizeof(HAZE_TAG) - 1, "%d %d %d %7s", &hr, &hg, &hb, live, (unsigned)sizeof(live)) >= 3) {
			entry.hasHaze = true;
			entry.liveHaze = strcmp(live, "live") == 0;
			entry.haze[0] = (float)(hr < 0 ? 0 : (hr > 255 ? 255 : hr)) / 255.0f;
			entry.haze[1] = (float)(hg < 0 ? 0 : (hg > 255 ? 255 : hg)) / 255.0f;
			entry.haze[2] = (float)(hb < 0 ? 0 : (hb > 255 ? 255 : hb)) / 255.0f;
		}
		static const char LIGHT_TAG[] = "MarmaladeSkies light ";
		tag = src.find(LIGHT_TAG);
		float ldx = 0.0f, ldy = 0.0f, ldz = 0.0f;
		int lsr = 0, lsg = 0, lsb = 0, lar = 0, lag = 0, lab = 0;
		if (tag != std::string::npos &&
			sscanf_s(src.c_str() + tag + sizeof(LIGHT_TAG) - 1, "%f %f %f %d %d %d %d %d %d",
				&ldx, &ldy, &ldz, &lsr, &lsg, &lsb, &lar, &lag, &lab) == 9) {
			const float lenSq = ldx * ldx + ldy * ldy + ldz * ldz;
			if (_finite(lenSq) && lenSq > 1e-6f) {
				const float inv = 1.0f / sqrtf(lenSq);
				entry.hasLight = true;
				entry.lightDir[0] = ldx * inv;
				entry.lightDir[1] = ldy * inv;
				entry.lightDir[2] = ldz * inv;
				auto c255 = [](int v) { return (float)(v < 0 ? 0 : (v > 255 ? 255 : v)) / 255.0f; };
				entry.lightSun[0] = c255(lsr); entry.lightSun[1] = c255(lsg); entry.lightSun[2] = c255(lsb);
				entry.lightAmb[0] = c255(lar); entry.lightAmb[1] = c255(lag); entry.lightAmb[2] = c255(lab);
			}
		}
		gShaders.push_back(entry);
	}
}

static int findShaderIndex(const char* query) {
	if (!query || !query[0] || gShaders.empty()) return -1;
	while (*query && isspace((unsigned char)*query)) ++query;
	if (!*query) return -1;
	char* endp = NULL;
	long num = strtol(query, &endp, 10);
	if (endp && endp != query) {
		while (*endp && isspace((unsigned char)*endp)) ++endp;
		if (*endp == '\0' && num >= 1 && num <= (long)gShaders.size())
			return (int)(num - 1);
	}
	// Pass 1: exact case-insensitive match
	for (int i = 0; i < (int)gShaders.size(); i++) {
		if (_stricmp(gShaders[i].name.c_str(), query) == 0) return i;
	}
	// Pass 2: case-insensitive substring match
	for (int i = 0; i < (int)gShaders.size(); i++) {
		if (containsCaseInsensitive(gShaders[i].name.c_str(), query)) return i;
	}
	return -1;
}

static void scanToyFolders(const std::string& root);

static void loadAllShaders(bool announce) {
	if (gDesiredShaderName.empty() && gCurrentShader >= 0 && gCurrentShader < (int)gShaders.size())
		gDesiredShaderName = gShaders[gCurrentShader].name;

	clearShaders(true);

	std::string mainDir, legacyDir;
	resolveShaderDirs(mainDir, legacyDir);

	// Load main shaders first, then legacy shaders under <dllDir>\MarmaladeSkies\legacy
	scanShaderDir(mainDir.c_str(), "");
	scanShaderDir(legacyDir.c_str(), "legacy/");
	scanToyFolders(mainDir);

	if (gShaders.empty()) {
		GLuint prog = linkProgram(VERTEX_SHADER_120_SRC, FALLBACK_SKY_SRC, "builtin_aurora");
		if (prog) {
			ShaderEntry entry = {};
			entry.name = "builtin_aurora";
			entry.program = prog;
			entry.isShadertoy = false;
			entry.project2D = false;
			entry.useViewCache = true;
			entry.resIsVec3 = false;
			populateUniforms(entry);
			gShaders.push_back(entry);
		}
		if (announce)
			print("MarmaladeSkies: no .frag files in %s, using built-in shader.", mainDir.c_str());
	} else if (announce) {
		char countBuf[32];
		snprintf(countBuf, sizeof(countBuf), "%d", (int)gShaders.size());
		print("MarmaladeSkies: loaded %s shaders from %s", countBuf, mainDir.c_str());
	}

	gCurrentShader = 0;
	bool foundDesired = false;
	if (!gDesiredShaderName.empty()) {
		int idx = findShaderIndex(gDesiredShaderName.c_str());
		if (idx >= 0) {
			gCurrentShader = idx;
			gDesiredShaderName = gShaders[idx].name;
			foundDesired = true;
		}
	}
	// Preserve gDesiredShaderName on a syntax-error reload so fixing the shader and
	// running Reload() returns straight back to it.
	if (!foundDesired && gDesiredShaderName.empty() && !gShaders.empty())
		gDesiredShaderName = gShaders[gCurrentShader].name;
	gEverLoaded = true;
}

static bool createFboPool(GLenum internalFmt, GLenum pixelType) {
	GLint prevFbo = 0;
	glGetIntegerv(GL_FRAMEBUFFER_BINDING, &prevFbo);
	GLint prevTex = 0;
	glGetIntegerv(GL_TEXTURE_BINDING_2D, &prevTex);
	GLboolean prevScissor = glIsEnabled(GL_SCISSOR_TEST);
	GLboolean prevColorMask[4] = { GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE };
	glGetBooleanv(GL_COLOR_WRITEMASK, prevColorMask);
	GLfloat prevClearCol[4] = { 0.0f, 0.0f, 0.0f, 0.0f };
	glGetFloatv(GL_COLOR_CLEAR_VALUE, prevClearCol);

	glDisable(GL_SCISSOR_TEST);
	glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
	glClearColor(0.0f, 0.0f, 0.0f, 1.0f);

	for (int i = 0; i < FBO_SLOTS; i++)
		gFboTex[i] = TEX_ID_FBO_BASE + (GLuint)i;
	glfn.glGenFramebuffers(FBO_SLOTS, gFbo);

	bool ok = true;
	for (int i = 0; i < FBO_SLOTS; i++) {
		glBindTexture(GL_TEXTURE_2D, gFboTex[i]);
		glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
		glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
		glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_MIRRORED_REPEAT);
		glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_MIRRORED_REPEAT);
		glTexImage2D(GL_TEXTURE_2D, 0, internalFmt, FBO_SIZE, FBO_SIZE, 0, GL_RGBA, pixelType, NULL);

		glfn.glBindFramebuffer(GL_FRAMEBUFFER, gFbo[i]);
		glfn.glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, gFboTex[i], 0);
		if (glfn.glCheckFramebufferStatus(GL_FRAMEBUFFER) != GL_FRAMEBUFFER_COMPLETE) {
			ok = false;
			break;
		}
		glClear(GL_COLOR_BUFFER_BIT);
	}

	glClearColor(prevClearCol[0], prevClearCol[1], prevClearCol[2], prevClearCol[3]);
	glColorMask(prevColorMask[0], prevColorMask[1], prevColorMask[2], prevColorMask[3]);
	if (prevScissor) glEnable(GL_SCISSOR_TEST);
	glfn.glBindFramebuffer(GL_FRAMEBUFFER, (GLuint)prevFbo);
	glBindTexture(GL_TEXTURE_2D, (GLuint)prevTex);

	if (!ok) {
		glfn.glDeleteFramebuffers(FBO_SLOTS, gFbo);
		glDeleteTextures(FBO_SLOTS, gFboTex);
		for (int i = 0; i < FBO_SLOTS; i++) {
			gFbo[i] = 0;
			gFboTex[i] = 0;
		}
	}
	return ok;
}

static void initFeedbackFbos() {
	gFboReady = false;
	gFboHdr = false;
	gPairPing[0] = 0; gPairPong[0] = 1;
	gPairPing[1] = 2; gPairPong[1] = 3;
	gPairFrame[0] = gPairFrame[1] = 0;
	gActivePair = 0;
	gPrevPair = 1;
	gPendingFboClearMask = 0;
	if (!glfn.hasFbo) return;

	// Prefer 16-bit half-float HDR FBOs (eliminates 8-bit dark trail banding).
	if (createFboPool(GL_RGBA16F, GL_HALF_FLOAT)) {
		gFboReady = true;
		gFboHdr = true;
	} else if (createFboPool(GL_RGBA8, GL_UNSIGNED_BYTE)) {
		gFboReady = true;
		gFboHdr = false;
	}
}

// Sizes one pair's view target. A new size has no picture yet, so `resized` forces a render.
// Uses texture unit 0 and the framebuffer binding; the caller rebinds both.
static bool ensureSkyView(int pair, int width, int height, bool& resized) {
	SkyView& v = gSkyView[pair];
	resized = v.width != width || v.height != height;
	if (!resized) return v.fbo[0] != 0;
	v.width = width;
	v.height = height;
	v.drawing = false;
	glfn.glActiveTexture(GL_TEXTURE0);
	if (!v.audioTex) {
		v.audioTex = TEX_ID_AUDIO + 1 + (GLuint)pair;
		glBindTexture(GL_TEXTURE_2D, v.audioTex);
		glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
		glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
		glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
		glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
		glTexImage2D(GL_TEXTURE_2D, 0, GL_LUMINANCE, 512, 2, 0, GL_LUMINANCE, GL_UNSIGNED_BYTE, NULL);
	}
	for (int b = 0; b < 2; ++b) {
		v.tex[b] = TEX_ID_VIEW_BASE + (GLuint)(2 * pair + b);
		glBindTexture(GL_TEXTURE_2D, v.tex[b]);
		glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
		glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
		glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
		glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
		glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, width, height, 0, GL_RGBA, GL_UNSIGNED_BYTE, NULL);
		if (!v.fbo[b]) glfn.glGenFramebuffers(1, &v.fbo[b]);
		glfn.glBindFramebuffer(GL_FRAMEBUFFER, v.fbo[b]);
		glfn.glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, v.tex[b], 0);
		if (glfn.glCheckFramebufferStatus(GL_FRAMEBUFFER) != GL_FRAMEBUFFER_COMPLETE) {
			glfn.glDeleteFramebuffers(2, v.fbo);
			v.fbo[0] = v.fbo[1] = 0; // stays off at this size; the caller draws directly
			return false;
		}
	}
	return true;
}

static void queuePairClear(int pair) {
	if (pair < 0 || pair > 1) return;
	gLiveHaze[pair].shader = -1; // the next sky here starts from its own tag
	gPairFrame[pair] = 0;
	gPairAccumDt[pair] = 0.0;
	gPendingFboClearMask |= (1u << gPairPing[pair]) | (1u << gPairPong[pair]);
}

// Executed ONLY inside renderMarmaladeSkies() after OpenGL state is saved and
// GL_SCISSOR_TEST is disabled / GL_COLOR_WRITEMASK is all-true.
static void flushPendingFboClears(GLint prevFbo) {
	if (!gFboReady || gPendingFboClearMask == 0) {
		gPendingFboClearMask = 0;
		return;
	}
	glClearColor(0.0f, 0.0f, 0.0f, 1.0f);
	for (int i = 0; i < FBO_SLOTS; i++) {
		if (gPendingFboClearMask & (1u << i)) {
			glfn.glBindFramebuffer(GL_FRAMEBUFFER, gFbo[i]);
			glClear(GL_COLOR_BUFFER_BIT);
		}
	}
	glfn.glBindFramebuffer(GL_FRAMEBUFFER, (GLuint)prevFbo);
	gPendingFboClearMask = 0;
}

// Pure CPU state update — safe to call from console commands or AutoCycle (no GL calls!).
static void switchToShader(int newIdx) {
	if (gShaders.empty()) return;
	newIdx = ((newIdx % (int)gShaders.size()) + (int)gShaders.size()) % (int)gShaders.size();
	gAutoCycleAccum = 0.0f;
	gMapStock = false; // a pick by hand (or the map's own match) shows a custom sky until the next map

	if (newIdx == gCurrentShader) return;

	if (gFadeSec > 0.01f && gCurrentShader >= 0 && gCurrentShader < (int)gShaders.size()) {
		gPrevShader = gCurrentShader;
		gFadeT = 0.0f;
		// Hand the outgoing shader its live FBO pair and switch the incoming shader to the other pair.
		gPrevPair = gActivePair;
		gActivePair = 1 - gActivePair;
		queuePairClear(gActivePair);
	} else {
		gPrevShader = -1;
		gFadeT = 1.0f;
		queuePairClear(gActivePair);
	}
	gCurrentShader = newIdx;
	gDesiredShaderName = gShaders[gCurrentShader].name;
}

static bool ensureGLReady() {
	HGLRC curCtx = wglGetCurrentContext();
	if (!curCtx) return false;

	if (curCtx != gLastCtx) {
		if (gCurrentShader >= 0 && gCurrentShader < (int)gShaders.size())
			gDesiredShaderName = gShaders[gCurrentShader].name;

		clearShaders(false);
		gSkyView[0] = gSkyView[1] = {}; // these objects died with the old context
		gLiveHaze[0] = gLiveHaze[1] = LiveHaze();
		gLiveHazeFbo = 0;
		gNoiseBaked = false;
		gShapesFbo[0] = gShapesFbo[1] = 0;
		gShapesLayers[0] = gShapesLayers[1] = 0;
		gAudioTex = 0;
		gLastAudioUploadTime = -1.0;
		gProjectProg = 0;
		gViewProg = 0;
		for (int i = 0; i < FBO_SLOTS; i++) {
			gFbo[i] = 0;
			gFboTex[i] = 0;
		}
		gFboReady = false;
		gFboHdr = false;
		gGlReady = false;
		gLastCtx = curCtx;

		const char* ver = (const char*)glGetString(GL_VERSION);
		const char* ren = (const char*)glGetString(GL_RENDERER);
		gGlVersionStr = ver ? ver : "?";
		gGlRendererStr = ren ? ren : "";

		if (!loadGLFuncs()) {
			print("MarmaladeSkies: OpenGL shaders unavailable (GL %s).", gGlVersionStr.c_str());
			return false;
		}

		// Create 512x2 audio texture using our reserved high-range texture ID
		// (avoids colliding with Tribes 1.40's low texture IDs).
		GLint prevTex = 0, prevAlign = 4, prevRowLen = 0, prevSkipPix = 0, prevSkipRows = 0;
		glGetIntegerv(GL_TEXTURE_BINDING_2D, &prevTex);
		glGetIntegerv(GL_UNPACK_ALIGNMENT, &prevAlign);
		glGetIntegerv(GL_UNPACK_ROW_LENGTH, &prevRowLen);
		glGetIntegerv(GL_UNPACK_SKIP_PIXELS, &prevSkipPix);
		glGetIntegerv(GL_UNPACK_SKIP_ROWS, &prevSkipRows);

		gAudioTex = TEX_ID_AUDIO;
		glBindTexture(GL_TEXTURE_2D, gAudioTex);
		glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
		glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
		glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
		glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
		glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
		glPixelStorei(GL_UNPACK_ROW_LENGTH, 0);
		glPixelStorei(GL_UNPACK_SKIP_PIXELS, 0);
		glPixelStorei(GL_UNPACK_SKIP_ROWS, 0);
		unsigned char zero[2 * 512];
		memset(zero, 0, sizeof(zero));
		memset(zero + 512, 128, 512);
		glTexImage2D(GL_TEXTURE_2D, 0, GL_LUMINANCE, 512, 2, 0, GL_LUMINANCE, GL_UNSIGNED_BYTE, zero);

		glPixelStorei(GL_UNPACK_ALIGNMENT, prevAlign);
		glPixelStorei(GL_UNPACK_ROW_LENGTH, prevRowLen);
		glPixelStorei(GL_UNPACK_SKIP_PIXELS, prevSkipPix);
		glPixelStorei(GL_UNPACK_SKIP_ROWS, prevSkipRows);
		glBindTexture(GL_TEXTURE_2D, (GLuint)prevTex);

		gProjectProg = linkProgram(VERTEX_SHADER_120_SRC, PROJECT_SHADER_SRC, "project_fbo");
		if (gProjectProg) {
			gProjLocTex = glfn.glGetUniformLocation(gProjectProg, "uTex");
			gProjLocMode = glfn.glGetUniformLocation(gProjectProg, "uProjection");
			gProjLocAxis = glfn.glGetUniformLocation(gProjectProg, "uSkyAxis");
			gProjLocHdr = glfn.glGetUniformLocation(gProjectProg, "uHdr");
			gProjLocAlpha = glfn.glGetUniformLocation(gProjectProg, "uAlpha");
			gProjLocHaze = glfn.glGetUniformLocation(gProjectProg, "uHazeColor");
			gProjLocHorizon = glfn.glGetUniformLocation(gProjectProg, "uHorizonBlend");
			gProjLocFwd = glfn.glGetUniformLocation(gProjectProg, "uCamForward");
			gProjLocRight = glfn.glGetUniformLocation(gProjectProg, "uCamRight");
			gProjLocUp = glfn.glGetUniformLocation(gProjectProg, "uCamUp");
		}
		gViewProg = linkProgram(VERTEX_SHADER_120_SRC, VIEW_PROJECT_SHADER_SRC, "project_view");
		if (gViewProg) {
			gViewLocTex = glfn.glGetUniformLocation(gViewProg, "uTex");
			gViewLocAlpha = glfn.glGetUniformLocation(gViewProg, "uAlpha");
			gViewLocFit = glfn.glGetUniformLocation(gViewProg, "uFit");
			gViewLocFwd = glfn.glGetUniformLocation(gViewProg, "uCamForward");
			gViewLocRight = glfn.glGetUniformLocation(gViewProg, "uCamRight");
			gViewLocUp = glfn.glGetUniformLocation(gViewProg, "uCamUp");
		}

		initFeedbackFbos();
		loadAllShaders(!gEverLoaded || gReloadPending);
		gReloadPending = false;
		gGlReady = true;
	}

	// A failed function load also records gLastCtx. Never compile on that context.
	if (!gGlReady || !glfn.hasShaders) return false;
	if (gReloadPending) {
		gReloadPending = false;
		loadAllShaders(true);
		queuePairClear(0);
		queuePairClear(1);
	}

	return !gShaders.empty();
}

static void drawQuad(float x0, float y0, float x1, float y1) {
	glBegin(GL_QUADS);
	glVertex2f(x0, y0);
	glVertex2f(x1, y0);
	glVertex2f(x1, y1);
	glVertex2f(x0, y1);
	glEnd();
}

static void drawFullscreenQuad() {
	drawQuad(-1.0f, -1.0f, 1.0f, 1.0f);
}

static void mulRowMat3(const float* m, float x, float y, float z, float out[3]) {
	out[0] = x * m[0] + y * m[3] + z * m[6];
	out[1] = x * m[1] + y * m[4] + z * m[7];
	out[2] = x * m[2] + y * m[5] + z * m[8];
}

static void setBlendState(float alphaVal, bool forceAlphaBlend) {
	if (gBlendMode == 1) {
		glEnable(GL_BLEND);
		if (glfn.glBlendColor) {
			glfn.glBlendColor(0.0f, 0.0f, 0.0f, alphaVal);
			glBlendFunc(GL_CONSTANT_ALPHA, GL_ONE);
		} else {
			glBlendFunc(GL_SRC_ALPHA, GL_ONE);
		}
	} else if (forceAlphaBlend || alphaVal < 0.999f) {
		glEnable(GL_BLEND);
		if (glfn.glBlendColor) {
			glfn.glBlendColor(0.0f, 0.0f, 0.0f, alphaVal);
			glBlendFunc(GL_CONSTANT_ALPHA, GL_ONE_MINUS_CONSTANT_ALPHA);
		} else {
			glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
		}
	} else {
		glDisable(GL_BLEND);
	}
}

// Captures the music only while a sky on screen reads it.
static void listen(bool want) {
	if (want == gListening) return;
	gListening = want;
	gMusicDt = 0.0;
	if (want) gAudio.start(gExcludeGameAudio);
	else gAudio.stop();
}

// Brings gSnap and gAudioTex up to date for a sky about to draw with them, and leaves unit 0 active. Working out the
// spectrum costs more than the rest of a frame does, so frames that only show an earlier picture go without.
static void hearMusic(const ShaderEntry& sh) {
	if (!sh.music) return;
	do {
		gAudio.updateSnapshot(gMusicDt, gGain, gSpeed, gSnap);
		gMusicDt -= 0.1; // the most one call moves on by
	} while (gMusicDt > 0.0);
	gMusicDt = 0.0;
	glfn.glActiveTexture(GL_TEXTURE0);
	// At most ~125 uploads a second: the spectrum itself changes ~93 times.
	if (gLastAudioUploadTime >= 0.0 && gWallClockSec - gLastAudioUploadTime < 0.008) return;
	glBindTexture(GL_TEXTURE_2D, gAudioTex);
	glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, 512, 2, GL_LUMINANCE, GL_UNSIGNED_BYTE, gSnap.tex);
	gLastAudioUploadTime = gWallClockSec;
}

static void bindShaderUniforms(const ShaderProgram& sh, int frame, float dt, float resW, float resH,
	float alphaVal, const float camFwd[3], const float camRight[3], const float camUp[3],
	const float haze[3], const float* channels = NULL) {
	if (sh.locTime >= 0) glfn.glUniform1f(sh.locTime, gElapsed > FLT_MAX ? FLT_MAX : (float)gElapsed);
	if (sh.locTimeDelta >= 0) glfn.glUniform1f(sh.locTimeDelta, dt);
	if (sh.locFrame >= 0) glfn.glUniform1i(sh.locFrame, frame);
	if (sh.locRes >= 0) {
		if (sh.resIsVec3)
			glfn.glUniform3f(sh.locRes, resW, resH, 1.0f);
		else
			glfn.glUniform2f(sh.locRes, resW, resH);
	}
	if (sh.locMouse >= 0 && glfn.glUniform4f) glfn.glUniform4f(sh.locMouse, 0.0f, 0.0f, 0.0f, 0.0f);
	if (sh.locDate >= 0 && glfn.glUniform4f) {
		SYSTEMTIME st;
		GetLocalTime(&st);
		float secs = (float)(st.wHour * 3600 + st.wMinute * 60 + st.wSecond) + (float)st.wMilliseconds * 0.001f;
		glfn.glUniform4f(sh.locDate, (float)st.wYear, (float)(st.wMonth - 1), (float)st.wDay, secs);
	}
	if (sh.locSampleRate >= 0) glfn.glUniform1f(sh.locSampleRate, (float)gSnap.sampleRate);
	if (sh.locChanRes >= 0 && glfn.glUniform3fv && !channels) {
		const float ch1 = sh.usesFeedback ? (float)FBO_SIZE : 0.0f;
		const float ch1z = sh.usesFeedback ? 1.0f : 0.0f;
		const float cres[12] = {
			512.0f, 2.0f, 1.0f,
			ch1, ch1, ch1z,
			0.0f, 0.0f, 0.0f,
			0.0f, 0.0f, 0.0f
		};
		glfn.glUniform3fv(sh.locChanRes, 4, cres);
	}
	if (sh.locChanRes >= 0 && channels) glfn.glUniform3fv(sh.locChanRes, 4, channels);
	if (sh.locAudio >= 0 && !channels) glfn.glUniform1i(sh.locAudio, 0);
	if (sh.locBass >= 0) glfn.glUniform1f(sh.locBass, gSnap.bass);
	if (sh.locMid >= 0) glfn.glUniform1f(sh.locMid, gSnap.mid);
	if (sh.locTreble >= 0) glfn.glUniform1f(sh.locTreble, gSnap.treble);
	if (sh.locEnergy >= 0) glfn.glUniform1f(sh.locEnergy, gSnap.energy);
	if (sh.locBeat >= 0) glfn.glUniform1f(sh.locBeat, gSnap.beat);
	if (sh.locBassTime >= 0) glfn.glUniform1f(sh.locBassTime, gSnap.bassTime);
	if (sh.locMidTime >= 0) glfn.glUniform1f(sh.locMidTime, gSnap.midTime);
	if (sh.locTrebleTime >= 0) glfn.glUniform1f(sh.locTrebleTime, gSnap.trebleTime);
	if (sh.locBeatTime >= 0) glfn.glUniform1f(sh.locBeatTime, gSnap.beatTime);
	if (sh.locHazeColor >= 0) glfn.glUniform3f(sh.locHazeColor, haze[0], haze[1], haze[2]);
	if (sh.locHorizonBlend >= 0) glfn.glUniform1f(sh.locHorizonBlend, gHorizonBlend);
	if (sh.locProjection >= 0) glfn.glUniform1i(sh.locProjection, gProjection);
	if (sh.locAlpha >= 0) glfn.glUniform1f(sh.locAlpha, alphaVal);
	if (sh.locCamFwd >= 0) glfn.glUniform3f(sh.locCamFwd, camFwd[0], camFwd[1], camFwd[2]);
	if (sh.locCamRight >= 0) glfn.glUniform3f(sh.locCamRight, camRight[0], camRight[1], camRight[2]);
	if (sh.locCamUp >= 0) glfn.glUniform3f(sh.locCamUp, camUp[0], camUp[1], camUp[2]);
	if (sh.locNoise >= 0) glfn.glUniform1i(sh.locNoise, NOISE_UNIT);
	if (sh.locShapes >= 0) glfn.glUniform1i(sh.locShapes, SHAPES_UNIT);
}

// Puts a sky's shape map on SHAPES_UNIT, first drawing its layers from `layer` up to `end` (parts of one will do) for the
// current gElapsed, and leaves unit 0 active. Drawing changes the framebuffer, viewport, program and blending: set those
// up for the sky itself afterwards.
static void useShapes(const ShaderEntry& sh, int pair, float layer, float end) {
	if (!sh.shapes.program) return;
	glfn.glActiveTexture(GL_TEXTURE0 + SHAPES_UNIT);
	glBindTexture(GL_TEXTURE_2D, TEX_ID_SHAPES_BASE + (GLuint)pair);
	glfn.glActiveTexture(GL_TEXTURE0);
	if (layer >= end) return;
	if (gShapesLayers[pair] != sh.shapeLayers) {
		gShapesLayers[pair] = sh.shapeLayers;
		glBindTexture(GL_TEXTURE_2D, TEX_ID_SHAPES_BASE + (GLuint)pair);
		glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
		glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
		glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_REPEAT);
		glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
		glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA16, SHAPES_W, SHAPES_H * sh.shapeLayers, 0, GL_RGBA, GL_UNSIGNED_SHORT, NULL);
		if (!gShapesFbo[pair]) glfn.glGenFramebuffers(1, &gShapesFbo[pair]);
		glfn.glBindFramebuffer(GL_FRAMEBUFFER, gShapesFbo[pair]);
		glfn.glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, TEX_ID_SHAPES_BASE + (GLuint)pair, 0);
		if (glfn.glCheckFramebufferStatus(GL_FRAMEBUFFER) != GL_FRAMEBUFFER_COMPLETE) {
			glfn.hasShapes = false; // the skies work their shapes out at every step instead, once reloaded
			gReloadPending = true;
			return;
		}
	}
	static const float none[3] = { 0.0f, 0.0f, 0.0f };
	glfn.glBindFramebuffer(GL_FRAMEBUFFER, gShapesFbo[pair]);
	glViewport(0, 0, SHAPES_W, SHAPES_H * sh.shapeLayers);
	glDisable(GL_BLEND);
	glfn.glUseProgram(sh.shapes.program);
	bindShaderUniforms(sh.shapes, 0, 0.0f, 1.0f, 1.0f, 1.0f, none, none, none, none);
	const float row = 2.0f / (float)sh.shapeLayers;
	drawQuad(-1.0f, row * layer - 1.0f, 1.0f, row * end - 1.0f);
}

// Fills the noise texture once per context. The GPU draws it, so every value rounds exactly like the hash in the
// shaders and the clouds stay where they were. Call with the OpenGL state saved, on unit NOISE_UNIT's 3D binding.
static void bakeNoise(GLint prevFbo) {
	gNoiseBaked = true;
	const GLuint prog = linkProgram(VERTEX_SHADER_120_SRC,
		"#version 120\n"
		"uniform float uZ;\n"
		"float hash3(vec3 c) {\n"
		"    vec3 p = fract(c * vec3(0.1031, 0.1030, 0.0973));\n"
		"    p += dot(p, p.yxz + 33.33);\n"
		"    return fract((p.x + p.y) * p.z);\n"
		"}\n"
		"void main() {\n"
		"    vec2 a = floor(gl_FragCoord.xy), b = mod(a + 1.0, 128.0);\n"
		"    gl_FragColor = vec4(hash3(vec3(a, uZ)), hash3(vec3(b.x, a.y, uZ)), hash3(vec3(a.x, b.y, uZ)), hash3(vec3(b, uZ)));\n"
		"}\n", "noise");
	GLuint fbo = 0;
	glfn.glActiveTexture(GL_TEXTURE0);
	glBindTexture(GL_TEXTURE_2D, TEX_ID_NOISE_SLICE);
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
	glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA16, NOISE_SIZE, NOISE_SIZE, 0, GL_RGBA, GL_UNSIGNED_SHORT, NULL);
	glfn.glGenFramebuffers(1, &fbo);
	glfn.glBindFramebuffer(GL_FRAMEBUFFER, fbo);
	glfn.glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, TEX_ID_NOISE_SLICE, 0);
	const bool ok = prog && glfn.glCheckFramebufferStatus(GL_FRAMEBUFFER) == GL_FRAMEBUFFER_COMPLETE;
	if (ok) {
		glfn.glActiveTexture(GL_TEXTURE0 + NOISE_UNIT);
		glTexParameteri(GL_TEXTURE_3D, GL_TEXTURE_MIN_FILTER, GL_NEAREST); // it repeats by default
		glTexParameteri(GL_TEXTURE_3D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
		glfn.glTexImage3D(GL_TEXTURE_3D, 0, GL_RGBA16, NOISE_SIZE, NOISE_SIZE, NOISE_SIZE, 0,
			GL_RGBA, GL_UNSIGNED_SHORT, NULL);
		glDisable(GL_BLEND);
		glViewport(0, 0, NOISE_SIZE, NOISE_SIZE);
		glfn.glUseProgram(prog);
		const GLint locZ = glfn.glGetUniformLocation(prog, "uZ");
		for (int z = 0; z < NOISE_SIZE; ++z) {
			glfn.glUniform1f(locZ, (float)z);
			drawFullscreenQuad();
			glfn.glCopyTexSubImage3D(GL_TEXTURE_3D, 0, 0, 0, z, 0, 0, NOISE_SIZE, NOISE_SIZE);
		}
	} else {
		glfn.hasNoise = false; // the skies hash instead, once reloaded
		gReloadPending = true;
	}
	glfn.glUseProgram(0);
	if (prog) glfn.glDeleteProgram(prog);
	glfn.glBindFramebuffer(GL_FRAMEBUFFER, (GLuint)prevFbo);
	glfn.glDeleteFramebuffers(1, &fbo);
	glfn.glActiveTexture(GL_TEXTURE0);
	glBindTexture(GL_TEXTURE_2D, 0);
	const GLuint slice = TEX_ID_NOISE_SLICE;
	glDeleteTextures(1, &slice);
}

static void drawProjectedTexture(GLuint texId, bool useHdrTonemap, float alphaVal, bool forceBlend,
	const float camFwd[3], const float camRight[3], const float camUp[3], const float haze[3],
	const float* axis = NULL) {
	if (!gProjectProg) return;
	setBlendState(alphaVal, forceBlend);
	glfn.glActiveTexture(GL_TEXTURE0);
	glBindTexture(GL_TEXTURE_2D, texId);
	glfn.glUseProgram(gProjectProg);
	if (gProjLocTex >= 0) glfn.glUniform1i(gProjLocTex, 0);
	if (gProjLocMode >= 0) glfn.glUniform1i(gProjLocMode, axis ? 3 : gProjection);
	if (axis && gProjLocAxis >= 0) glfn.glUniform3f(gProjLocAxis, axis[0], axis[1], axis[2]);
	if (gProjLocHdr >= 0) glfn.glUniform1i(gProjLocHdr, useHdrTonemap ? 1 : 0);
	if (gProjLocAlpha >= 0) glfn.glUniform1f(gProjLocAlpha, alphaVal);
	if (gProjLocHaze >= 0) glfn.glUniform3f(gProjLocHaze, haze[0], haze[1], haze[2]);
	if (gProjLocHorizon >= 0) glfn.glUniform1f(gProjLocHorizon, gHorizonBlend);
	if (gProjLocFwd >= 0) glfn.glUniform3f(gProjLocFwd, camFwd[0], camFwd[1], camFwd[2]);
	if (gProjLocRight >= 0) glfn.glUniform3f(gProjLocRight, camRight[0], camRight[1], camRight[2]);
	if (gProjLocUp >= 0) glfn.glUniform3f(gProjLocUp, camUp[0], camUp[1], camUp[2]);
	drawFullscreenQuad();
	gCovered = true;
}

#include "multipass.h"

static float dot3(const float a[3], const float b[3]) {
	return a[0] * b[0] + a[1] * b[1] + a[2] * b[2];
}

static void cross3(const float a[3], const float b[3], float out[3]) {
	out[0] = a[1] * b[2] - a[2] * b[1];
	out[1] = a[2] * b[0] - a[0] * b[2];
	out[2] = a[0] * b[1] - a[1] * b[0];
}

// How far the live screen reaches into the cached view on each axis; above 1 is outside it.
// The mapping is projective, so the four corners bound the whole screen.
static void viewReach(const ViewBasis& v, const float F[3], const float R[3], const float U[3], float reach[2]) {
	reach[0] = reach[1] = 0.0f;
	for (int c = 0; c < 4; ++c) {
		const float sx = (c & 1) ? 1.0f : -1.0f, sy = (c & 2) ? 1.0f : -1.0f;
		float d[3];
		for (int i = 0; i < 3; ++i) d[i] = F[i] + sx * R[i] + sy * U[i];
		const float z = dot3(d, v.invZ);
		reach[0] = (std::max)(reach[0], z > 0.0f ? fabsf(dot3(d, v.invX)) / z : 1e6f);
		reach[1] = (std::max)(reach[1], z > 0.0f ? fabsf(dot3(d, v.invY)) / z : 1e6f);
	}
}

// True when this pair should advance its animation now. dt then covers all skipped frames.
static bool updateDue(int pair, int frame, float& dt, bool force = false, float rate = (float)gSkyRate) {
	double& accum = gPairAccumDt[pair];
	accum += (double)dt;
	// A tenth of a frame too early is close enough: at 60 FPS half the frames are, and the sky would stand still for each.
	if (!force && frame > 0 && rate > 0.0f && accum + 0.1 * (double)dt < 1.0 / (double)rate) return false;
	dt = (float)(accum > 0.1 ? 0.1 : accum);
	accum = 0.0;
	return true;
}

// The basis that maps a view direction to a picture drawn with camera F, R, U.
// d = k * (F + x*R + y*U) inverts to x = d.(UxF) / d.(RxU), y = d.(FxR) / d.(RxU).
// The triple product's sign depends on the basis handedness; make invZ point forward.
static void invertBasis(const float F[3], const float R[3], const float U[3], ViewBasis& n) {
	cross3(U, F, n.invX);
	cross3(F, R, n.invY);
	cross3(R, U, n.invZ);
	if (dot3(n.invZ, F) < 0.0f)
		for (int i = 0; i < 3; ++i) { n.invX[i] = -n.invX[i]; n.invY[i] = -n.invY[i]; n.invZ[i] = -n.invZ[i]; }
}

static void trackCamera(SkyView& v, const float* const cam[3], float dt) {
	const float eps = 1e-6f * sqrtf(dot3(cam[0], cam[0]));
	const float follow = 1.0f - expf(-dt / 0.02f); // smooths the uneven steps of the mouse
	const bool cut = dot3(cam[0], v.seen[0]) < 0.7f * dot3(cam[0], cam[0]); // 45 degrees at once: another view, no turn
	bool moved = false;
	for (int b = 0; b < 3; ++b) {
		for (int i = 0; i < 3; ++i) {
			const float change = cam[b][i] - v.seen[b][i];
			if (fabsf(change) > eps) moved = true;
			v.turn[b][i] += (change / (std::max)(dt, 1e-4f) - v.turn[b][i]) * follow;
		}
	}
	if (moved)
		for (int b = 0; b < 3; ++b) memcpy(v.seen[b], cam[b], sizeof(v.seen[b]));
	v.heldFor = moved ? 0.0f : v.heldFor + dt;
	if (cut || v.heldFor > 0.03f) memset(v.turn, 0, sizeof(v.turn));
}

// The camera after `ahead` more seconds of turning as it does now.
static void futureCamera(const SkyView& v, float ahead, float cam[3][3]) {
	// Adding the turn as a straight line falls short of the angle a, reaching only atan(a): add tan(a) instead.
	const float speed = sqrtf(dot3(v.turn[0], v.turn[0]) / dot3(v.seen[0], v.seen[0]));
	if (speed > 1e-3f) ahead = tanf((std::min)(1.2f, speed * ahead)) / speed;
	for (int k = 0; k < 3; ++k)
		for (int i = 0; i < 3; ++i) cam[k][i] = v.seen[k][i] + v.turn[k][i] * ahead;
}

// How far the screen will then reach into picture b on each axis.
static void futureReach(const SkyView& v, const ViewBasis& b, float ahead, float reach[2]) {
	float cam[3][3];
	futureCamera(v, ahead, cam);
	viewReach(b, cam[0], cam[1], cam[2], reach);
}

// The shape map does not shrink with the picture: a layer always costs about as much as a full-size strip, so it is drawn
// in as many parts as make each cost no more than one of the picture's strips.
static int layerParts(float fine) { return (int)ceilf(1.0f / fine); }

// All the strips of a redraw: the parts of the shape map's layers, then the picture's.
static int allStrips(const SkyView& v, float fine) { return v.layers * layerParts(fine) + VIEW_STRIPS; }

// How many frames a redraw takes: its whole interval, or if urgent an 80th of a second and 8 frames at most. And the most
// strips one of them may draw: no more GPU time than half of what the rest of the frame takes. A slow sky lengthens the
// frame, and catching up would only lengthen the next one too.
static int redrawFrames(const SkyView& v, float dt, float rate, bool urgent, float fine, int& most) {
	int frames = (int)(std::min)(1e6f, (std::max)(1.0f, 1.0f / (dt * (urgent ? 80.0f : rate)) + 0.01f));
	if (urgent) frames = (std::min)(frames, 8);
	const int all = most = allStrips(v, fine);
	if (v.stripSec > 0.0f) most = (std::max)(1, (int)(std::min)((float)all, 0.5f * (dt - v.lastSec) / (v.stripSec * fine)));
	return (std::max)(frames, (all + most - 1) / most);
}

// Strips to draw this frame. A redraw is spread evenly over its interval, but a strip or two are too little work to fill
// a fast graphics card, so they are saved up for a quarter of a millisecond's worth (an eighth, if not measured yet).
static int stripsNow(SkyView& v, float dt, float rate) {
	const float stripSec = v.stripSec * v.fine;
	int most;
	const int frames = redrawFrames(v, dt, rate, v.urgent, v.fine, most);
	v.owed += (float)allStrips(v, v.fine) / (float)frames;
	const int left = VIEW_STRIPS - v.strip;
	int batch = VIEW_STRIPS / 8;
	if (stripSec > 0.0f) batch = (std::min)(batch, (int)ceilf(0.00025f / stripSec));
	const int due = (int)(v.owed + 0.01f);
	if (due < (std::min)((std::min)(batch, most), left)) return 0;
	const int strips = (std::min)((std::min)(due, most), left);
	v.owed -= (float)strips;
	return strips;
}

// What the next `strips` cost, in full-size strips.
static float stripWork(const SkyView& v, int strips) {
	const int parts = (std::min)((std::max)(0, -v.strip), strips);
	return (float)parts / (float)layerParts(v.fine) + (float)(strips - parts) * v.fine;
}

// Returns false if the cache is unavailable and the caller must draw directly.
static bool renderCachedView(const ShaderEntry& sh, int pair, float dt, const GLint vp[4], GLint prevFbo,
	float alphaVal, bool forceBlend, const float camFwd[3], const float camRight[3],
	const float camUp[3], const float haze[3], bool& advanced) {
	if (!glfn.hasFbo || !gViewProg || vp[2] < 1 || vp[3] < 1) return false;
	SkyView& v = gSkyView[pair];
	const float frameDt = dt;
	// A border of 1/16 of the screen on each side absorbs slow turning between updates.
	const int borderX = vp[2] / 16, borderY = vp[3] / 16;
	const int width = vp[2] + 2 * borderX, height = vp[3] + 2 * borderY;
	const int quality = gSkyQuality * (sh.viewQuality ? sh.viewQuality : 100) / 100;
	bool resized = false;
	if (!ensureSkyView(pair, (std::max)(1, width * quality / 100),
		(std::max)(1, height * quality / 100), resized)) {
		glfn.glBindFramebuffer(GL_FRAMEBUFFER, (GLuint)prevFbo);
		return false;
	}

	// A new size or a new shader on this pair has nothing to show yet: draw it whole now.
	const bool restart = resized || gPairFrame[pair] == 0;
	const float* const cam[3] = { camFwd, camRight, camUp };
	if (restart) {
		v.drawing = false;
		v.stripSec = 0.0f; // another sky, or another size: forget the cost, and the reading still on its way
		v.timed = v.lastSec = 0.0f;
		for (int b = 0; b < 3; ++b) memcpy(v.seen[b], cam[b], sizeof(v.seen[b]));
	}
	trackCamera(v, cam, frameDt);
	v.layers = sh.shapes.program ? sh.shapeLayers : 0;

	// Slow clouds (the "rate" tag) barely move between redraws, and turning only moves the picture, so redraw as often
	// as the clouds need at this Speed. Redraw early, and quickly, when the camera is about to leave the picture, zooms,
	// or has just stopped (a picture drawn for the exact view is sharpest), but never more than 60 times a second:
	// redrawing every frame of a fast turn would saturate the GPU. Uncovered edges repeat until then.
	// While it moves, 10 a second is the least: a picture that must last longer has to be wider, and so blurrier.
	const float least = v.heldFor < 0.03f ? 10.0f : 4.0f;
	const float rate = (std::min)((float)gSkyRate, sh.viewRate > 0 ? (std::max)(least, sh.viewRate * gSpeed) : 1e6f);
	auto showSec = [&](bool urgent, float fine) { // from the start of a redraw until it is on screen
		int most;
		const int frames = redrawFrames(v, frameDt, rate, urgent, fine, most);
		return (float)(frames - 1) * (frameDt - v.lastSec + (float)allStrips(v, fine) / (float)frames * v.stripSec * fine);
	};
	// A graphics card too slow to finish within 30 ms draws fewer pixels while the view turns, down to a quarter. A redraw
	// takes whole frames, so the first guess can be one too many.
	float shows = showSec(true, 1.0f), fine = 1.0f;
	for (int guess = 0; guess < 4 && v.heldFor < 0.03f && shows > 0.03f && fine > 0.25f; ++guess) {
		fine = (std::max)(0.25f, fine * 0.03f / shows);
		shows = showSec(true, fine);
	}
	bool early = false, urgent = false;
	if (!restart) {
		float reach[2], later[2];
		futureReach(v, v.shown, shows + 2.0f * frameDt, reach);
		const float zoom = sqrtf(dot3(camRight, camRight) / dot3(v.drawn[1], v.drawn[1]));
		early = reach[0] > 1.0f || reach[1] > 1.0f || fabsf(zoom - 1.0f) > 0.01f ||
			(v.heldFor > 0.03f && (!v.exact || memcmp(v.drawn, v.seen, sizeof(v.drawn)) != 0));
		// Even one that is due anyway cannot take its time if the camera would leave the picture before it shows.
		futureReach(v, v.shown, 2.0f / rate, later);
		urgent = early || later[0] > 1.0f || later[1] > 1.0f;
	}
	if (!urgent) {
		fine = 1.0f;
		shows = showSec(false, 1.0f);
	}
	// A redraw spread over its interval would show too late, and for where the camera was: start again.
	const bool overtaken = v.drawing && !v.urgent && early;
	advanced = false;
	if (v.drawing && !overtaken) {
		gPairAccumDt[pair] += (double)dt; // the next interval counts from this redraw's start
	} else {
		advanced = updateDue(pair, gPairFrame[pair], dt,
			restart || overtaken || (early && gPairAccumDt[pair] + dt >= 1.0 / 60.0), rate);
	}
	if (advanced) {
		v.urgent = urgent;
		v.fine = fine;
		// Expect the camera to keep turning as it does now. Aim the picture near the middle of what the screen will pass
		// over from when it shows until the next one can (a little short of it: turns end, and no aim holds for longer
		// than a tenth of a second), and spread the same pixels over a view wide enough for all of that. Standing still
		// gives exactly screen resolution. The numbers did best in a simulation of aiming at 280 FPS.
		const float lasts = shows + (std::max)(shows, 1.75f / (urgent ? (std::max)(40.0f, rate) : rate));
		const float rest[2] = { (float)width / (float)vp[2], (float)height / (float)vp[3] };
		float aim[3][3], first[2], last[2];
		futureCamera(v, (std::min)(0.1f, 0.4f * (shows + lasts)), aim);
		ViewBasis& n = v.next;
		n.width = (int)((float)v.width * sqrtf(fine) + 0.5f);
		n.height = (int)((float)v.height * sqrtf(fine) + 0.5f);
		ViewBasis exact;
		invertBasis(aim[0], aim[1], aim[2], exact);
		futureReach(v, exact, shows, first);
		futureReach(v, exact, lasts, last);
		for (int i = 0; i < 2; ++i)
			n.scale[i] = (std::max)(rest[i], (std::min)(2.0f, (std::max)(first[i], last[i]) * 1.05f));
		memcpy(v.drawn, v.seen, sizeof(v.drawn));
		v.exact = v.heldFor > 0.03f;
		for (int i = 0; i < 3; ++i) {
			v.fwd[i] = aim[0][i];
			v.right[i] = aim[1][i] * n.scale[0];
			v.up[i] = aim[2][i] * n.scale[1];
		}
		invertBasis(v.fwd, v.right, v.up, n);
		// Every strip uses the time, audio and haze of the redraw's start, so strips meet without seams.
		hearMusic(sh);
		v.elapsed = gElapsed;
		v.snap = gSnap;
		memcpy(v.haze, haze, sizeof(v.haze));
		v.dt = dt;
		v.frame = gPairFrame[pair];
		if (sh.locAudio >= 0) {
			glfn.glActiveTexture(GL_TEXTURE0);
			glBindTexture(GL_TEXTURE_2D, v.audioTex);
			glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, 512, 2, GL_LUMINANCE, GL_UNSIGNED_BYTE, v.snap.tex);
		}
		v.drawing = true;
		v.strip = VIEW_STRIPS - allStrips(v, fine);
		v.owed = 0.0f;
	}
	int strips = 0;
	if (v.drawing) {
		if (v.timed > 0.0f) {
			GLint ready = 0, ns = 0;
			glfn.glGetQueryObjectiv(v.timer, GL_QUERY_RESULT_AVAILABLE, &ready);
			if (ready) {
				glfn.glGetQueryObjectiv(v.timer, GL_QUERY_RESULT, &ns);
				const float sec = (float)ns * 1e-9f / v.timed;
				v.stripSec = v.stripSec > 0.0f ? v.stripSec + (sec - v.stripSec) * 0.25f : sec;
				v.timed = 0.0f;
			}
		}
		strips = restart ? VIEW_STRIPS - v.strip : stripsNow(v, frameDt, rate);
	}
	const float work = stripWork(v, strips);
	if (strips > 0) {
		GLint otherQuery = 1;
		if (glfn.hasTimer && v.timed <= 0.0f) glfn.glGetQueryiv(GL_TIME_ELAPSED, GL_CURRENT_QUERY, &otherQuery);
		const bool timing = !otherQuery; // only one may run: leave another plugin's alone
		if (timing) {
			if (!v.timer) glfn.glGenQueries(1, &v.timer);
			glfn.glBeginQuery(GL_TIME_ELAPSED, v.timer);
		}
		std::swap(gElapsed, v.elapsed); // bindShaderUniforms reads the globals
		std::swap(gSnap, v.snap);
		const int begin = (std::max)(0, v.strip), end = v.strip + strips;
		const float layers = (float)v.layers, parts = (float)layerParts(v.fine);
		useShapes(sh, pair, layers + (float)v.strip / parts, layers + (float)(std::min)(0, end) / parts);
		if (end > 0) {
			const int w = v.next.width, h = v.next.height;
			glfn.glBindFramebuffer(GL_FRAMEBUFFER, v.fbo[1 - v.front]);
			glViewport(0, 0, w, h);
			glDisable(GL_BLEND);
			glfn.glActiveTexture(GL_TEXTURE0);
			glBindTexture(GL_TEXTURE_2D, v.audioTex);
			glfn.glUseProgram(sh.program);
			bindShaderUniforms(sh, v.frame, v.dt, (float)w, (float)h, 1.0f, v.fwd, v.right, v.up, v.haze);
			// Vertical strips: each crosses the horizon, where most skies spend their time, so
			// strips cost about the same. Edges fall on even pixel columns, and vRay is linear in
			// vNdc, so a part of the quad shades exactly the pixels the whole quad would.
			const int col0 = (w * begin / VIEW_STRIPS) & ~1;
			const int col1 = end == VIEW_STRIPS ? w : (w * end / VIEW_STRIPS) & ~1;
			drawQuad(-1.0f + 2.0f * (float)col0 / (float)w, -1.0f, -1.0f + 2.0f * (float)col1 / (float)w, 1.0f);
		}
		std::swap(gElapsed, v.elapsed);
		std::swap(gSnap, v.snap);
		if (timing) {
			glfn.glEndQuery(GL_TIME_ELAPSED);
			v.timed = work;
		}
		v.strip = end;
		if (end == VIEW_STRIPS) {
			v.drawing = false;
			v.front = 1 - v.front;
			v.shown = v.next;
		}
		glfn.glBindFramebuffer(GL_FRAMEBUFFER, (GLuint)prevFbo);
		glViewport(vp[0], vp[1], vp[2], vp[3]);
	}

	v.lastSec = work * v.stripSec;

	const ViewBasis& b = v.shown;
	setBlendState(alphaVal, forceBlend);
	glfn.glActiveTexture(GL_TEXTURE0);
	glBindTexture(GL_TEXTURE_2D, v.tex[v.front]);
	glfn.glUseProgram(gViewProg);
	if (gViewLocTex >= 0) glfn.glUniform1i(gViewLocTex, 0);
	if (gViewLocAlpha >= 0) glfn.glUniform1f(gViewLocAlpha, alphaVal);
	if (gViewLocFit >= 0) glfn.glUniform4f(gViewLocFit, 0.5f * (float)b.width / (float)v.width, 0.5f * (float)b.height / (float)v.height,
		1.0f - 1.0f / (float)b.width, 1.0f - 1.0f / (float)b.height);
	const GLint loc[3] = { gViewLocFwd, gViewLocRight, gViewLocUp };
	for (int i = 0; i < 3; ++i) // the live camera, seen from the picture's
		if (loc[i] >= 0) glfn.glUniform3f(loc[i], dot3(cam[i], b.invX), dot3(cam[i], b.invY), dot3(cam[i], b.invZ));
	drawFullscreenQuad();
	gCovered = true;
	return true;
}

static void renderShaderPass(const ShaderEntry& sh, int fboPair, float dt, const GLint vp[4], GLint prevFbo,
	float alphaVal, bool forceBlend, const float camFwd[3], const float camRight[3],
	const float camUp[3], const float haze[3]) {
	int& frame = gPairFrame[fboPair];
	bool advanced = true;

	if (!sh.passes.empty()) {
		hearMusic(sh);
		if (!renderToy(sh, fboPair, frame, dt, vp, prevFbo, alphaVal, forceBlend,
			camFwd, camRight, camUp, haze)) return;
	} else if (sh.usesFeedback && gFboReady && gProjectProg) {
		int& ping = gPairPing[fboPair];
		int& pong = gPairPong[fboPair];
		advanced = updateDue(fboPair, frame, dt);
		if (advanced) {
			hearMusic(sh);
			// Pass 1: update HDR ping-pong FBO on this shader's dedicated pair
			glfn.glBindFramebuffer(GL_FRAMEBUFFER, gFbo[pong]);
			glViewport(0, 0, FBO_SIZE, FBO_SIZE);
			glDisable(GL_BLEND);

			glfn.glActiveTexture(GL_TEXTURE0);
			glBindTexture(GL_TEXTURE_2D, gAudioTex);
			glfn.glActiveTexture(GL_TEXTURE1);
			glBindTexture(GL_TEXTURE_2D, gFboTex[ping]);

			glfn.glUseProgram(sh.program);
			bindShaderUniforms(sh, frame, dt, (float)FBO_SIZE, (float)FBO_SIZE, 1.0f, camFwd, camRight, camUp, haze);
			glfn.glUniform1i(sh.locPrevFrame, 1);
			drawFullscreenQuad();

			int tmp = ping;
			ping = pong;
			pong = tmp;

			glfn.glBindFramebuffer(GL_FRAMEBUFFER, (GLuint)prevFbo);
			glViewport(vp[0], vp[1], vp[2], vp[3]);
		}

		// Pass 2: project FBO onto 3D sky every game frame (smooth camera at any FPS)
		drawProjectedTexture(gFboTex[ping], gFboHdr, alphaVal, forceBlend, camFwd, camRight, camUp, haze);
	} else if (sh.project2D && gFboReady && gProjectProg) {
		int slot = gPairPong[fboPair];
		advanced = updateDue(fboPair, frame, dt);
		if (advanced) {
			hearMusic(sh);
			// Pass 1: render 2D Shadertoy into FBO
			glfn.glBindFramebuffer(GL_FRAMEBUFFER, gFbo[slot]);
			glViewport(0, 0, FBO_SIZE, FBO_SIZE);
			glDisable(GL_BLEND);

			glfn.glActiveTexture(GL_TEXTURE0);
			glBindTexture(GL_TEXTURE_2D, gAudioTex);
			glfn.glUseProgram(sh.program);
			bindShaderUniforms(sh, frame, dt, (float)FBO_SIZE, (float)FBO_SIZE, 1.0f, camFwd, camRight, camUp, haze);
			drawFullscreenQuad();

			glfn.glBindFramebuffer(GL_FRAMEBUFFER, (GLuint)prevFbo);
			glViewport(vp[0], vp[1], vp[2], vp[3]);
		}

		// Pass 2: wrap onto 3D sky dome (Shadertoy output is already LDR, skip ACES)
		drawProjectedTexture(gFboTex[slot], false, alphaVal, forceBlend, camFwd, camRight, camUp, haze);
	} else if (sh.useViewCache && gSkyRate > 0 && renderCachedView(sh, fboPair, dt, vp, prevFbo, alphaVal,
		forceBlend, camFwd, camRight, camUp, haze, advanced)) {
		// drawn
	} else {
		hearMusic(sh);
		if (sh.shapes.program) {
			useShapes(sh, fboPair, 0.0f, (float)sh.shapeLayers);
			glfn.glBindFramebuffer(GL_FRAMEBUFFER, (GLuint)prevFbo);
			glViewport(vp[0], vp[1], vp[2], vp[3]);
		}
		glfn.glActiveTexture(GL_TEXTURE0);
		glBindTexture(GL_TEXTURE_2D, gAudioTex);
		setBlendState(alphaVal, forceBlend);
		glfn.glUseProgram(sh.program);
		bindShaderUniforms(sh, frame, dt, (float)vp[2], (float)vp[3], alphaVal, camFwd, camRight, camUp, haze);
		drawFullscreenQuad();
	}
	if (advanced && frame < INT_MAX) ++frame;
}

// Moves a pair's fog colour toward its sky's last measured one. Once a frame; activeHazeColor only reads.
static void stepLiveHaze(int pair, int shader, float dt) {
	LiveHaze& h = gLiveHaze[pair];
	const ShaderEntry& sh = gShaders[shader];
	if (!sh.liveHaze) return;
	if (h.shader != shader) {
		h.shader = shader;
		h.pending = false; // a readback still on its way is the last sky's
		h.sinceAsked = LIVE_HAZE_INTERVAL;
		for (int i = 0; i < 3; ++i) h.target[i] = h.mid[i] = h.color[i] = sh.haze[i];
	}
	const float a = 1.0f - expf(-dt / LIVE_HAZE_TAU);
	for (int i = 0; i < 3; ++i) {
		h.mid[i] += (h.target[i] - h.mid[i]) * a;
		h.color[i] += (h.mid[i] - h.color[i]) * a;
	}
}

// Collects the last readback and asks for the next. Call between saving and restoring the OpenGL state, after
// stepLiveHaze; only the pixel pack state is saved here. Without buffer objects the fog keeps the tag's colour.
static void measureLiveHaze(int pair, float dt, GLint prevFbo) {
	LiveHaze& h = gLiveHaze[pair];
	if (h.shader < 0 || h.shader >= (int)gShaders.size() || !glfn.hasPbo) return;
	const ShaderEntry& sh = gShaders[h.shader];
	h.sinceAsked += dt;
	// A flat sky is measured from its finished image, as wrapped onto the dome; flat on the screen it has no horizon.
	// ponytail: multipass folders and skies that read the screen position keep their tag's colour.
	const bool flat = (sh.usesFeedback || sh.project2D) && sh.passes.empty() && gProjectProg && gProjection != 2;
	if (!sh.liveHaze || !(sh.useViewCache || flat) || gCustomHazeOn || gMapHazeOnly || h.sinceAsked < LIVE_HAZE_INTERVAL) return;
	// Read only what the GPU has long finished, so the frame does not wait for it.
	if (h.pending && gFrameCounter - h.askedAt < 3) return;

	GLint prevPack = 0, prevAlign = 4, prevRowLen = 0, prevSkipPix = 0, prevSkipRows = 0;
	glGetIntegerv(GL_PIXEL_PACK_BUFFER_BINDING, &prevPack);
	glGetIntegerv(GL_PACK_ALIGNMENT, &prevAlign);
	glGetIntegerv(GL_PACK_ROW_LENGTH, &prevRowLen);
	glGetIntegerv(GL_PACK_SKIP_PIXELS, &prevSkipPix);
	glGetIntegerv(GL_PACK_SKIP_ROWS, &prevSkipRows);
	glPixelStorei(GL_PACK_ALIGNMENT, 1);
	glPixelStorei(GL_PACK_ROW_LENGTH, 0);
	glPixelStorei(GL_PACK_SKIP_PIXELS, 0);
	glPixelStorei(GL_PACK_SKIP_ROWS, 0);

	unsigned char px[LIVE_HAZE_W * LIVE_HAZE_H * 4];
	if (!h.pbo) {
		glfn.glGenBuffers(1, &h.pbo);
		glfn.glBindBuffer(GL_PIXEL_PACK_BUFFER, h.pbo);
		glfn.glBufferData(GL_PIXEL_PACK_BUFFER, sizeof(px), NULL, GL_STREAM_READ);
	}
	glfn.glBindBuffer(GL_PIXEL_PACK_BUFFER, h.pbo);
	if (h.pending) {
		glfn.glGetBufferSubData(GL_PIXEL_PACK_BUFFER, 0, sizeof(px), px);
		unsigned sum[3] = {};
		for (size_t i = 0; i < sizeof(px); ++i) if (i % 4 < 3) sum[i % 4] += px[i];
		for (int i = 0; i < 3; ++i) h.target[i] = (float)sum[i] / (255.0f * LIVE_HAZE_W * LIVE_HAZE_H);
		h.pending = false;
	}

	glfn.glActiveTexture(GL_TEXTURE0);
	bool ready = gLiveHazeFbo != 0;
	if (!ready) {
		glBindTexture(GL_TEXTURE_2D, TEX_ID_LIVE_HAZE);
		glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
		glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
		glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, LIVE_HAZE_W, LIVE_HAZE_H, 0, GL_RGBA, GL_UNSIGNED_BYTE, NULL);
		glfn.glGenFramebuffers(1, &gLiveHazeFbo);
	}
	glfn.glBindFramebuffer(GL_FRAMEBUFFER, gLiveHazeFbo);
	if (!ready) {
		glfn.glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, TEX_ID_LIVE_HAZE, 0);
		ready = glfn.glCheckFramebufferStatus(GL_FRAMEBUFFER) == GL_FRAMEBUFFER_COMPLETE;
		if (!ready) glfn.hasPbo = false; // do not try again: the fog keeps the tags' colours
	}
	if (ready) {
		glDisable(GL_BLEND);
		useShapes(sh, pair, 0.0f, 0.0f);
		glBindTexture(GL_TEXTURE_2D, gAudioTex);
		glfn.glUseProgram(sh.program);
		// Without its fog, and with the fixed tag as uHazeColor, the sky cannot see the colour measured from it.
		const float blend = gHorizonBlend;
		const int mode = gBlendMode;
		gHorizonBlend = 0.0f;
		gBlendMode = 0; // drawProjectedTexture would add to the last measurement
		const float up = tanf(0.0174532925f), half = tanf(3.14159265f / LIVE_HAZE_FACES);
		const int w = LIVE_HAZE_W / LIVE_HAZE_FACES;
		for (int f = 0; f < LIVE_HAZE_FACES; ++f) {
			const float az = ((float)f + 0.5f) * 6.2831853f / LIVE_HAZE_FACES, c = cosf(az), s = sinf(az);
			const float F[3] = { c, s, up }, R[3] = { -s * half, c * half, 0.0f }, U[3] = { 0.0f, 0.0f, up };
			glViewport(f * w, 0, w, LIVE_HAZE_H);
			if (flat) {
				drawProjectedTexture(gFboTex[sh.usesFeedback ? gPairPing[pair] : gPairPong[pair]], sh.usesFeedback && gFboHdr,
					1.0f, false, F, R, U, sh.haze);
				continue;
			}
			bindShaderUniforms(sh, gPairFrame[pair], dt, (float)LIVE_HAZE_W, (float)LIVE_HAZE_H, 1.0f, F, R, U, sh.haze);
			drawFullscreenQuad();
		}
		gHorizonBlend = blend;
		gBlendMode = mode;
		glReadPixels(0, 0, LIVE_HAZE_W, LIVE_HAZE_H, GL_RGBA, GL_UNSIGNED_BYTE, NULL); // into the buffer: returns at once
		h.pending = true;
		h.askedAt = gFrameCounter;
	}
	h.sinceAsked = 0.0;

	glfn.glBindFramebuffer(GL_FRAMEBUFFER, (GLuint)prevFbo);
	glfn.glBindBuffer(GL_PIXEL_PACK_BUFFER, (GLuint)prevPack);
	glPixelStorei(GL_PACK_ALIGNMENT, prevAlign);
	glPixelStorei(GL_PACK_ROW_LENGTH, prevRowLen);
	glPixelStorei(GL_PACK_SKIP_PIXELS, prevSkipPix);
	glPixelStorei(GL_PACK_SKIP_ROWS, prevSkipRows);
}

// A sky's own fog colour: the live one once it has started, else its tag; the map's for a sky without a tag.
static const float* skyHazeColor(int pair, int shader) {
	if (gMapHazeOnly || shader < 0 || shader >= (int)gShaders.size() || !gShaders[shader].hasHaze) return gMapHaze;
	const bool live = gShaders[shader].liveHaze && gLiveHaze[pair].shader == shader;
	return live ? gLiveHaze[pair].color : gShaders[shader].haze;
}

// The fog colour for the sky and the world: SetHaze's, else the sky's own (blended through a crossfade so the fog
// never jumps), else the map's. Returns false when it is just the map's, which then needs no writing back.
static bool activeHazeColor(float out[3]) {
	if (gCustomHazeOn) { memcpy(out, gCustomHaze, sizeof(gCustomHaze)); return true; }
	const float* cur = skyHazeColor(gActivePair, gCurrentShader);
	const float* prev = gFadeT < 1.0f ? skyHazeColor(gPrevPair, gPrevShader) : gMapHaze;
	const float t = gFadeT < 1.0f ? (gFadeT < 0.0f ? 0.0f : gFadeT) : 1.0f;
	const float w = t * t * (3.0f - 2.0f * t); // the skies' own crossfade curve, or the fog trails them as a greyer band
	for (int i = 0; i < 3; ++i) out[i] = prev[i] + (cur[i] - prev[i]) * w;
	return cur != gMapHaze || prev != gMapHaze;
}

static bool computeRawSkyLighting(SkyLightingInfo& out) {
	memset(&out, 0, sizeof(out));
	out.size = sizeof(out);
	out.hasMapLight = gHasMapLight ? 1 : 0;
	if (gHasMapLight) {
		memcpy(out.mapSunColor, gMapSunColor, sizeof(out.mapSunColor));
		memcpy(out.mapAmbientColor, gMapAmbColor, sizeof(out.mapAmbientColor));
	}
	if (!gEnabled || gMapStock || gShaders.empty()) return false;
	if (gCustomLightOn) {
		out.active = 1;
		out.weight = 1.0f;
		memcpy(out.sunColor, gCustomLightSun, sizeof(out.sunColor));
		memcpy(out.ambientColor, gCustomLightAmb, sizeof(out.ambientColor));
		if (gCustomLightHasDir) {
			memcpy(out.sunDir, gCustomLightDir, sizeof(out.sunDir));
		} else if (gCurrentShader >= 0 && gCurrentShader < (int)gShaders.size() && gShaders[gCurrentShader].hasLight) {
			memcpy(out.sunDir, gShaders[gCurrentShader].lightDir, sizeof(out.sunDir));
		} else {
			memcpy(out.sunDir, gCustomLightDir, sizeof(out.sunDir));
		}
		return true;
	}
	if (gMapLightOnly) return false;
	const ShaderEntry* cur = (gCurrentShader >= 0 && gCurrentShader < (int)gShaders.size() &&
		gShaders[gCurrentShader].hasLight) ? &gShaders[gCurrentShader] : NULL;
	const ShaderEntry* prev = (gFadeT < 1.0f && gPrevShader >= 0 && gPrevShader < (int)gShaders.size() &&
		gShaders[gPrevShader].hasLight) ? &gShaders[gPrevShader] : NULL;
	if (!cur && !prev) return false;
	const float t = gFadeT < 1.0f ? (gFadeT < 0.0f ? 0.0f : gFadeT) : 1.0f;
	if (cur && prev) {
		out.weight = 1.0f;
		float dx = prev->lightDir[0] + (cur->lightDir[0] - prev->lightDir[0]) * t;
		float dy = prev->lightDir[1] + (cur->lightDir[1] - prev->lightDir[1]) * t;
		float dz = prev->lightDir[2] + (cur->lightDir[2] - prev->lightDir[2]) * t;
		const float lenSq = dx * dx + dy * dy + dz * dz;
		if (lenSq > 1e-6f) {
			const float inv = 1.0f / sqrtf(lenSq);
			out.sunDir[0] = dx * inv; out.sunDir[1] = dy * inv; out.sunDir[2] = dz * inv;
		} else {
			memcpy(out.sunDir, cur->lightDir, sizeof(out.sunDir));
		}
		for (int i = 0; i < 3; ++i) {
			out.sunColor[i] = prev->lightSun[i] + (cur->lightSun[i] - prev->lightSun[i]) * t;
			out.ambientColor[i] = prev->lightAmb[i] + (cur->lightAmb[i] - prev->lightAmb[i]) * t;
		}
	} else {
		const ShaderEntry* src = cur ? cur : prev;
		out.weight = cur ? t : (1.0f - t);
		memcpy(out.sunDir, src->lightDir, sizeof(out.sunDir));
		memcpy(out.sunColor, src->lightSun, sizeof(out.sunColor));
		memcpy(out.ambientColor, src->lightAmb, sizeof(out.ambientColor));
	}
	out.active = out.weight > 1e-4f ? 1 : 0;
	return out.active != 0;
}

static void resetLightSkyState(const void* skyObj) {
	if (skyObj == gLightSkyObj) return;
	gLightSkyObj = skyObj;
	gSavedPlanetCount = 0;
	memset(gSavedPlanets, 0, sizeof(gSavedPlanets));
	gHasMapLight = false;
	gLightStrengthApplied = 0.0f;
	gLastLightValid = false;
	gLastLightRawWeight = 0.0f;
}

static void stepLightStrength(float dt, bool wantActive, const void* skyObj) {
	resetLightSkyState(skyObj);
	SkyLightingInfo raw = {};
	const bool hasRaw = wantActive && computeRawSkyLighting(raw);
	if (hasRaw) {
		memcpy(gLastLightDir, raw.sunDir, sizeof(gLastLightDir));
		memcpy(gLastLightSun, raw.sunColor, sizeof(gLastLightSun));
		memcpy(gLastLightAmb, raw.ambientColor, sizeof(gLastLightAmb));
		gLastLightRawWeight = raw.weight;
		gLastLightValid = true;
	}
	const float clampedStrength = gLightStrength < 0.0f ? 0.0f : (gLightStrength > 1.0f ? 1.0f : gLightStrength);
	const float target = hasRaw ? clampedStrength : 0.0f;
	if (dt > 0.0f) {
		const float maxStep = dt / kLightEaseSec;
		if (gLightStrengthApplied < target) {
			gLightStrengthApplied += maxStep;
			if (gLightStrengthApplied > target) gLightStrengthApplied = target;
		} else if (gLightStrengthApplied > target) {
			gLightStrengthApplied -= maxStep;
			if (gLightStrengthApplied < target) gLightStrengthApplied = target;
		}
		if (target == 0.0f && gLightStrengthApplied <= 1e-4f) {
			gLightStrengthApplied = 0.0f;
			if (!hasRaw) {
				gLastLightValid = false;
				gLastLightRawWeight = 0.0f;
			}
		}
	}
}

static bool activeSkyLighting(SkyLightingInfo& out) {
	memset(&out, 0, sizeof(out));
	out.size = sizeof(out);
	out.hasMapLight = gHasMapLight ? 1 : 0;
	if (gHasMapLight) {
		memcpy(out.mapSunColor, gMapSunColor, sizeof(out.mapSunColor));
		memcpy(out.mapAmbientColor, gMapAmbColor, sizeof(out.mapAmbientColor));
	}
	if (gLightStrengthApplied <= 1e-4f) return false;
	SkyLightingInfo raw = {};
	if (computeRawSkyLighting(raw)) {
		out.weight = raw.weight * gLightStrengthApplied;
		memcpy(out.sunDir, raw.sunDir, sizeof(out.sunDir));
		memcpy(out.sunColor, raw.sunColor, sizeof(out.sunColor));
		memcpy(out.ambientColor, raw.ambientColor, sizeof(out.ambientColor));
	} else if (gLastLightValid) {
		// Ease smoothly back to the map's light on Disable, map-stock sky, SetLight(map), or untagged sky.
		out.weight = gLastLightRawWeight * gLightStrengthApplied;
		memcpy(out.sunDir, gLastLightDir, sizeof(out.sunDir));
		memcpy(out.sunColor, gLastLightSun, sizeof(out.sunColor));
		memcpy(out.ambientColor, gLastLightAmb, sizeof(out.ambientColor));
	} else {
		return false;
	}
	out.active = out.weight > 1e-4f ? 1 : 0;
	if (!out.active) out.weight = 0.0f;
	return out.active != 0;
}

extern "C" __declspec(dllexport) int MarmaladeSkies_GetLighting(SkyLightingInfo* out) {
	if (!out || out->size < sizeof(SkyLightingInfo)) return 0;
	return activeSkyLighting(*out) ? 1 : 0;
}

static bool colorEq(const float a[3], const float b[3]) {
	return fabsf(a[0] - b[0]) <= 1e-4f && fabsf(a[1] - b[1]) <= 1e-4f && fabsf(a[2] - b[2]) <= 1e-4f;
}

static void capturePlanetSlot(SavedPlanetLight& slot, const char* planet) {
	// Planet+0x84 is the engine's untouched copy of the sun colour (Planet::load 004aa270 copies it to +0x168).
	memcpy(slot.origDiffuse, planet + 0x84, sizeof(slot.origDiffuse));
	memcpy(slot.origAmbient, planet + 0x90, sizeof(slot.origAmbient));
	memcpy(slot.lastWrittenAmbient, planet + 0x90, sizeof(slot.lastWrittenAmbient));
	slot.dirty = false;
}

static bool planetSlotStale(const SavedPlanetLight& slot, const char* planet) {
	return !colorEq((const float*)(planet + 0x84), slot.origDiffuse) ||
		!colorEq((const float*)(planet + 0x90), slot.lastWrittenAmbient);
}

static void capColorToLum(const float src[3], float minLum, float maxLum, float out[3]) {
	const float hi = maxLum < 0.0f ? 0.0f : (maxLum > 1.0f ? 1.0f : maxLum);
	const float lo = minLum < 0.0f ? 0.0f : (minLum > hi ? hi : minLum);
	const float lum = 0.299f * src[0] + 0.587f * src[1] + 0.114f * src[2];
	if (lum <= 1e-5f) {
		out[0] = out[1] = out[2] = lo;
		return;
	}
	const float targetLum = lum > hi ? hi : (lum < lo ? lo : lum);
	const float s = targetLum / lum;
	float v[3];
	float maxV = 0.0f;
	for (int i = 0; i < 3; ++i) {
		v[i] = src[i] < 0.0f ? 0.0f : src[i] * s;
		if (v[i] > maxV) maxV = v[i];
	}
	if (maxV > 1.0f && maxV > targetLum + 1e-5f) {
		const float alpha = (1.0f - targetLum) / (maxV - targetLum);
		for (int i = 0; i < 3; ++i) v[i] = targetLum + (v[i] - targetLum) * alpha;
	}
	for (int i = 0; i < 3; ++i) out[i] = v[i] < 0.0f ? 0.0f : (v[i] > 1.0f ? 1.0f : v[i]);
}

// Updates a live Planet object's TS::Light diffuse (+0x168) and ambient (+0x90) so shapes
// (players, vehicles, weapons, items, turrets, elevators) match the sky without any new hook.
// Never changes Planet's sun direction (+0x1d0), so lightmaps and shadows stay aligned.
// Keeps luminance within 80%-100% of the map's original Planet light.
static void applyPlanetLighting(char* planet, const void* skyObj, const SkyLightingInfo& info, bool active) {
	resetLightSkyState(skyObj);
	if (!planet) return;
	SavedPlanetLight* slot = NULL;
	for (int i = 0; i < gSavedPlanetCount; ++i) {
		if (gSavedPlanets[i].planet == planet) { slot = &gSavedPlanets[i]; break; }
	}
	if (!slot) {
		if (gSavedPlanetCount >= 4) return;
		slot = &gSavedPlanets[gSavedPlanetCount++];
		slot->planet = planet;
		capturePlanetSlot(*slot, planet);
		if (!gHasMapLight) {
			memcpy(gMapSunColor, slot->origDiffuse, sizeof(gMapSunColor));
			memcpy(gMapAmbColor, slot->origAmbient, sizeof(gMapAmbColor));
			gHasMapLight = true;
		}
	} else if (planetSlotStale(*slot, planet)) {
		capturePlanetSlot(*slot, planet);
		memcpy(gMapSunColor, slot->origDiffuse, sizeof(gMapSunColor));
		memcpy(gMapAmbColor, slot->origAmbient, sizeof(gMapAmbColor));
		gHasMapLight = true;
	}
	if (!active || info.weight <= 1e-4f) {
		if (slot->dirty) {
			memcpy(planet + 0x90, slot->origAmbient, sizeof(slot->origAmbient));
			memcpy(planet + 0x168, slot->origDiffuse, sizeof(slot->origDiffuse));
			memcpy(slot->lastWrittenAmbient, slot->origAmbient, sizeof(slot->lastWrittenAmbient));
			slot->dirty = false;
		}
		return;
	}
	const float origSunLum = 0.299f * slot->origDiffuse[0] + 0.587f * slot->origDiffuse[1] + 0.114f * slot->origDiffuse[2];
	const float origAmbLum = 0.299f * slot->origAmbient[0] + 0.587f * slot->origAmbient[1] + 0.114f * slot->origAmbient[2];
	const float sunHi = origSunLum > 0.0f ? origSunLum : 0.0f;
	const float ambHi = origAmbLum > 0.0f ? origAmbLum : 0.0f;
	float targetSun[3], targetAmb[3];
	capColorToLum(info.sunColor, sunHi * 0.80f, sunHi, targetSun);
	capColorToLum(info.ambientColor, ambHi * 0.80f, ambHi, targetAmb);
	float newDiff[3], newAmb[3];
	const float w = info.weight < 0.0f ? 0.0f : (info.weight > 1.0f ? 1.0f : info.weight);
	for (int i = 0; i < 3; ++i) {
		newDiff[i] = slot->origDiffuse[i] + (targetSun[i] - slot->origDiffuse[i]) * w;
		newAmb[i] = slot->origAmbient[i] + (targetAmb[i] - slot->origAmbient[i]) * w;
	}
	memcpy(planet + 0x90, newAmb, sizeof(newAmb));
	memcpy(planet + 0x168, newDiff, sizeof(newDiff));
	memcpy(slot->lastWrittenAmbient, newAmb, sizeof(slot->lastWrittenAmbient));
	slot->dirty = true;
}

// Walks SimLightSet (manager 0xe) from Sky's SimManager (Sky + 0x4c; hook sees Sky + 0xa0).
// Verified in Ghidra 005578a0, 0052d4d0, 004ab4c0 and 004aa270.
static void syncPlanetLighting(void* skyRenderObj, bool wantActive) {
	if (!gLightEaseTimerInit) {
		if (gFreq.QuadPart <= 0) QueryPerformanceFrequency(&gFreq);
		QueryPerformanceCounter(&gLightEaseLastTick);
		gLightEaseTimerInit = true;
	}
	LARGE_INTEGER now;
	QueryPerformanceCounter(&now);
	double dt = gFreq.QuadPart > 0 ? (double)(now.QuadPart - gLightEaseLastTick.QuadPart) / (double)gFreq.QuadPart : 0.0;
	gLightEaseLastTick = now;
	if (dt < 0.0) dt = 0.0;
	if (dt > 0.1) dt = 0.1;
	stepLightStrength((float)dt, wantActive, skyRenderObj);
	if (!skyRenderObj) return;
	SkyLightingInfo info;
	const bool active = activeSkyLighting(info);
	__try {
		char* sky = (char*)skyRenderObj - 0xa0;
		int* mgr = *(int**)(sky + 0x4c);
		if (!mgr) return;
		typedef void* (__thiscall* GetMgrFn)(void*, int);
		GetMgrFn getMgr = (*(GetMgrFn**)mgr)[0x6c / 4];
		char* lightSet = getMgr ? (char*)getMgr(mgr, 0xe) : NULL;
		if (!lightSet) return;
		const int count = *(const int*)(lightSet + 0x54);
		const DWORD* list = *(const DWORD* const*)(lightSet + 0x64);
		if (count > 64 || (count > 0 && !list)) return;
		int primaryIdx = -1;
		float bestLum = -1.0f;
		char* planets[4] = {};
		int planetCount = 0;
		for (int i = 0; i < count && planetCount < 4; ++i) {
			char* obj = (char*)(list[i] ^ 0xdeadbeefu);
			if (!obj) continue;
			void** vft = *(void***)obj;
			if (!vft || vft[0x24 / 4] != PLANET_PROCESS_QUERY) continue;
			if (*(const int*)(obj + 0x164) != 6) continue; // directional TS::Light
			planets[planetCount] = obj;
			// Pick the brightest planet as the map's reference sun for TangerineTrees.
			const float* d = (const float*)(obj + 0x84);
			const float* a = (const float*)(obj + 0x90);
			for (int k = 0; k < gSavedPlanetCount; ++k) {
				if (gSavedPlanets[k].planet == obj) {
					if (planetSlotStale(gSavedPlanets[k], obj)) {
						capturePlanetSlot(gSavedPlanets[k], obj);
						gHasMapLight = false;
					}
					d = gSavedPlanets[k].origDiffuse;
					a = gSavedPlanets[k].origAmbient;
					break;
				}
			}
			const float lum = 0.299f * (d[0] + a[0]) + 0.587f * (d[1] + a[1]) + 0.114f * (d[2] + a[2]);
			if (lum > bestLum) { bestLum = lum; primaryIdx = planetCount; }
			++planetCount;
		}
		// The next map's Sky can be where the last one's was, with its suns elsewhere: forget those that are gone.
		int kept = 0;
		for (int k = 0; k < gSavedPlanetCount; ++k) {
			for (int i = 0; i < planetCount; ++i) {
				if (gSavedPlanets[k].planet == planets[i]) { gSavedPlanets[kept++] = gSavedPlanets[k]; break; }
			}
		}
		if (kept < gSavedPlanetCount) gHasMapLight = false;
		gSavedPlanetCount = kept;
		if (primaryIdx >= 0 && !gHasMapLight) {
			const float* d = (const float*)(planets[primaryIdx] + 0x84);
			const float* a = (const float*)(planets[primaryIdx] + 0x90);
			for (int k = 0; k < gSavedPlanetCount; ++k) {
				if (gSavedPlanets[k].planet == planets[primaryIdx]) {
					d = gSavedPlanets[k].origDiffuse;
					a = gSavedPlanets[k].origAmbient;
					break;
				}
			}
			memcpy(gMapSunColor, d, sizeof(gMapSunColor));
			memcpy(gMapAmbColor, a, sizeof(gMapAmbColor));
			gHasMapLight = true;
		}
		for (int i = 0; i < planetCount; ++i) {
			applyPlanetLighting(planets[i], skyRenderObj, info, active);
		}
	} __except (EXCEPTION_EXECUTE_HANDLER) {
		// Leave engine lighting alone if a transition frame holds invalid pointers.
	}
}

static void renderMarmaladeSkies(char* camera) {
	// Perspective camera only (type == 0 at +0x04; 1 is ortho commander map)
	if (!camera || *(int*)(camera + 0x04) != 0) return;
	if (!ensureGLReady()) return;

	float activeHaze[3];
	activeHazeColor(activeHaze);

	// Read TS::Camera fields (verified against Tribes 1.40 buildProjectionMatrix & screenToWorldRay)
	const float* m = (const float*)(camera + 0x74);
	float fWsX = *(const float*)(camera + 0x158);
	float fWsY = *(const float*)(camera + 0x15c);
	float fWcX = *(const float*)(camera + 0x160);
	float fWcY = *(const float*)(camera + 0x164);
	float fNear = *(const float*)(camera + 0x1a8);
	if (fabsf(fWsX) < 1e-6f || fabsf(fWsY) < 1e-6f || fabsf(fNear) < 1e-6f) return;

	float camFwd[3], camRight[3], camUp[3];
	mulRowMat3(m, fWcX, fNear, fWcY, camFwd);
	mulRowMat3(m, fWsX, 0.0f,  0.0f, camRight);
	mulRowMat3(m, 0.0f, 0.0f,  fWsY, camUp);

	// Step timers in double precision so high-FPS accumulation never stalls
	if (!gTimerInit) {
		QueryPerformanceFrequency(&gFreq);
		QueryPerformanceCounter(&gLastTime);
		gTimerInit = true;
	}
	LARGE_INTEGER now;
	QueryPerformanceCounter(&now);
	double dt = (double)(now.QuadPart - gLastTime.QuadPart) / (double)gFreq.QuadPart;
	gLastTime = now;
	if (dt < 0.0) dt = 0.0;
	if (dt > 0.1) dt = 0.1;
	float fdt = (float)dt;
	gWallClockSec += dt;
	gElapsed += dt * (double)gSpeed;
	gFrameCounter++;

	if (gAutoCycleSec > 0.0f && gShaders.size() > 1) {
		gAutoCycleAccum += fdt;
		if (gAutoCycleAccum >= gAutoCycleSec) {
			switchToShader(gCurrentShader + 1);
		}
	}

	if (gFadeT < 1.0f) {
		if (gFadeSec > 0.01f)
			gFadeT += fdt / gFadeSec;
		else
			gFadeT = 1.0f;
		if (gFadeT >= 1.0f) {
			gFadeT = 1.0f;
			gPrevShader = -1;
		}
	}

	if (gCurrentShader < 0 || gCurrentShader >= (int)gShaders.size())
		gCurrentShader = 0;
	const bool crossfading = (gFadeT < 1.0f && gPrevShader >= 0 && gPrevShader < (int)gShaders.size());
	listen(gShaders[gCurrentShader].music || (crossfading && gShaders[gPrevShader].music));
	if (gListening) gMusicDt += dt;

	// Explicitly save all OpenGL state we touch or depend on (avoids AMD driver quirks
	// with glPushAttrib(GL_ALL_ATTRIB_BITS) + FBOs/shaders).
	GLboolean prevDepthTest = glIsEnabled(GL_DEPTH_TEST);
	GLboolean prevDepthMask = GL_TRUE;
	glGetBooleanv(GL_DEPTH_WRITEMASK, &prevDepthMask);
	GLboolean prevCull = glIsEnabled(GL_CULL_FACE);
	GLboolean prevLighting = glIsEnabled(GL_LIGHTING);
	GLboolean prevFog = glIsEnabled(GL_FOG);
	GLboolean prevAlphaTest = glIsEnabled(GL_ALPHA_TEST);
	GLboolean prevScissor = glIsEnabled(GL_SCISSOR_TEST);
	GLboolean prevStencil = glIsEnabled(GL_STENCIL_TEST);
	GLboolean prevColorMask[4] = { GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE };
	glGetBooleanv(GL_COLOR_WRITEMASK, prevColorMask);
	GLint prevPolyMode[2] = { GL_FILL, GL_FILL };
	glGetIntegerv(GL_POLYGON_MODE, prevPolyMode);
	GLfloat prevClearCol[4] = { 0.0f, 0.0f, 0.0f, 0.0f };
	glGetFloatv(GL_COLOR_CLEAR_VALUE, prevClearCol);

	GLboolean prevBlend = glIsEnabled(GL_BLEND);
	GLint prevBlendSrc = GL_SRC_ALPHA, prevBlendDst = GL_ONE_MINUS_SRC_ALPHA;
	glGetIntegerv(GL_BLEND_SRC, &prevBlendSrc);
	glGetIntegerv(GL_BLEND_DST, &prevBlendDst);
	GLfloat prevBlendCol[4] = { 0.0f, 0.0f, 0.0f, 0.0f };
	if (glfn.glBlendColor) glGetFloatv(GL_BLEND_COLOR, prevBlendCol);

	GLint prevUnpackAlign = 4, prevUnpackRowLen = 0, prevUnpackSkipPix = 0, prevUnpackSkipRows = 0;
	glGetIntegerv(GL_UNPACK_ALIGNMENT, &prevUnpackAlign);
	glGetIntegerv(GL_UNPACK_ROW_LENGTH, &prevUnpackRowLen);
	glGetIntegerv(GL_UNPACK_SKIP_PIXELS, &prevUnpackSkipPix);
	glGetIntegerv(GL_UNPACK_SKIP_ROWS, &prevUnpackSkipRows);

	GLint prevProgram = 0;
	glGetIntegerv(GL_CURRENT_PROGRAM, &prevProgram);
	GLint prevActiveTex = GL_TEXTURE0;
	glGetIntegerv(GL_ACTIVE_TEXTURE, &prevActiveTex);

	bool activeToy = !gShaders[gCurrentShader].passes.empty();
	bool prevToy = crossfading && !gShaders[gPrevShader].passes.empty();
	const int units = activeToy || prevToy ? 4 : 2;
	GLint prevTextures[4] = {};
	for (int i = 0; i < units; ++i) {
		glfn.glActiveTexture(GL_TEXTURE0 + i);
		glGetIntegerv(GL_TEXTURE_BINDING_2D, &prevTextures[i]);
	}
	glfn.glActiveTexture(GL_TEXTURE0);

	GLint prevFbo = 0;
	if (glfn.hasFbo) glGetIntegerv(GL_FRAMEBUFFER_BINDING, &prevFbo);

	GLint vp[4] = { 0, 0, 1, 1 };
	glGetIntegerv(GL_VIEWPORT, vp);

	// Set clean state before any FBO clears or draws
	glDisable(GL_DEPTH_TEST);
	glDepthMask(GL_FALSE);
	glDisable(GL_CULL_FACE);
	glDisable(GL_LIGHTING);
	glDisable(GL_FOG);
	glDisable(GL_ALPHA_TEST);
	glDisable(GL_SCISSOR_TEST);
	glDisable(GL_STENCIL_TEST);
	glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
	glPolygonMode(GL_FRONT_AND_BACK, GL_FILL);

	// Perform any deferred FBO clears safely inside our saved GL state
	flushPendingFboClears(prevFbo);

	GLint prevNoise = 0;
	const bool noise = glfn.hasNoise;
	if (noise) {
		glfn.glActiveTexture(GL_TEXTURE0 + NOISE_UNIT);
		glGetIntegerv(GL_TEXTURE_BINDING_3D, &prevNoise);
		glBindTexture(GL_TEXTURE_3D, TEX_ID_NOISE);
		if (!gNoiseBaked) {
			bakeNoise(prevFbo);
			glViewport(vp[0], vp[1], vp[2], vp[3]);
		}
		glfn.glActiveTexture(GL_TEXTURE0);
	}

	// Tightly packed uploads: the audio texture, its copy for a cached view redraw and multipass pictures.
	glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
	glPixelStorei(GL_UNPACK_ROW_LENGTH, 0);
	glPixelStorei(GL_UNPACK_SKIP_PIXELS, 0);
	glPixelStorei(GL_UNPACK_SKIP_ROWS, 0);

	if (!activeToy) releaseToyTargets(gActivePair, true);
	if (!prevToy) releaseToyTargets(gPrevPair, true);
	if (crossfading) {
		float w = gFadeT * gFadeT * (3.0f - 2.0f * gFadeT); // smoothstep crossfade
		float outAlpha, inAlpha;
		if (gBlendMode == 1) {
			outAlpha = gAlpha * (1.0f - w);
			inAlpha = gAlpha * w;
		} else {
			// Exact two-pass normal blend: (1 - gAlpha)*Bg + gAlpha*((1 - w)*Out + w*In)
			inAlpha = gAlpha * w;
			float denom = 1.0f - inAlpha;
			outAlpha = (denom > 1e-5f) ? (gAlpha * (1.0f - w) / denom) : 1.0f;
		}
		bool opaqueFirstPass = (gBlendMode == 0 && outAlpha >= 0.999f);

		// Render outgoing shader live on its own FBO pair
		renderShaderPass(gShaders[gPrevShader], gPrevPair, fdt, vp, prevFbo, outAlpha, !opaqueFirstPass,
			camFwd, camRight, camUp, activeHaze);

		// Blend incoming shader smoothly on top
		renderShaderPass(gShaders[gCurrentShader], gActivePair, fdt, vp, prevFbo, inAlpha, true,
			camFwd, camRight, camUp, activeHaze);
	} else {
		renderShaderPass(gShaders[gCurrentShader], gActivePair, fdt, vp, prevFbo, gAlpha, false,
			camFwd, camRight, camUp, activeHaze);
	}

	// Moves the fog for the next frame: this frame's sky and world already share one colour.
	if (crossfading) {
		stepLiveHaze(gPrevPair, gPrevShader, fdt);
		measureLiveHaze(gPrevPair, fdt, prevFbo);
	}
	stepLiveHaze(gActivePair, gCurrentShader, fdt);
	measureLiveHaze(gActivePair, fdt, prevFbo);

	// Restore OpenGL state cleanly
	glPixelStorei(GL_UNPACK_ALIGNMENT, prevUnpackAlign);
	glPixelStorei(GL_UNPACK_ROW_LENGTH, prevUnpackRowLen);
	glPixelStorei(GL_UNPACK_SKIP_PIXELS, prevUnpackSkipPix);
	glPixelStorei(GL_UNPACK_SKIP_ROWS, prevUnpackSkipRows);
	glfn.glUseProgram((GLuint)prevProgram);
	if (glfn.hasFbo) glfn.glBindFramebuffer(GL_FRAMEBUFFER, (GLuint)prevFbo);
	glViewport(vp[0], vp[1], vp[2], vp[3]);

	for (int i = units - 1; i >= 0; --i) {
		glfn.glActiveTexture(GL_TEXTURE0 + i);
		glBindTexture(GL_TEXTURE_2D, (GLuint)prevTextures[i]);
	}
	if (noise) {
		glfn.glActiveTexture(GL_TEXTURE0 + NOISE_UNIT);
		glBindTexture(GL_TEXTURE_3D, (GLuint)prevNoise);
	}
	glfn.glActiveTexture((GLenum)prevActiveTex);

	glClearColor(prevClearCol[0], prevClearCol[1], prevClearCol[2], prevClearCol[3]);
	glPolygonMode(GL_FRONT, (GLenum)prevPolyMode[0]);
	glPolygonMode(GL_BACK, (GLenum)prevPolyMode[1]);
	glColorMask(prevColorMask[0], prevColorMask[1], prevColorMask[2], prevColorMask[3]);
	if (prevStencil) glEnable(GL_STENCIL_TEST); else glDisable(GL_STENCIL_TEST);
	if (prevScissor) glEnable(GL_SCISSOR_TEST); else glDisable(GL_SCISSOR_TEST);
	if (prevDepthTest) glEnable(GL_DEPTH_TEST); else glDisable(GL_DEPTH_TEST);
	glDepthMask(prevDepthMask);
	if (prevCull) glEnable(GL_CULL_FACE); else glDisable(GL_CULL_FACE);
	if (prevLighting) glEnable(GL_LIGHTING); else glDisable(GL_LIGHTING);
	if (prevFog) glEnable(GL_FOG); else glDisable(GL_FOG);
	if (prevAlphaTest) glEnable(GL_ALPHA_TEST); else glDisable(GL_ALPHA_TEST);
	if (prevBlend) glEnable(GL_BLEND); else glDisable(GL_BLEND);
	glBlendFunc((GLenum)prevBlendSrc, (GLenum)prevBlendDst);
	if (glfn.glBlendColor) glfn.glBlendColor(prevBlendCol[0], prevBlendCol[1], prevBlendCol[2], prevBlendCol[3]);
}

// ---------------------------------------------------------------------------------------
// Sky::render, Planet::PlanetRenderImage::render, and Planet::LensFlare::render vtable hooks.

static void* gOrigSkyRender = NULL;
static float gNoSkyDetail = 1.0f;
static float* gStockSkyDetail = &gNoSkyDetail; // the game's pref::skyDetail, once setup() has found it
static void* gOrigPlanetRender = NULL;
static void* gOrigLensFlareRender = NULL;

static bool shouldHideStockPlanets(void* rc) {
	if (!gEnabled || gMapStock || !gHidePlanets || gBlendMode != 0 || gAlpha < 0.999f || !gGlReady || gShaders.empty() || !rc)
		return false;
	char* camera = *((char**)rc + 1);
	if (!camera || *(int*)(camera + 0x04) != 0) return false;
	char* surface = *(char**)rc;
	void* setter = surface ? (*(void***)surface)[0x144 / 4] : NULL;
	return setter == SET_DEPTH_MODE;
}

static void __fastcall hookPlanetRender(void* self, void* /*edx*/, void* rc) {
	if (shouldHideStockPlanets(rc)) {
		// Clear the companion LensFlare's inView flag so toggling never flashes a stale flare.
		char* flare = self ? *(char**)((char*)self + 0x2c) : NULL;
		if (flare) *(unsigned char*)(flare + 0x18) = 0;
		return;
	}
	((SkyRenderFn)gOrigPlanetRender)(self, rc);
}

static void __fastcall hookLensFlareRender(void* self, void* /*edx*/, void* rc) {
	if (shouldHideStockPlanets(rc)) {
		if (self) *(int*)((char*)self + 0x1c) = 0;
		return;
	}
	((SkyRenderFn)gOrigLensFlareRender)(self, rc);
}

// "Skies\\LiteSky.dml" -> "stock_litesky"; "" when there is no name.
static std::string mapSkyShaderName(const char* dml, std::string* bare) {
	if (!dml) return "";
	const char* base = dml;
	for (const char* c = dml; *c; ++c)
		if (*c == '\\' || *c == '/') base = c + 1;
	std::string name;
	for (const char* c = base; *c && *c != '.'; ++c) name.push_back((char)tolower((unsigned char)*c));
	if (bare) *bare = name;
	return name.empty() ? "" : "stock_" + name;
}

// On a new map (a new Sky object or dml name) pick its HD sky, or the map's own. CPU state only.
static void followMapSky(void* sky) {
	if (gShaders.empty()) return; // not loaded yet: try again next frame
	// The render hook gets Sky + 0xa0 (Sky::render calls on with this - 0xa0; its this+0x40 "loaded" flag is
	// Sky::load's +0xe0 and its this+0x28 colour is skyColor at 0xc8). Sky::dmlName is at 0xb8 (initFields
	// 0x004d86b0), so here +0x18.
	const char* dml = sky ? *(const char**)((char*)sky + 0x18) : NULL;
	if (sky == gMapSkyObj && dml == gMapSkyDml) return;
	gMapSkyObj = sky;
	gMapSkyDml = dml;
	const std::string want = mapSkyShaderName(dml, &gMapSkyName);
	for (int i = 0; i < (int)gShaders.size(); i++) {
		if (!want.empty() && _stricmp(gShaders[i].name.c_str(), want.c_str()) == 0) {
			switchToShader(i);
			print("MarmaladeSkies: map sky %s -> %s", gMapSkyName.c_str(), gShaders[i].name.c_str());
			return;
		}
	}
	gMapStock = true;
	if (gMapSkyName.empty())
		print("MarmaladeSkies: this map's sky is plain colour (no sky file); showing the map's own");
	else
		print("MarmaladeSkies: map sky %s has no HD version; showing the map's own", gMapSkyName.c_str());
}

static void __fastcall hookSkyRender(void* self, void* /*edx*/, void* rc) {
	// Ours is about to paint over the stock sky. At a sky detail of 0.33 or less the game clears the screen instead of
	// drawing that (0x004d8652), as it does on maps without one, and sets the same fog colour either way.
	const float detail = *gStockSkyDetail;
	if (gCovered && gEnabled && !gMapStock && gBlendMode == 0 && gAlpha >= 0.999f && gFadeT >= 1.0f)
		*gStockSkyDetail = 0.0f;
	gCovered = false;
	((SkyRenderFn)gOrigSkyRender)(self, rc);
	*gStockSkyDetail = detail;

	if (!rc) return;
	char* camera = *((char**)rc + 1);
	if (!camera || *(int*)(camera + 0x04) != 0) return;

	// Verify this is the OpenGL GFXSurface (same check as StarFix140).
	char* surface = *(char**)rc;
	void* setter = surface ? (*(void***)surface)[0x144 / 4] : NULL;
	if (setter != SET_DEPTH_MODE) return;

	if (!gEnabled) { syncPlanetLighting(self, false); return; }

	// AfterHope Sky::render supplies fresh surface RGB on every call, including
	// untextured skies. Sanitize against corrupted mission hazeColor values (e.g. 3.39e+38).
	float rawHaze[3];
	memcpy(rawHaze, surface + 0x30, sizeof(rawHaze));
	for (int i = 0; i < 3; ++i) {
		if (_finite(rawHaze[i])) {
			gMapHaze[i] = rawHaze[i] < 0.0f ? 0.0f : (rawHaze[i] > 1.0f ? 1.0f : rawHaze[i]);
		}
	}
	if (gFollowMap) followMapSky(self);
	if (gMapStock) { listen(false); syncPlanetLighting(self, false); return; } // the map's own sky, untouched
	float haze[3];
	if (activeHazeColor(haze)) setSurfaceHazeColor(surface, haze);
	syncPlanetLighting(self, true);
	renderMarmaladeSkies(camera);
}

// ---------------------------------------------------------------------------------------
// Console commands (never call OpenGL directly!).

static void announceCurrentShader() {
	if (gShaders.empty()) {
		print("MarmaladeSkies: no shaders loaded.");
		return;
	}
	const ShaderEntry& s = gShaders[gCurrentShader];
	const char* tag = !s.passes.empty() ? " (multipass)" : s.usesFeedback ? " (feedback)" :
		(s.project2D ? " (shadertoy 2D->dome)" : (s.isShadertoy ? " (shadertoy 3D)" : " (3D)"));
	char idx[56];
	snprintf(idx, sizeof(idx), "[%d/%d]%s", gCurrentShader + 1, (int)gShaders.size(), tag);
	print("MarmaladeSkies: %s %s", s.name.c_str(), idx);
}

static void setConsoleVarSafe(const char* name, const char* value) {
#ifndef MARMALADE_TEST
	if (*CONSOLE) setVariable(name, value);
#else
	(void)name;
	(void)value;
#endif
}

static void setEnabledState(bool enable) {
	gEnabled = enable;
	setConsoleVarSafe("MarmaladeSkies::Enabled", gEnabled ? "True" : "False");
	if (!gEnabled) listen(false); // renderMarmaladeSkies starts it again when a sky wants it
}

static const char* __cdecl cmdEnable(void*, int, int, const char**) {
	setEnabledState(true);
	print("MarmaladeSkies: enabled");
	return "True";
}

static const char* __cdecl cmdDisable(void*, int, int, const char**) {
	setEnabledState(false);
	print("MarmaladeSkies: disabled");
	return "True";
}

static const char* __cdecl cmdToggle(void*, int, int, const char**) {
	setEnabledState(!gEnabled);
	print("MarmaladeSkies: %s", gEnabled ? "enabled" : "disabled");
	return gEnabled ? "True" : "False";
}

static const char* __cdecl cmdNext(void*, int, int, const char**) {
	if (gShaders.empty()) return "False";
	switchToShader(gCurrentShader + 1);
	announceCurrentShader();
	return gShaders[gCurrentShader].name.c_str();
}

static const char* __cdecl cmdPrev(void*, int, int, const char**) {
	if (gShaders.empty()) return "False";
	switchToShader(gCurrentShader - 1);
	announceCurrentShader();
	return gShaders[gCurrentShader].name.c_str();
}

static const char* __cdecl cmdRandom(void*, int, int, const char**) {
	const int n = (int)gShaders.size();
	if (n <= 1) return "False";
	unsigned int seed = GetTickCount() ^ (unsigned int)(gFrameCounter * 2654435761u);
	// Uniform choice across all (n - 1) shaders other than gCurrentShader.
	int next = (gCurrentShader + 1 + (int)(seed % (unsigned int)(n - 1))) % n;
	switchToShader(next);
	announceCurrentShader();
	return gShaders[gCurrentShader].name.c_str();
}

static bool parseFiniteFloat(const char* text, float& result) {
	if (!text) return false;
	char* end = NULL;
	double value = strtod(text, &end);
	if (end == text || !_finite(value) || fabs(value) > FLT_MAX) return false;
	while (isspace((unsigned char)*end)) ++end;
	if (*end) return false;
	result = (float)value;
	return true;
}

static const char* __cdecl cmdAutoCycle(void*, int, int argc, const char** argv) {
	if (argc != 2) {
		print("MarmaladeSkies::AutoCycle(seconds)  (0 = off)");
		return "False";
	}
	float sec;
	if (!parseFiniteFloat(argv[1], sec)) return "False";
	if (sec < 0.0f) sec = 0.0f;
	gAutoCycleSec = sec;
	gAutoCycleAccum = 0.0f;
	if (sec > 0.0f) {
		snprintf(gResultBuf, sizeof(gResultBuf), "%.1fs", sec);
		print("MarmaladeSkies: auto-cycling every %s", gResultBuf);
	} else {
		print("MarmaladeSkies: auto-cycle off");
	}
	return "True";
}

static const char* __cdecl cmdSetFade(void*, int, int argc, const char** argv) {
	if (argc != 2) {
		print("MarmaladeSkies::SetFade(seconds)  (default 2.0, 0 = instant)");
		return "False";
	}
	float s;
	if (!parseFiniteFloat(argv[1], s)) return "False";
	if (s < 0.0f) s = 0.0f;
	if (s > 10.0f) s = 10.0f;
	gFadeSec = s;
	snprintf(gResultBuf, sizeof(gResultBuf), "%.2fs", s);
	print("MarmaladeSkies: crossfade duration = %s", gResultBuf);
	return "True";
}

static const char* __cdecl cmdSetShader(void*, int, int argc, const char** argv) {
	if (argc != 2 || !argv[1] || !argv[1][0]) {
		print("MarmaladeSkies::SetShader(nameOrIndex)  (1-based index matches List())");
		return "False";
	}
	if (gShaders.empty()) {
		gDesiredShaderName = argv[1];
		print("MarmaladeSkies: queued shader '%s' for next sky render", argv[1]);
		return "True";
	}
	int idx = findShaderIndex(argv[1]);
	if (idx >= 0) {
		switchToShader(idx);
		announceCurrentShader();
		return "True";
	}
	print("MarmaladeSkies: shader '%s' not found.", argv[1]);
	return "False";
}

static const char* __cdecl cmdList(void*, int, int, const char**) {
	if (gShaders.empty()) {
		print("MarmaladeSkies: no shaders loaded.");
		return "0";
	}
	for (int i = 0; i < (int)gShaders.size(); i++) {
		char prefix[48];
		snprintf(prefix, sizeof(prefix), "  %s%d: ", (i == gCurrentShader) ? "* " : "  ", i + 1);
		print("%s%s", prefix, gShaders[i].name.c_str());
	}
	snprintf(gResultBuf, sizeof(gResultBuf), "%d", (int)gShaders.size());
	return gResultBuf;
}

static const char* __cdecl cmdReload(void*, int, int, const char**) {
	gReloadPending = true;
	print("MarmaladeSkies: reloading shaders on next frame...");
	return "True";
}

static const char* __cdecl cmdSetAlpha(void*, int, int argc, const char** argv) {
	if (argc != 2) {
		print("MarmaladeSkies::SetAlpha(0.0..1.0)");
		return "False";
	}
	float a;
	if (!parseFiniteFloat(argv[1], a)) return "False";
	if (a < 0.0f) a = 0.0f;
	if (a > 1.0f) a = 1.0f;
	gAlpha = a;
	return "True";
}

static const char* __cdecl cmdSetBlend(void*, int, int argc, const char** argv) {
	if (argc != 2) {
		print("MarmaladeSkies::SetBlend(0=normal | 1=additive)");
		return "False";
	}
	gBlendMode = atoi(argv[1]) ? 1 : 0;
	print("MarmaladeSkies: blend mode = %s", gBlendMode ? "additive" : "normal");
	return "True";
}

static const char* __cdecl cmdSetHorizonBlend(void*, int, int argc, const char** argv) {
	if (argc != 2) {
		print("MarmaladeSkies::SetHorizonBlend(0.0..1.0)  (default 0.35)");
		return "False";
	}
	float v;
	if (!parseFiniteFloat(argv[1], v)) return "False";
	if (v < 0.0f) v = 0.0f;
	if (v > 1.0f) v = 1.0f;
	gHorizonBlend = v;
	snprintf(gResultBuf, sizeof(gResultBuf), "%.2f", v);
	print("MarmaladeSkies: horizon fog blend = %s", gResultBuf);
	return "True";
}

static int clamp255(int v) { return v < 0 ? 0 : (v > 255 ? 255 : v); }

static const char* __cdecl cmdSetHaze(void*, int, int argc, const char** argv) {
	if (argc == 2 && !_stricmp(argv[1], "map")) {
		gCustomHazeOn = false;
		gMapHazeOnly = true;
		print("MarmaladeSkies: fog/haze = the map's own");
		return "True";
	}
	if (argc != 4) {
		print("MarmaladeSkies::SetHaze(r, g, b)  (0..255), or SetHaze(map) for the map's own fog colour");
		return "False";
	}
	gCustomHaze[0] = (float)clamp255(atoi(argv[1])) / 255.0f;
	gCustomHaze[1] = (float)clamp255(atoi(argv[2])) / 255.0f;
	gCustomHaze[2] = (float)clamp255(atoi(argv[3])) / 255.0f;
	gCustomHazeOn = true;
	snprintf(gResultBuf, sizeof(gResultBuf), "%d %d %d",
		clamp255(atoi(argv[1])), clamp255(atoi(argv[2])), clamp255(atoi(argv[3])));
	print("MarmaladeSkies: custom fog/haze = %s", gResultBuf);
	return "True";
}

static const char* __cdecl cmdResetHaze(void*, int, int, const char**) {
	gCustomHazeOn = false;
	gMapHazeOnly = false;
	print("MarmaladeSkies: fog/haze = each sky's own horizon colour (the map's for skies without one)");
	return "True";
}

static const char* __cdecl cmdSetLight(void*, int, int argc, const char** argv) {
	if (argc == 2 && !_stricmp(argv[1], "map")) {
		gCustomLightOn = false;
		gMapLightOnly = true;
		print("MarmaladeSkies: world lighting = the map's own");
		return "True";
	}
	if (argc != 7 && argc != 10) {
		print("MarmaladeSkies::SetLight(sr, sg, sb, ar, ag, ab [, dx, dy, dz])  (RGB 0..255), or SetLight(map)");
		return "False";
	}
	gCustomLightSun[0] = (float)clamp255(atoi(argv[1])) / 255.0f;
	gCustomLightSun[1] = (float)clamp255(atoi(argv[2])) / 255.0f;
	gCustomLightSun[2] = (float)clamp255(atoi(argv[3])) / 255.0f;
	gCustomLightAmb[0] = (float)clamp255(atoi(argv[4])) / 255.0f;
	gCustomLightAmb[1] = (float)clamp255(atoi(argv[5])) / 255.0f;
	gCustomLightAmb[2] = (float)clamp255(atoi(argv[6])) / 255.0f;
	gCustomLightHasDir = false;
	if (argc == 10) {
		float dx = 0.0f, dy = 0.0f, dz = 0.0f;
		if (!parseFiniteFloat(argv[7], dx) || !parseFiniteFloat(argv[8], dy) || !parseFiniteFloat(argv[9], dz))
			return "False";
		const float lenSq = dx * dx + dy * dy + dz * dz;
		if (!_finite(lenSq) || lenSq < 1e-6f) return "False";
		const float inv = 1.0f / sqrtf(lenSq);
		gCustomLightDir[0] = dx * inv;
		gCustomLightDir[1] = dy * inv;
		gCustomLightDir[2] = dz * inv;
		gCustomLightHasDir = true;
	}
	gCustomLightOn = true;
	gMapLightOnly = false;
	snprintf(gResultBuf, sizeof(gResultBuf), "sun %d %d %d, amb %d %d %d",
		clamp255(atoi(argv[1])), clamp255(atoi(argv[2])), clamp255(atoi(argv[3])),
		clamp255(atoi(argv[4])), clamp255(atoi(argv[5])), clamp255(atoi(argv[6])));
	print("MarmaladeSkies: custom lighting = %s", gResultBuf);
	return "True";
}

static const char* __cdecl cmdResetLight(void*, int, int, const char**) {
	gCustomLightOn = false;
	gMapLightOnly = false;
	gCustomLightHasDir = false;
	print("MarmaladeSkies: world lighting = each sky's own (the map's for skies without one)");
	return "True";
}

static const char* __cdecl cmdSetLightStrength(void*, int, int argc, const char** argv) {
	if (argc != 2) {
		print("MarmaladeSkies::SetLightStrength(0..1)");
		return "False";
	}
	float v = 0.0f;
	if (!parseFiniteFloat(argv[1], v)) return "False";
	if (v < 0.0f) v = 0.0f;
	if (v > 1.0f) v = 1.0f;
	gLightStrength = v;
	snprintf(gResultBuf, sizeof(gResultBuf), "%.2f", gLightStrength);
	print("MarmaladeSkies: sky lighting strength = %s", gResultBuf);
	return "True";
}

static const char* __cdecl cmdSetGain(void*, int, int argc, const char** argv) {
	if (argc != 2) {
		print("MarmaladeSkies::SetGain(float)");
		return "False";
	}
	float g;
	if (!parseFiniteFloat(argv[1], g)) return "False";
	if (g < 0.0f) g = 0.0f;
	if (g > 10.0f) g = 10.0f;
	gGain = g;
	return "True";
}

static const char* __cdecl cmdSetSpeed(void*, int, int argc, const char** argv) {
	if (argc != 2) {
		print("MarmaladeSkies::SetSpeed(float)");
		return "False";
	}
	float speed;
	if (!parseFiniteFloat(argv[1], speed) || speed < 0.0f) return "False";
	gSpeed = speed;
	return "True";
}

static const char* __cdecl cmdSetProjection(void*, int, int argc, const char** argv) {
	if (argc != 2) {
		print("MarmaladeSkies::SetProjection(0=dome | 1=cube | 2=screen)");
		return "False";
	}
	int m = atoi(argv[1]);
	if (m < 0) m = 0;
	if (m > 2) m = 2;
	gProjection = m;
	static const char* names[3] = { "conformal 3D dome", "3D kaleidoscope cube", "screen-space" };
	print("MarmaladeSkies: projection = %s", names[m]);
	return "True";
}

static const char* __cdecl cmdExcludeGameAudio(void*, int, int argc, const char** argv) {
	if (argc != 2) {
		print("MarmaladeSkies::ExcludeGameAudio(0|1)");
		return "False";
	}
	gExcludeGameAudio = atoi(argv[1]) != 0;
	gAudio.setExcludeGameAudio(gExcludeGameAudio);
	print("MarmaladeSkies: exclude Tribes audio = %s", gExcludeGameAudio ? "on" : "off");
	return "True";
}

static const char* __cdecl cmdSetSkyRate(void*, int, int argc, const char** argv) {
	if (argc != 2) {
		print("MarmaladeSkies::SetSkyRate(hz)  (0 = every frame, 10..240, default 60)");
		return "False";
	}
	float hz = 0.0f;
	if (!parseFiniteFloat(argv[1], hz)) return "False";
	int v = (int)(hz + 0.5f);
	if (v <= 0) v = 0;
	else if (v < 10) v = 10;
	else if (v > 240) v = 240;
	gSkyRate = v;
	if (v == 0) print("MarmaladeSkies: sky update rate = uncapped (every frame)");
	else {
		snprintf(gResultBuf, sizeof(gResultBuf), "%d Hz", v);
		print("MarmaladeSkies: sky update rate = %s", gResultBuf);
	}
	return "True";
}

static const char* __cdecl cmdSetSkyQuality(void*, int, int argc, const char** argv) {
	float percent = 0.0f;
	if (argc != 2 || !parseFiniteFloat(argv[1], percent)) {
		print("MarmaladeSkies::SetSkyQuality(25..100)  (3D sky resolution, percent of the screen, default 100)");
		return "False";
	}
	gSkyQuality = clampQuality(percent);
	snprintf(gResultBuf, sizeof(gResultBuf), "%d percent", gSkyQuality);
	print("MarmaladeSkies: 3D sky resolution = %s", gResultBuf);
	return "True";
}

static const char* __cdecl cmdHidePlanets(void*, int, int argc, const char** argv) {
	if (argc != 2) {
		print("MarmaladeSkies::HidePlanets(0|1)  (default 1: hide stock sun/planets & lens flare)");
		return "False";
	}
	gHidePlanets = atoi(argv[1]) != 0;
	print("MarmaladeSkies: hide stock planets/lens flare = %s", gHidePlanets ? "on" : "off");
	return "True";
}

static void setFollowMap(bool on) {
	gFollowMap = on;
	gMapStock = false;
	gMapSkyObj = NULL; // following again picks the current map's sky at the next frame
	gMapSkyDml = NULL;
}

static const char* __cdecl cmdFollowMap(void*, int, int argc, const char** argv) {
	if (argc != 2) {
		print("MarmaladeSkies::FollowMap(0|1)  (1: each map picks its stock_<sky> HD sky, else its own sky)");
		return "False";
	}
	setFollowMap(atoi(argv[1]) != 0);
	print("MarmaladeSkies: follow the map's sky = %s", gFollowMap ? "on" : "off");
	return "True";
}

// ---------------------------------------------------------------------------------------
// Preferences persistence: plugins\MarmaladeSkies.ini

static std::string trimPrefText(const std::string& s) {
	size_t a = 0;
	while (a < s.size() && isspace((unsigned char)s[a])) ++a;
	size_t b = s.size();
	while (b > a && isspace((unsigned char)s[b - 1])) --b;
	std::string out = s.substr(a, b - a);
	if (out.size() >= 2 && ((out.front() == '"' && out.back() == '"') ||
		(out.front() == '\'' && out.back() == '\''))) {
		out = out.substr(1, out.size() - 2);
	}
	return out;
}

static std::string lowerAsciiStr(const std::string& s) {
	std::string out;
	out.reserve(s.size());
	for (char c : s) out.push_back((char)tolower((unsigned char)c));
	return out;
}

static bool parseBoolText(const char* text, bool& out) {
	if (!text) return false;
	std::string t = lowerAsciiStr(trimPrefText(text));
	if (t == "1" || t == "true" || t == "yes" || t == "on") { out = true; return true; }
	if (t == "0" || t == "false" || t == "no" || t == "off") { out = false; return true; }
	return false;
}

static void resetPrefsToDefaults() {
	gEnabled = true;
	gAlpha = 1.0f;
	gBlendMode = 0;
	gGain = 1.0f;
	gSpeed = 1.0f;
	gProjection = 0;
	gExcludeGameAudio = true;
	gHorizonBlend = 0.35f;
	gSkyRate = 60;
	gSkyQuality = 100;
	gHidePlanets = true;
	setFollowMap(false);
	gFadeSec = 2.0f;
	gAutoCycleSec = 0.0f;
	gAutoCycleAccum = 0.0f;
	gCustomHazeOn = false;
	gMapHazeOnly = false;
	gCustomHaze[0] = 0.04f;
	gCustomHaze[1] = 0.03f;
	gCustomHaze[2] = 0.08f;
	gCustomLightOn = false;
	gMapLightOnly = false;
	gLightStrength = 1.0f;
	gCustomLightHasDir = false;
	gCustomLightDir[0] = -0.6124f;
	gCustomLightDir[1] = 0.3536f;
	gCustomLightDir[2] = 0.7071f;
	gCustomLightSun[0] = 0.72f;
	gCustomLightSun[1] = 0.70f;
	gCustomLightSun[2] = 0.67f;
	gCustomLightAmb[0] = 0.21f;
	gCustomLightAmb[1] = 0.26f;
	gCustomLightAmb[2] = 0.28f;
	gDesiredShaderName.clear();
}

static bool applyPrefEntries(const std::map<std::string, std::string>& rawEntries) {
	if (rawEntries.empty()) return false;
	std::map<std::string, std::string> kv;
	for (const auto& p : rawEntries) {
		std::string k = lowerAsciiStr(trimPrefText(p.first));
		std::string v = trimPrefText(p.second);
		if (!k.empty() && !v.empty()) kv[k] = v;
	}
	if (kv.empty()) return false;

	bool anyApplied = false;
	bool bv = false;
	float fv = 0.0f;

	auto it = kv.find("enabled");
	if (it != kv.end() && parseBoolText(it->second.c_str(), bv)) {
		gEnabled = bv;
		anyApplied = true;
	}

	it = kv.find("shader");
	if (it != kv.end() && !it->second.empty()) {
		gDesiredShaderName = it->second;
		anyApplied = true;
	}

	it = kv.find("autocycle");
	if (it != kv.end() && parseFiniteFloat(it->second.c_str(), fv)) {
		gAutoCycleSec = fv < 0.0f ? 0.0f : fv;
		gAutoCycleAccum = 0.0f;
		anyApplied = true;
	}

	it = kv.find("fade");
	if (it != kv.end() && parseFiniteFloat(it->second.c_str(), fv)) {
		if (fv < 0.0f) fv = 0.0f;
		if (fv > 10.0f) fv = 10.0f;
		gFadeSec = fv;
		anyApplied = true;
	}

	it = kv.find("alpha");
	if (it != kv.end() && parseFiniteFloat(it->second.c_str(), fv)) {
		if (fv < 0.0f) fv = 0.0f;
		if (fv > 1.0f) fv = 1.0f;
		gAlpha = fv;
		anyApplied = true;
	}

	it = kv.find("blend");
	if (it != kv.end()) {
		std::string b = lowerAsciiStr(it->second);
		if (b == "0" || b == "normal" || b == "opaque") { gBlendMode = 0; anyApplied = true; }
		else if (b == "1" || b == "add" || b == "additive") { gBlendMode = 1; anyApplied = true; }
	}

	it = kv.find("horizonblend");
	if (it != kv.end() && parseFiniteFloat(it->second.c_str(), fv)) {
		if (fv < 0.0f) fv = 0.0f;
		if (fv > 1.0f) fv = 1.0f;
		gHorizonBlend = fv;
		anyApplied = true;
	}

	it = kv.find("haze");
	if (it != kv.end()) {
		std::string h = lowerAsciiStr(it->second);
		if (h == "map" || h == "off" || h == "none") {
			gCustomHazeOn = false;
			gMapHazeOnly = true;
			anyApplied = true;
		} else if (h == "sky" || h == "default" || h == "reset") {
			gCustomHazeOn = false;
			gMapHazeOnly = false;
			anyApplied = true;
		} else {
			for (char& c : h) { if (c == ',') c = ' '; }
			int r = 0, g = 0, b = 0;
			if (sscanf_s(h.c_str(), "%d %d %d", &r, &g, &b) == 3) {
				gCustomHaze[0] = (float)clamp255(r) / 255.0f;
				gCustomHaze[1] = (float)clamp255(g) / 255.0f;
				gCustomHaze[2] = (float)clamp255(b) / 255.0f;
				gCustomHazeOn = true;
				anyApplied = true;
			}
		}
	}

	it = kv.find("light");
	if (it != kv.end()) {
		std::string l = lowerAsciiStr(it->second);
		if (l == "map" || l == "off" || l == "none") {
			gCustomLightOn = false;
			gMapLightOnly = true;
			gCustomLightHasDir = false;
			anyApplied = true;
		} else if (l == "sky" || l == "default" || l == "reset") {
			gCustomLightOn = false;
			gMapLightOnly = false;
			gCustomLightHasDir = false;
			anyApplied = true;
		} else {
			for (char& c : l) { if (c == ',') c = ' '; }
			int sr = 0, sg = 0, sb = 0, ar = 0, ag = 0, ab = 0;
			float dx = 0.0f, dy = 0.0f, dz = 0.0f;
			int n = sscanf_s(l.c_str(), "%d %d %d %d %d %d %f %f %f", &sr, &sg, &sb, &ar, &ag, &ab, &dx, &dy, &dz);
			if (n == 6 || n == 9) {
				gCustomLightSun[0] = (float)clamp255(sr) / 255.0f;
				gCustomLightSun[1] = (float)clamp255(sg) / 255.0f;
				gCustomLightSun[2] = (float)clamp255(sb) / 255.0f;
				gCustomLightAmb[0] = (float)clamp255(ar) / 255.0f;
				gCustomLightAmb[1] = (float)clamp255(ag) / 255.0f;
				gCustomLightAmb[2] = (float)clamp255(ab) / 255.0f;
				gCustomLightHasDir = false;
				if (n == 9) {
					const float lenSq = dx * dx + dy * dy + dz * dz;
					if (_finite(lenSq) && lenSq >= 1e-6f) {
						const float inv = 1.0f / sqrtf(lenSq);
						gCustomLightDir[0] = dx * inv;
						gCustomLightDir[1] = dy * inv;
						gCustomLightDir[2] = dz * inv;
						gCustomLightHasDir = true;
					}
				}
				gCustomLightOn = true;
				gMapLightOnly = false;
				anyApplied = true;
			}
		}
	}

	it = kv.find("lightstrength");
	if (it != kv.end() && parseFiniteFloat(it->second.c_str(), fv)) {
		if (fv < 0.0f) fv = 0.0f;
		if (fv > 1.0f) fv = 1.0f;
		gLightStrength = fv;
		anyApplied = true;
	}

	it = kv.find("gain");
	if (it != kv.end() && parseFiniteFloat(it->second.c_str(), fv)) {
		if (fv < 0.0f) fv = 0.0f;
		if (fv > 10.0f) fv = 10.0f;
		gGain = fv;
		anyApplied = true;
	}

	it = kv.find("speed");
	if (it != kv.end() && parseFiniteFloat(it->second.c_str(), fv) && fv >= 0.0f) {
		gSpeed = fv;
		anyApplied = true;
	}

	it = kv.find("projection");
	if (it != kv.end()) {
		std::string p = lowerAsciiStr(it->second);
		if (p == "0" || p == "dome") { gProjection = 0; anyApplied = true; }
		else if (p == "1" || p == "cube") { gProjection = 1; anyApplied = true; }
		else if (p == "2" || p == "screen") { gProjection = 2; anyApplied = true; }
	}

	it = kv.find("excludegameaudio");
	if (it != kv.end() && parseBoolText(it->second.c_str(), bv)) {
		gExcludeGameAudio = bv;
		anyApplied = true;
	}

	it = kv.find("skyrate");
	if (it != kv.end() && parseFiniteFloat(it->second.c_str(), fv)) {
		int v = (int)(fv + 0.5f);
		if (v <= 0) v = 0;
		else if (v < 10) v = 10;
		else if (v > 240) v = 240;
		gSkyRate = v;
		anyApplied = true;
	}

	it = kv.find("skyquality");
	if (it != kv.end() && parseFiniteFloat(it->second.c_str(), fv)) {
		gSkyQuality = clampQuality(fv);
		anyApplied = true;
	}

	it = kv.find("hideplanets");
	if (it != kv.end() && parseBoolText(it->second.c_str(), bv)) {
		gHidePlanets = bv;
		anyApplied = true;
	}

	it = kv.find("followmap");
	if (it != kv.end() && parseBoolText(it->second.c_str(), bv)) {
		setFollowMap(bv);
		anyApplied = true;
	}

	return anyApplied;
}

static std::string getPrefsPath() {
	char path[MAX_PATH] = {};
	if (gDllModule && GetModuleFileNameA(gDllModule, path, MAX_PATH) > 0) {
		char* slash = strrchr(path, '\\');
		if (slash) {
			strcpy_s(slash + 1, sizeof(path) - (size_t)(slash + 1 - path), "MarmaladeSkies.ini");
			return std::string(path);
		}
	}
	return "MarmaladeSkies.ini";
}

static bool loadPrefsFromFile(const std::string& path) {
	FILE* fp = NULL;
	if (fopen_s(&fp, path.c_str(), "r") != 0 || !fp) return false;
	std::map<std::string, std::string> entries;
	char line[512];
	while (fgets(line, sizeof(line), fp)) {
		std::string s = trimPrefText(line);
		if (s.empty() || s[0] == '#' || s[0] == ';' || s[0] == '[') continue;
		if (s.size() >= 2 && s[0] == '/' && s[1] == '/') continue;
		size_t eq = s.find('=');
		if (eq == std::string::npos) continue;
		std::string k = trimPrefText(s.substr(0, eq));
		std::string v = trimPrefText(s.substr(eq + 1));
		size_t cpos = v.find("//");
		if (cpos != std::string::npos) v = trimPrefText(v.substr(0, cpos));
		cpos = v.find('#');
		if (cpos != std::string::npos) v = trimPrefText(v.substr(0, cpos));
		if (!k.empty() && !v.empty()) entries[k] = v;
	}
	fclose(fp);
	return applyPrefEntries(entries);
}

static bool savePrefsToFile(const std::string& path) {
	FILE* fp = NULL;
	if (fopen_s(&fp, path.c_str(), "w") != 0 || !fp) return false;
	std::string activeShader = gDesiredShaderName;
	if (gCurrentShader >= 0 && gCurrentShader < (int)gShaders.size())
		activeShader = gShaders[gCurrentShader].name;
	fprintf(fp, "# MarmaladeSkies %s settings (written by MarmaladeSkies::Save())\n", VERSION);
	fprintf(fp, "[Settings]\n");
	fprintf(fp, "Enabled=%s\n", gEnabled ? "true" : "false");
	if (!activeShader.empty()) fprintf(fp, "Shader=%s\n", activeShader.c_str());
	if (gAutoCycleSec > 0.0f) fprintf(fp, "AutoCycle=%.2f\n", gAutoCycleSec);
	if (fabsf(gFadeSec - 2.0f) > 1e-3f) fprintf(fp, "Fade=%.2f\n", gFadeSec);
	if (fabsf(gAlpha - 1.0f) > 1e-3f) fprintf(fp, "Alpha=%.2f\n", gAlpha);
	if (gBlendMode != 0) fprintf(fp, "Blend=%d\n", gBlendMode);
	if (fabsf(gHorizonBlend - 0.35f) > 1e-3f) fprintf(fp, "HorizonBlend=%.2f\n", gHorizonBlend);
	if (gCustomHazeOn) {
		fprintf(fp, "Haze=%d %d %d\n",
			clamp255((int)(gCustomHaze[0] * 255.0f + 0.5f)),
			clamp255((int)(gCustomHaze[1] * 255.0f + 0.5f)),
			clamp255((int)(gCustomHaze[2] * 255.0f + 0.5f)));
	} else if (gMapHazeOnly) {
		fprintf(fp, "Haze=map\n");
	}
	if (gCustomLightOn) {
		if (gCustomLightHasDir) {
			fprintf(fp, "Light=%d %d %d %d %d %d %.3f %.3f %.3f\n",
				clamp255((int)(gCustomLightSun[0] * 255.0f + 0.5f)),
				clamp255((int)(gCustomLightSun[1] * 255.0f + 0.5f)),
				clamp255((int)(gCustomLightSun[2] * 255.0f + 0.5f)),
				clamp255((int)(gCustomLightAmb[0] * 255.0f + 0.5f)),
				clamp255((int)(gCustomLightAmb[1] * 255.0f + 0.5f)),
				clamp255((int)(gCustomLightAmb[2] * 255.0f + 0.5f)),
				gCustomLightDir[0], gCustomLightDir[1], gCustomLightDir[2]);
		} else {
			fprintf(fp, "Light=%d %d %d %d %d %d\n",
				clamp255((int)(gCustomLightSun[0] * 255.0f + 0.5f)),
				clamp255((int)(gCustomLightSun[1] * 255.0f + 0.5f)),
				clamp255((int)(gCustomLightSun[2] * 255.0f + 0.5f)),
				clamp255((int)(gCustomLightAmb[0] * 255.0f + 0.5f)),
				clamp255((int)(gCustomLightAmb[1] * 255.0f + 0.5f)),
				clamp255((int)(gCustomLightAmb[2] * 255.0f + 0.5f)));
		}
	} else if (gMapLightOnly) {
		fprintf(fp, "Light=map\n");
	}
	if (fabsf(gLightStrength - 1.0f) > 1e-3f) fprintf(fp, "LightStrength=%.2f\n", gLightStrength);
	if (fabsf(gGain - 1.0f) > 1e-3f) fprintf(fp, "Gain=%.2f\n", gGain);
	if (fabsf(gSpeed - 1.0f) > 1e-3f) fprintf(fp, "Speed=%.2f\n", gSpeed);
	if (gProjection != 0) fprintf(fp, "Projection=%d\n", gProjection);
	if (!gExcludeGameAudio) fprintf(fp, "ExcludeGameAudio=false\n");
	if (gSkyRate != 60) fprintf(fp, "SkyRate=%d\n", gSkyRate);
	if (gSkyQuality != 100) fprintf(fp, "SkyQuality=%d\n", gSkyQuality);
	if (!gHidePlanets) fprintf(fp, "HidePlanets=false\n");
	if (gFollowMap) fprintf(fp, "FollowMap=true\n");
	fclose(fp);
	return true;
}

static void loadAllPrefs(bool announce) {
	resetPrefsToDefaults();
	const std::string path = getPrefsPath();
	bool fromIni = loadPrefsFromFile(path);
	setConsoleVarSafe("MarmaladeSkies::Enabled", gEnabled ? "True" : "False");
	gAudio.setExcludeGameAudio(gExcludeGameAudio);
	if (!gEnabled) listen(false);
	if (!gShaders.empty()) {
		int idx = gDesiredShaderName.empty() ? 0 : findShaderIndex(gDesiredShaderName.c_str());
		if (idx >= 0 && idx != gCurrentShader) switchToShader(idx);
	}
	if (announce) {
		std::string shName = !gDesiredShaderName.empty() ? gDesiredShaderName :
			(gCurrentShader >= 0 && gCurrentShader < (int)gShaders.size() ? gShaders[gCurrentShader].name : "(default)");
		char buf[192];
		snprintf(buf, sizeof(buf), "enabled=%s, shader=%s (%s)",
			gEnabled ? "on" : "off", shName.c_str(),
			fromIni ? "MarmaladeSkies.ini" : "defaults");
		print("MarmaladeSkies: loaded prefs: %s", buf);
	}
}

static const char* __cdecl cmdSavePrefs(void*, int, int, const char**) {
	const std::string path = getPrefsPath();
	if (!savePrefsToFile(path)) {
		print("MarmaladeSkies: failed to save prefs to %s", path.c_str());
		return "False";
	}
	std::string shName = (gCurrentShader >= 0 && gCurrentShader < (int)gShaders.size())
		? gShaders[gCurrentShader].name : gDesiredShaderName;
	print("MarmaladeSkies: saved prefs to %s (shader=%s)", path.c_str(),
		shName.empty() ? "default" : shName.c_str());
	return "True";
}

static const char* __cdecl cmdLoadPrefs(void*, int, int, const char**) {
	loadAllPrefs(true);
	return "True";
}

static const char* __cdecl cmdResetPrefs(void*, int, int, const char**) {
	resetPrefsToDefaults();
	setConsoleVarSafe("MarmaladeSkies::Enabled", gEnabled ? "True" : "False");
	gAudio.setExcludeGameAudio(gExcludeGameAudio);
	if (!gShaders.empty() && gCurrentShader != 0) switchToShader(0);
	print("MarmaladeSkies: reset to defaults. Run Save() to persist.");
	return "True";
}

static const char* __cdecl cmdInfo(void*, int, int, const char**) {
	const char* ver = gGlVersionStr.empty() ? "not yet rendered" : gGlVersionStr.c_str();
	print("MarmaladeSkies %s | GL: %s", VERSION, ver);
	if (!gGlRendererStr.empty()) print("  Renderer: %s", gGlRendererStr.c_str());
	char audioStatus[128] = "off, this sky does not use the music";
	if (gListening || !gEnabled || !gGlReady) gAudio.statusText(audioStatus, sizeof(audioStatus));
	print("  Audio: %s", audioStatus);
	char stats[160];
	snprintf(stats, sizeof(stats), "bass=%.2f mid=%.2f treble=%.2f beat=%.2f | FBO=%s | fade=%.1fs horizon=%.2f",
		gSnap.bass, gSnap.mid, gSnap.treble, gSnap.beat,
		gFboReady ? (gFboHdr ? "4x1024 RGBA16F HDR" : "4x1024 RGBA8") : "off",
		gFadeSec, gHorizonBlend);
	print("  State: %s", stats);
	char redraw[32] = "not measured"; // GPU time of one whole redraw of a 3D sky on this graphics card
	if (gCurrentShader >= 0 && gCurrentShader < (int)gShaders.size() && gShaders[gCurrentShader].useViewCache && gSkyView[gActivePair].stripSec > 0.0f)
		snprintf(redraw, sizeof(redraw), "%.1fms", 1000.0f * gSkyView[gActivePair].stripSec * (float)(VIEW_STRIPS + gShaders[gCurrentShader].shapeLayers));
	snprintf(stats, sizeof(stats), "skyRate=%dHz skyQuality=%d percent redraw=%s hidePlanets=%s",
		gSkyRate, gSkyQuality, redraw, gHidePlanets ? "on" : "off");
	print("  Perf: %s", stats);
	snprintf(stats, sizeof(stats), "%s, follow %s%s", gMapSkyName.empty() ? "unknown" : gMapSkyName.c_str(),
		gFollowMap ? "on" : "off", gMapStock ? " (showing the map's own)" : "");
	print("  Map sky: %s", stats);
	{
		SkyLightingInfo li;
		if (activeSkyLighting(li)) {
			snprintf(stats, sizeof(stats), "%s (w=%.2f, str=%.2f/%.2f) dir=%.2f %.2f %.2f sun=%.0f %.0f %.0f amb=%.0f %.0f %.0f",
				gCustomLightOn ? "custom" : "sky", li.weight, gLightStrength, gLightStrengthApplied,
				li.sunDir[0], li.sunDir[1], li.sunDir[2],
				li.sunColor[0] * 255.0f, li.sunColor[1] * 255.0f, li.sunColor[2] * 255.0f,
				li.ambientColor[0] * 255.0f, li.ambientColor[1] * 255.0f, li.ambientColor[2] * 255.0f);
		} else {
			snprintf(stats, sizeof(stats), "map's own (str=%.2f/%.2f)", gLightStrength, gLightStrengthApplied);
		}
		print("  World light: %s", stats);
	}
	if (gCurrentShader >= 0 && gCurrentShader < (int)gShaders.size()) {
		const auto& sh = gShaders[gCurrentShader];
		if (!sh.passes.empty()) {
			if (sh.loopFrames)
				snprintf(stats, sizeof(stats), "loop %dx%d RGBA8, frame %d/%d", sh.width, sh.height,
					gToyTargets[gActivePair].loopIndex + 1, sh.loopFrames);
			else snprintf(stats, sizeof(stats), "%d passes, %dx%d RGBA32F, frame %d",
				(int)sh.passes.size(), sh.width, sh.height, gPairFrame[gActivePair]);
			print("  Multipass: %s", stats);
			if (sh.worldSky) {
				const float* axis = gToyTargets[gActivePair].axis;
				snprintf(stats, sizeof(stats), "%.3f %.3f %.3f, update cap %d Hz", axis[0], axis[1], axis[2], sh.updateHz);
				print("  Multipass: sky axis %s", stats);
			}
		}
	}
	announceCurrentShader();
	return "True";
}

// Lets scripts such as the sky picker read what the other commands set.
static const char* __cdecl cmdGet(void*, int, int argc, const char** argv) {
	const std::string key = argc > 1 ? lowerAsciiStr(argv[1]) : "";
	const int count = (int)gShaders.size();
	if (key == "name") {
		const int i = argc > 2 ? atoi(argv[2]) : gCurrentShader + 1;
		return i >= 1 && i <= count ? gShaders[i - 1].name.c_str() : "";
	}
	if (key == "mapsky") return gMapSkyName.c_str();
	if (key == "light") return gCustomLightOn ? "custom" : (gMapLightOnly ? "map" : "sky");
	float v;
	if (key == "count") v = (float)count;
	else if (key == "current") v = (float)(count ? gCurrentShader + 1 : 0);
	else if (key == "enabled") v = gEnabled ? 1.0f : 0.0f;
	else if (key == "autocycle") v = gAutoCycleSec;
	else if (key == "horizonblend") v = gHorizonBlend;
	else if (key == "gain") v = gGain;
	else if (key == "speed") v = gSpeed;
	else if (key == "skyquality") v = (float)gSkyQuality;
	else if (key == "followmap") v = gFollowMap ? 1.0f : 0.0f;
	else if (key == "mapstock") v = gMapStock ? 1.0f : 0.0f;
	else if (key == "lightstrength") v = gLightStrength;
	else {
		print("MarmaladeSkies::Get(count | current | name [, number] | enabled | autocycle | horizonblend | gain | speed | skyquality | followmap | mapstock | mapsky | light | lightstrength)");
		return "";
	}
	snprintf(gResultBuf, sizeof(gResultBuf), "%g", v);
	return gResultBuf;
}

static bool gCommandsAdded = false;

static void addCommands() {
	void* console = *CONSOLE;
	if (!console || gCommandsAdded) return;
	addCommand(console, 0, "MarmaladeSkies::Enable", cmdEnable, 0);
	addCommand(console, 0, "MarmaladeSkies::Disable", cmdDisable, 0);
	addCommand(console, 0, "MarmaladeSkies::Toggle", cmdToggle, 0);
	addCommand(console, 0, "MarmaladeSkies::Next", cmdNext, 0);
	addCommand(console, 0, "MarmaladeSkies::Prev", cmdPrev, 0);
	addCommand(console, 0, "MarmaladeSkies::Random", cmdRandom, 0);
	addCommand(console, 0, "MarmaladeSkies::AutoCycle", cmdAutoCycle, 0);
	addCommand(console, 0, "MarmaladeSkies::SetFade", cmdSetFade, 0);
	addCommand(console, 0, "MarmaladeSkies::SetShader", cmdSetShader, 0);
	addCommand(console, 0, "MarmaladeSkies::List", cmdList, 0);
	addCommand(console, 0, "MarmaladeSkies::Get", cmdGet, 0);
	addCommand(console, 0, "MarmaladeSkies::Reload", cmdReload, 0);
	addCommand(console, 0, "MarmaladeSkies::SetAlpha", cmdSetAlpha, 0);
	addCommand(console, 0, "MarmaladeSkies::SetBlend", cmdSetBlend, 0);
	addCommand(console, 0, "MarmaladeSkies::SetHorizonBlend", cmdSetHorizonBlend, 0);
	addCommand(console, 0, "MarmaladeSkies::SetHaze", cmdSetHaze, 0);
	addCommand(console, 0, "MarmaladeSkies::ResetHaze", cmdResetHaze, 0);
	addCommand(console, 0, "MarmaladeSkies::SetLight", cmdSetLight, 0);
	addCommand(console, 0, "MarmaladeSkies::ResetLight", cmdResetLight, 0);
	addCommand(console, 0, "MarmaladeSkies::SetLightStrength", cmdSetLightStrength, 0);
	addCommand(console, 0, "MarmaladeSkies::SetGain", cmdSetGain, 0);
	addCommand(console, 0, "MarmaladeSkies::SetSpeed", cmdSetSpeed, 0);
	addCommand(console, 0, "MarmaladeSkies::SetProjection", cmdSetProjection, 0);
	addCommand(console, 0, "MarmaladeSkies::ExcludeGameAudio", cmdExcludeGameAudio, 0);
	addCommand(console, 0, "MarmaladeSkies::SetSkyRate", cmdSetSkyRate, 0);
	addCommand(console, 0, "MarmaladeSkies::SetSkyQuality", cmdSetSkyQuality, 0);
	addCommand(console, 0, "MarmaladeSkies::HidePlanets", cmdHidePlanets, 0);
	addCommand(console, 0, "MarmaladeSkies::FollowMap", cmdFollowMap, 0);
	addCommand(console, 0, "MarmaladeSkies::Save", cmdSavePrefs, 0);
	addCommand(console, 0, "MarmaladeSkies::SavePrefs", cmdSavePrefs, 0);
	addCommand(console, 0, "MarmaladeSkies::Load", cmdLoadPrefs, 0);
	addCommand(console, 0, "MarmaladeSkies::LoadPrefs", cmdLoadPrefs, 0);
	addCommand(console, 0, "MarmaladeSkies::ResetPrefs", cmdResetPrefs, 0);
	addCommand(console, 0, "MarmaladeSkies::Info", cmdInfo, 0);
	setVariable("MarmaladeSkies::Version", VERSION);
	setVariable("MarmaladeSkies::Enabled", gEnabled ? "True" : "False");
	gCommandsAdded = true;
}

// ---------------------------------------------------------------------------------------
// Startup (installed safely on the game thread on frame 1; rasadhlp's autoPluginLoader
// calls DllMain on a separate thread while the game is already running).

static void* gOldEndFrame = NULL;
static bool gStarted = false;
enum HookResult { HookFailed, HookInstalled, HookProtectionError };
static volatile LONG gBootstrap = HookFailed;

static void __stdcall onFrame();
static void frameHook();

// Neither a plain write nor an unconditional exchange is safe here. The game
// can call the hook as soon as the slot changes, so publish its predecessor first.
static HookResult installHook(void** slot, void* hook, void*& predecessor) {
	DWORD previous;
	if (!VirtualProtect(slot, sizeof(*slot), PAGE_READWRITE, &previous)) return HookFailed;
	bool installed = false;
	__try {
		for (int attempt = 0; attempt < 8; ++attempt) {
			void* current = *(void* volatile*)slot;
			if (!current || current == hook) break;
			predecessor = current;
			if (InterlockedCompareExchangePointer(slot, hook, current) == current) {
				installed = true;
				break;
			}
		}
	} __except (GetExceptionCode() == EXCEPTION_ACCESS_VIOLATION ?
		EXCEPTION_EXECUTE_HANDLER : EXCEPTION_CONTINUE_SEARCH) {
		// Another installer can restore page protection during the exchange.
	}
	DWORD ignored;
	BOOL restored = VirtualProtect(slot, sizeof(*slot), previous, &ignored);
	if (!installed) return HookFailed;
	return restored ? HookInstalled : HookProtectionError;
}

static void setup() {
	if (!isSupportedTribesExe()) {
		setVariable("MarmaladeSkies::Loaded", "False");
		print("MarmaladeSkies: unsupported Tribes.exe.");
		return;
	}
	HookResult result = installHook(SKY_RENDER_SLOT, (void*)hookSkyRender, gOrigSkyRender);
	if (result == HookFailed) {
		setVariable("MarmaladeSkies::Loaded", "False");
		print("MarmaladeSkies: could not install Sky::render hook.");
		return;
	}
	if (result == HookProtectionError)
		print("MarmaladeSkies: could not restore Sky::render page protection.");

	// Sky::render's own comparison with pref::skyDetail: fcomp dword ptr [its address].
	const BYTE* const compare = (const BYTE*)0x004d8658;
	if (compare[0] == 0xd8 && compare[1] == 0x1d) memcpy(&gStockSkyDetail, compare + 2, sizeof(gStockSkyDetail));

	if (hasExpectedPlanetRender())
		installHook(PLANET_RENDER_SLOT, (void*)hookPlanetRender, gOrigPlanetRender);
	if (hasExpectedLensFlareRender())
		installHook(LENSFLARE_RENDER_SLOT, (void*)hookLensFlareRender, gOrigLensFlareRender);

	setVariable("MarmaladeSkies::Loaded", "True");
	if (*CONSOLE)
		consolePrintf(*CONSOLE, 6, "MarmaladeSkies %s loaded (WASAPI audio + HDR GLSL/Shadertoy 3D sky)", VERSION);
}

static void __stdcall onFrame() {
	if (!gStarted) {
		if (gBootstrap == HookFailed || !*CONSOLE) return;
		gStarted = true;
		if (gBootstrap == HookProtectionError)
			print("MarmaladeSkies: could not restore endFrame page protection.");
		addCommands();
		loadAllPrefs(false);
		setup();
	}
	// Stay in the chain. Rewriting this slot during plugin loading could drop a
	// later hook. Reap stopped audio even while disabled or outside a mission.
	gAudio.service();
}

__declspec(naked) static void frameHook() {
	__asm {
		pushfd
		pushad
		call onFrame
		popad
		popfd
		jmp dword ptr [gOldEndFrame]
	}
}

BOOL APIENTRY DllMain(HMODULE hModule, DWORD reason, LPVOID) {
	if (reason == DLL_PROCESS_ATTACH) {
		gDllModule = hModule;
		// Validate exact Tribes.exe signatures before touching any engine memory.
		if (!isSupportedTribesExe()) return TRUE;
		InterlockedExchange(&gBootstrap, installHook(ENDFRAME_SLOT, (void*)frameHook, gOldEndFrame));
	}
	// Do NOT stop gAudio here (loader lock deadlock / teardown hazard; OS reclaims on exit).
	return TRUE;
}
