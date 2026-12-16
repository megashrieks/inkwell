#pragma once
// Minimal OpenGL 3.3 core API, loaded at runtime (no GL headers, no loader library).
// Functions drop the gl prefix (gl::Clear). Constants keep the GL_ prefix because some short
// names collide with Windows macros (NO_ERROR). Values are checked against Khronos glcorearb.h
// by tools/check_gl_constants.ps1.
#include "base/core.h"

#if IW_OS_WINDOWS
#define IW_GLAPI __stdcall
#else
#define IW_GLAPI
#endif

namespace iw::gl {

using GLenum = u32;
using GLuint = u32;
using GLint = i32;
using GLsizei = i32;
using GLboolean = u8;
using GLbitfield = u32;
using GLfloat = f32;
using GLchar = char;
using GLubyte = u8;
using GLsizeiptr = isize;
using GLintptr = isize;
using GLuint64 = u64;
using DebugProc = void(IW_GLAPI*)(GLenum source, GLenum type, GLuint id, GLenum severity, GLsizei length,
                                  const GLchar* message, const void* user);

// X(return type, name without the gl prefix, parameter list)
#define IW_GL_FUNCS(X) \
  X(const GLubyte*, GetString, (GLenum name)) \
  X(const GLubyte*, GetStringi, (GLenum name, GLuint index)) \
  X(void, GetIntegerv, (GLenum pname, GLint* data)) \
  X(GLenum, GetError, (void)) \
  X(void, Viewport, (GLint x, GLint y, GLsizei w, GLsizei h)) \
  X(void, Scissor, (GLint x, GLint y, GLsizei w, GLsizei h)) \
  X(void, Enable, (GLenum cap)) \
  X(void, Disable, (GLenum cap)) \
  X(void, ClearColor, (GLfloat r, GLfloat g, GLfloat b, GLfloat a)) \
  X(void, Clear, (GLbitfield mask)) \
  X(void, BlendFunc, (GLenum src, GLenum dst)) \
  X(void, PixelStorei, (GLenum pname, GLint param)) \
  X(void, ReadPixels, (GLint x, GLint y, GLsizei w, GLsizei h, GLenum format, GLenum type, void* pixels)) \
  X(void, Finish, (void)) \
  X(void, Flush, (void)) \
  X(void, GenTextures, (GLsizei n, GLuint* ids)) \
  X(void, DeleteTextures, (GLsizei n, const GLuint* ids)) \
  X(void, BindTexture, (GLenum target, GLuint id)) \
  X(void, TexImage2D, (GLenum target, GLint level, GLint internal_format, GLsizei w, GLsizei h, GLint border, \
                       GLenum format, GLenum type, const void* pixels)) \
  X(void, TexSubImage2D, (GLenum target, GLint level, GLint x, GLint y, GLsizei w, GLsizei h, GLenum format, \
                          GLenum type, const void* pixels)) \
  X(void, TexParameteri, (GLenum target, GLenum pname, GLint param)) \
  X(void, ActiveTexture, (GLenum unit)) \
  X(void, GenBuffers, (GLsizei n, GLuint* ids)) \
  X(void, DeleteBuffers, (GLsizei n, const GLuint* ids)) \
  X(void, BindBuffer, (GLenum target, GLuint id)) \
  X(void, BufferData, (GLenum target, GLsizeiptr size, const void* data, GLenum usage)) \
  X(void, GenQueries, (GLsizei n, GLuint* ids)) \
  X(void, DeleteQueries, (GLsizei n, const GLuint* ids)) \
  X(void, BeginQuery, (GLenum target, GLuint id)) \
  X(void, EndQuery, (GLenum target)) \
  X(void, GetQueryObjectiv, (GLuint id, GLenum pname, GLint* params)) \
  X(void, GetQueryObjectui64v, (GLuint id, GLenum pname, GLuint64* params)) \
  X(GLuint, CreateShader, (GLenum type)) \
  X(void, ShaderSource, (GLuint shader, GLsizei count, const GLchar* const* strings, const GLint* lengths)) \
  X(void, CompileShader, (GLuint shader)) \
  X(void, GetShaderiv, (GLuint shader, GLenum pname, GLint* params)) \
  X(void, GetShaderInfoLog, (GLuint shader, GLsizei size, GLsizei* length, GLchar* log)) \
  X(void, DeleteShader, (GLuint shader)) \
  X(GLuint, CreateProgram, (void)) \
  X(void, AttachShader, (GLuint program, GLuint shader)) \
  X(void, LinkProgram, (GLuint program)) \
  X(void, GetProgramiv, (GLuint program, GLenum pname, GLint* params)) \
  X(void, GetProgramInfoLog, (GLuint program, GLsizei size, GLsizei* length, GLchar* log)) \
  X(void, UseProgram, (GLuint program)) \
  X(void, DeleteProgram, (GLuint program)) \
  X(GLint, GetUniformLocation, (GLuint program, const GLchar* name)) \
  X(void, Uniform1i, (GLint loc, GLint v)) \
  X(void, Uniform2f, (GLint loc, GLfloat x, GLfloat y)) \
  X(void, Uniform4f, (GLint loc, GLfloat x, GLfloat y, GLfloat z, GLfloat w)) \
  X(void, EnableVertexAttribArray, (GLuint index)) \
  X(void, VertexAttribPointer, (GLuint index, GLint size, GLenum type, GLboolean normalized, GLsizei stride, \
                                const void* offset)) \
  X(void, VertexAttribDivisor, (GLuint index, GLuint divisor)) \
  X(void, GenVertexArrays, (GLsizei n, GLuint* ids)) \
  X(void, DeleteVertexArrays, (GLsizei n, const GLuint* ids)) \
  X(void, BindVertexArray, (GLuint id)) \
  X(void, GenFramebuffers, (GLsizei n, GLuint* ids)) \
  X(void, DeleteFramebuffers, (GLsizei n, const GLuint* ids)) \
  X(void, BindFramebuffer, (GLenum target, GLuint id)) \
  X(void, FramebufferTexture2D, (GLenum target, GLenum attachment, GLenum tex_target, GLuint tex, GLint level)) \
  X(GLenum, CheckFramebufferStatus, (GLenum target)) \
  X(void, BlitFramebuffer, (GLint sx0, GLint sy0, GLint sx1, GLint sy1, GLint dx0, GLint dy0, GLint dx1, GLint dy1, \
                            GLbitfield mask, GLenum filter)) \
  X(void, DrawArraysInstanced, (GLenum mode, GLint first, GLsizei count, GLsizei instances)) \
  X(void, TexBuffer, (GLenum target, GLenum internal_format, GLuint buffer))

// Not required for 3.3 core (KHR_debug / GL 4.3, ARB_get_program_binary / GL 4.1): may stay null.
#define IW_GL_OPTIONAL_FUNCS(X) \
  X(void, DebugMessageCallback, (DebugProc callback, const void* user)) \
  X(void, GetProgramBinary, (GLuint program, GLsizei size, GLsizei* length, GLenum* format, void* binary)) \
  X(void, ProgramBinary, (GLuint program, GLenum format, const void* binary, GLsizei length)) \
  X(void, ProgramParameteri, (GLuint program, GLenum pname, GLint value))

#define IW_GL_DECLARE(ret, name, params) \
  using PFN_##name = ret(IW_GLAPI*) params; \
  extern PFN_##name name;
IW_GL_FUNCS(IW_GL_DECLARE)
IW_GL_OPTIONAL_FUNCS(IW_GL_DECLARE)
#undef IW_GL_DECLARE

// Loads every function through get("glName"). Returns null on success, else the first missing name.
const char* load(void* (*get)(const char* name));

constexpr GLenum GL_NO_ERROR = 0;
constexpr GLenum GL_ONE = 1;
constexpr GLenum GL_TRIANGLE_STRIP = 0x0005;
constexpr GLenum GL_ONE_MINUS_SRC_ALPHA = 0x0303;
constexpr GLenum GL_CULL_FACE = 0x0B44;
constexpr GLenum GL_DEPTH_TEST = 0x0B71;
constexpr GLenum GL_DITHER = 0x0BD0;
constexpr GLenum GL_BLEND = 0x0BE2;
constexpr GLenum GL_SCISSOR_TEST = 0x0C11;
constexpr GLenum GL_UNPACK_ROW_LENGTH = 0x0CF2;
constexpr GLenum GL_UNPACK_ALIGNMENT = 0x0CF5;
constexpr GLenum GL_PACK_ALIGNMENT = 0x0D05;
constexpr GLenum GL_MAX_TEXTURE_SIZE = 0x0D33;
constexpr GLenum GL_TEXTURE_2D = 0x0DE1;
constexpr GLenum GL_UNSIGNED_BYTE = 0x1401;
constexpr GLenum GL_UNSIGNED_SHORT = 0x1403;
constexpr GLenum GL_FLOAT = 0x1406;
constexpr GLenum GL_RED = 0x1903;
constexpr GLenum GL_RGBA = 0x1908;
constexpr GLenum GL_VENDOR = 0x1F00;
constexpr GLenum GL_RENDERER = 0x1F01;
constexpr GLenum GL_VERSION = 0x1F02;
constexpr GLenum GL_EXTENSIONS = 0x1F03;
constexpr GLenum GL_NEAREST = 0x2600;
constexpr GLenum GL_LINEAR = 0x2601;
constexpr GLenum GL_TEXTURE_MAG_FILTER = 0x2800;
constexpr GLenum GL_TEXTURE_MIN_FILTER = 0x2801;
constexpr GLenum GL_TEXTURE_WRAP_S = 0x2802;
constexpr GLenum GL_TEXTURE_WRAP_T = 0x2803;
constexpr GLenum GL_COLOR_BUFFER_BIT = 0x00004000;
constexpr GLenum GL_RGBA8 = 0x8058;
constexpr GLenum GL_CLAMP_TO_EDGE = 0x812F;
constexpr GLenum GL_MAJOR_VERSION = 0x821B;
constexpr GLenum GL_MINOR_VERSION = 0x821C;
constexpr GLenum GL_NUM_EXTENSIONS = 0x821D;
constexpr GLenum GL_R8 = 0x8229;
constexpr GLenum GL_DEBUG_OUTPUT_SYNCHRONOUS = 0x8242;
constexpr GLenum GL_DEBUG_TYPE_ERROR = 0x824C;
constexpr GLenum GL_PROGRAM_BINARY_RETRIEVABLE_HINT = 0x8257;
constexpr GLenum GL_DEBUG_SEVERITY_NOTIFICATION = 0x826B;
constexpr GLenum GL_TEXTURE0 = 0x84C0;
constexpr GLenum GL_TEXTURE1 = 0x84C1;
constexpr GLenum GL_TEXTURE2 = 0x84C2;
constexpr GLenum GL_TEXTURE3 = 0x84C3;
constexpr GLenum GL_PROGRAM_BINARY_LENGTH = 0x8741;
constexpr GLenum GL_NUM_PROGRAM_BINARY_FORMATS = 0x87FE;
constexpr GLenum GL_RGBA32F = 0x8814;
constexpr GLenum GL_QUERY_RESULT = 0x8866;
constexpr GLenum GL_QUERY_RESULT_AVAILABLE = 0x8867;
constexpr GLenum GL_ARRAY_BUFFER = 0x8892;
constexpr GLenum GL_TIME_ELAPSED = 0x88BF;
constexpr GLenum GL_STREAM_DRAW = 0x88E0;
constexpr GLenum GL_FRAGMENT_SHADER = 0x8B30;
constexpr GLenum GL_VERTEX_SHADER = 0x8B31;
constexpr GLenum GL_COMPILE_STATUS = 0x8B81;
constexpr GLenum GL_LINK_STATUS = 0x8B82;
constexpr GLenum GL_INFO_LOG_LENGTH = 0x8B84;
constexpr GLenum GL_TEXTURE_BUFFER = 0x8C2A;
constexpr GLenum GL_READ_FRAMEBUFFER = 0x8CA8;
constexpr GLenum GL_DRAW_FRAMEBUFFER = 0x8CA9;
constexpr GLenum GL_FRAMEBUFFER_COMPLETE = 0x8CD5;
constexpr GLenum GL_COLOR_ATTACHMENT0 = 0x8CE0;
constexpr GLenum GL_FRAMEBUFFER = 0x8D40;
constexpr GLenum GL_DEBUG_SEVERITY_HIGH = 0x9146;
constexpr GLenum GL_DEBUG_OUTPUT = 0x92E0;

}  // namespace iw::gl
