// OpenGL 3.3 backend. The context comes from gl_context.h (WGL on Windows, GLX on X11); this
// file has no platform code.
//
// Frame: upload all quads with one BufferData, clear each damage rect of the persistent canvas
// FBO, draw every batch once per damage rect (scissored, instanced triangle strips), blit the
// canvas to the window (flipped: the canvas keeps device rows top-down) and swap. Without damage
// nothing is drawn or presented.
//
// Programs: compiled from GLSL, or loaded from GLOptions::cache_dir, where a run that compiled them
// left their binaries (ARB_get_program_binary): ~5 ms instead of ~55 on Intel's Windows driver.
#include "gpu/layer_pool.h"
#include "gpu/gl_api.h"
#include "gpu/gl_context.h"

namespace iw::gl {

#define IW_GL_DEFINE(ret, name, params) PFN_##name name;
IW_GL_FUNCS(IW_GL_DEFINE)
IW_GL_OPTIONAL_FUNCS(IW_GL_DEFINE)
#undef IW_GL_DEFINE

const char* load(void* (*get)(const char*)) {
#define IW_GL_LOAD(ret, name, params) \
  name = (PFN_##name)get("gl" #name); \
  if (!name) return "gl" #name;
  IW_GL_FUNCS(IW_GL_LOAD)
#undef IW_GL_LOAD
#define IW_GL_LOAD_OPTIONAL(ret, name, params) name = (PFN_##name)get("gl" #name);
  IW_GL_OPTIONAL_FUNCS(IW_GL_LOAD_OPTIONAL)
#undef IW_GL_LOAD_OPTIONAL
  return nullptr;
}

}  // namespace iw::gl

namespace iw::gpu {
using namespace iw::gl;

static void IW_GLAPI on_gl_debug(GLenum, GLenum type, GLuint id, GLenum severity, GLsizei, const GLchar* msg,
                                 const void* checking_texture) {
  if (severity == GL_DEBUG_SEVERITY_NOTIFICATION) return;
  // Synchronous delivery: make_texture and layer_create check and clean up errors from these
  // commands. Outside those calls the normal debug diagnostics still apply.
  if ((type == GL_DEBUG_TYPE_ERROR || severity == GL_DEBUG_SEVERITY_HIGH) && checking_texture && *(const bool*)checking_texture) {
    log_info("gl texture: %s", msg);
    return;
  }
  if (type == GL_DEBUG_TYPE_ERROR || severity == GL_DEBUG_SEVERITY_HIGH) IW_PANIC("OpenGL error %u: %s", id, msg);
  log_info("gl: %s", msg);
}

// Shader sources: the stage prelude (version, stage define, HLSL-style aliases), the quad math shared
// with the D3D11 and CPU backends, and the GLSL uber-shader, passed as three strings.
#define IW_GLSL_ALIASES \
  "#define float2 vec2\n#define float3 vec3\n#define float4 vec4\n#define lerp mix\n" \
  "#define saturate(x) clamp(x, 0.0, 1.0)\n#define atan2 atan\n"
static const char kVertexPrelude[] = "#version 330 core\n#define IW_VERTEX 1\n" IW_GLSL_ALIASES;
#define IW_GL_VARIANT(effects, transforms, side_border) \
  "#version 330 core\n#define IW_FRAGMENT 1\n#define IW_EFFECTS " #effects "\n#define IW_TRANSFORMS " #transforms \
  "\n#define IW_SIDE_BORDER " #side_border "\n" IW_GLSL_ALIASES
static const char* const kFragmentPreludes[QuadShaderCount] = {
    IW_GL_VARIANT(false, false, false), IW_GL_VARIANT(true, false, false),
    IW_GL_VARIANT(true, true, false), IW_GL_VARIANT(true, true, true)};
#undef IW_GL_VARIANT
#undef IW_GLSL_ALIASES
// #embed is standard in C23 and C++26; clang accepts it in C++20 as an extension.
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wc23-extensions"
static const char kQuadMath[] = {
#embed "shaders/quad_math.h"
    , 0};
static const char kQuadShader[] = {
#embed "shaders/quad.glsl"
    , 0};
#pragma clang diagnostic pop

struct GLTexture {
  GLuint id;
  i32 w, h;
  TexFormat format;
};

// A layer's render target (group opacity), pooled across frames.
struct GLLayer : LayerSlot {
  GLuint tex = 0, fbo = 0;
  explicit operator bool() const { return tex != 0; }
};

// The program cache file (GLOptions::cache_dir): this header, a GLProgramEntry per program, then
// their binaries in that order. key: gl_program_key; checksum: hash_bytes of all after the header
// (a partial write fails it).
struct GLProgramFileHeader {
  u32 magic;
  u32 count;
  u64 key;
  u64 checksum;
};
struct GLProgramEntry {
  u32 format;
  u32 size;
};
constexpr u32 kGLProgramMagic = 0x31505749;  // "IWP1": bump the digit when the layout changes
constexpr char kGLProgramFile[] = "gl_programs.bin";

static GLContext* g_loading;  // the context whose entry points gl::load is resolving

struct GLBackend final : Backend {
  GLContext* ctx = nullptr;
  bool loaded = false;     // GL entry points resolved: GL objects may exist
  bool checking_texture = false;
  bool offscreen = false;  // no window: the canvas is never presented (tests)
  String name_, device_;
  GLTimings timings;
  String cache_dir;  // GLOptions::cache_dir when the driver hands out program binaries, else empty
  u64 program_key = 0;

  GLuint programs[QuadShaderCount] = {};
  GLint u_frame[QuadShaderCount] = {};  // assigned by program_ready
  f32 frame_set[QuadShaderCount][4] = {};  // what each program's u_frame holds
  f32 frame[4] = {};         // the bound target's: 2 / width, 2 / height, origin x, y
  GLuint vao = 0, vbo = 0, composite_vbo = 0, clip_buf = 0, clip_tex = 0, grad_buf = 0, grad_tex = 0;
  GLuint canvas_fbo = 0, canvas_tex = 0, util_fbo = 0, dummy_gray = 0, dummy_image = 0;
  V2i size, canvas_alloc;
  Array<GLTexture> textures;  // handle = index + 1, id 0 = free slot
  Array<u8> clip_flags, needs;  // batch_needs, reused every frame
  LayerPool<GLLayer> layers;
  FramePlan plan;
  // The target stack of a frame: the canvas, then open layers.
  struct Bound {
    GLuint fbo;
    i32 w, h;
    V2i origin;  // device px of its first pixel
    u32 layer;   // layers index, kNoLayer for the canvas
  };
  Array<Bound> bound;
  GLuint queries[4] = {};
  bool query_pending[4] = {};
  u32 query_next = 0;
  Stats st;

  bool init(void* native_window, const GLOptions& opt, String* err) {
    timings.t = time_ns();
    offscreen = native_window == nullptr;
    bool core = false;
    ctx = gl_context_create(native_window, opt, &timings, &core, err);
    if (!ctx) return false;
    g_loading = ctx;
    const char* missing = gl::load([](const char* name) { return gl_context_proc(g_loading, name); });
    if (missing) {
      err->appendf("OpenGL function %s is missing", missing);
      return false;
    }
    loaded = true;
    timings.mark("load functions");
    name_.appendf("OpenGL %s%s", (const char*)GetString(GL_VERSION), core ? " (core)" : "");
    device_.append(cstr((const char*)GetString(GL_RENDERER)));
    if (opt.debug && DebugMessageCallback) {
      Enable(GL_DEBUG_OUTPUT);
      Enable(GL_DEBUG_OUTPUT_SYNCHRONOUS);
      DebugMessageCallback(on_gl_debug, &checking_texture);
    }
    if (!opt.cache_dir.empty() && program_binaries()) {
      cache_dir.append(opt.cache_dir);
      program_key = gl_program_key();
    }
    if (load_programs()) {
      timings.mark("programs from cache");
    } else {
      if (!link_programs(err)) return false;
      timings.mark("compile programs");
      if (cache_dir.len()) {
        save_programs();
        timings.mark("save programs");
      }
    }
    if (!init_resources()) {
      err->append("could not create initial OpenGL textures");
      return false;
    }
    set_vsync(true);
    timings.mark("buffers");
    return true;
  }

  // ARB_get_program_binary (core since 4.1) with a binary format at least.
  bool program_binaries() {
    if (!GetProgramBinary || !ProgramBinary || !ProgramParameteri) return false;
    GLint major = 0, minor = 0, n = 0, formats = 0;
    GetIntegerv(GL_MAJOR_VERSION, &major);
    GetIntegerv(GL_MINOR_VERSION, &minor);
    bool has = major > 4 || (major == 4 && minor >= 1);
    if (!has) GetIntegerv(GL_NUM_EXTENSIONS, &n);
    for (GLint i = 0; i < n && !has; i++)
      has = cstr((const char*)GetStringi(GL_EXTENSIONS, (GLuint)i)) == "GL_ARB_get_program_binary";
    if (has) GetIntegerv(GL_NUM_PROGRAM_BINARY_FORMATS, &formats);
    return formats > 0;
  }

  // What cached binaries must have been made from: this driver (its strings carry its version) and
  // these shader sources.
  static u64 gl_program_key() {
    const char* parts[] = {(const char*)GetString(GL_VENDOR), (const char*)GetString(GL_RENDERER),
                           (const char*)GetString(GL_VERSION), kVertexPrelude, kQuadMath, kQuadShader};
    u64 h = kGLProgramMagic;
    for (const char* s : parts) h = hash_combine(h, hash_bytes(s, strlen(s)));
    for (const char* s : kFragmentPreludes) h = hash_combine(h, hash_bytes(s, strlen(s)));
    return h;
  }

  String cache_file() const {
    String path;
    path.append(cache_dir.str());
#if IW_OS_WINDOWS
    path.append('\\');
#else
    path.append('/');
#endif
    path.append(cstr(kGLProgramFile));
    return path;
  }

  // The programs from the cache file, when it holds this driver's binaries of these sources.
  bool load_programs() {
    if (cache_dir.len() == 0) return false;
    Array<u8> file;
    if (!file_read(cache_file().str(), &file) || file.len < sizeof(GLProgramFileHeader)) return false;
    GLProgramFileHeader h;
    memcpy(&h, file.data, sizeof h);
    constexpr u32 n = IW_COUNT(programs);
    usize at = sizeof h + n * sizeof(GLProgramEntry);
    if (h.magic != kGLProgramMagic || h.key != program_key || h.count != n || file.len < at ||
        h.checksum != hash_bytes(file.data + sizeof h, file.len - sizeof h))
      return false;
    GLProgramEntry e[n];
    memcpy(e, file.data + sizeof h, sizeof e);
    for (u32 v = 0; v < n; v++) {
      if (e[v].size > file.len - at) return false;
      at += e[v].size;
    }
    at = sizeof h + sizeof e;
    for (u32 v = 0; v < n; v++) {
      programs[v] = CreateProgram();
      ProgramBinary(programs[v], e[v].format, file.data + at, (GLsizei)e[v].size);
      at += e[v].size;
    }
    bool ok = true;
    for (u32 v = 0; v < n && ok; v++) {
      GLint linked = 0;
      GetProgramiv(programs[v], GL_LINK_STATUS, &linked);
      ok = linked != 0;
    }
    if (!ok) {  // the driver turned them down: compile
      for (GLuint& p : programs) DeleteProgram(p), p = 0;
      return false;
    }
    for (u32 v = 0; v < n; v++) program_ready(v);
    return true;
  }

  // Writes the programs just linked to the cache file (best effort).
  void save_programs() {
    if (cache_dir.len() == 0) return;
    constexpr u32 n = IW_COUNT(programs);
    GLint sizes[n];
    usize total = sizeof(GLProgramFileHeader) + n * sizeof(GLProgramEntry);
    for (u32 v = 0; v < n; v++) {
      GetProgramiv(programs[v], GL_PROGRAM_BINARY_LENGTH, &sizes[v]);
      if (sizes[v] <= 0) return;
      total += (usize)sizes[v];
    }
    if (total > 0xFFFFFFFF) return;
    Array<u8> file;
    file.resize((u32)total);
    GLProgramEntry e[n];
    usize at = sizeof(GLProgramFileHeader) + sizeof e;
    for (u32 v = 0; v < n; v++) {
      GLsizei got = 0;
      GLenum format = 0;
      GetProgramBinary(programs[v], sizes[v], &got, &format, file.data + at);
      if (got != sizes[v]) return;
      e[v] = {format, (u32)got};
      at += (usize)got;
    }
    memcpy(file.data + sizeof(GLProgramFileHeader), e, sizeof e);
    GLProgramFileHeader h = {kGLProgramMagic, n, program_key, 0};
    h.checksum = hash_bytes(file.data + sizeof h, file.len - sizeof h);
    memcpy(file.data, &h, sizeof h);
    if (dir_create(cache_dir.str())) file_write(cache_file().str(), file.data, file.len);
  }

  // Compiles without waiting for the result (a driver may compile in the background meanwhile).
  GLuint compile(GLenum type, const char* prelude) {
    const char* src[] = {prelude, kQuadMath, kQuadShader};
    GLuint s = CreateShader(type);
    ShaderSource(s, (GLsizei)IW_COUNT(src), src, nullptr);
    CompileShader(s);
    return s;
  }

  bool compiled(GLuint s, const char* stage, String* err) {
    GLint ok = 0;
    GetShaderiv(s, GL_COMPILE_STATUS, &ok);
    if (ok) return true;
    char log[2048];
    GetShaderInfoLog(s, sizeof log, nullptr, log);
    err->appendf("%s shader: %s", stage, log);
    return false;
  }

  // One program per fragment variant, all sharing the vertex shader. Every compile and link is
  // issued before any result is asked for, so drivers that compile on other threads (NVIDIA, Mesa)
  // work on them at once.
  bool link_programs(String* err) {
    GLuint vs = compile(GL_VERTEX_SHADER, kVertexPrelude);
    GLuint fs[IW_COUNT(programs)];
    for (u32 v = 0; v < IW_COUNT(programs); v++) fs[v] = compile(GL_FRAGMENT_SHADER, kFragmentPreludes[v]);
    for (u32 v = 0; v < IW_COUNT(programs); v++) {
      GLuint p = programs[v] = CreateProgram();
      AttachShader(p, vs);
      AttachShader(p, fs[v]);
      if (cache_dir.len()) ProgramParameteri(p, GL_PROGRAM_BINARY_RETRIEVABLE_HINT, 1);
      LinkProgram(p);
    }
    bool ok = compiled(vs, "vertex", err);
    for (u32 v = 0; v < IW_COUNT(programs) && ok; v++) ok = compiled(fs[v], "fragment", err);
    for (u32 v = 0; v < IW_COUNT(programs) && ok; v++) {
      GLuint p = programs[v];
      GLint linked = 0;
      GetProgramiv(p, GL_LINK_STATUS, &linked);
      if (!linked) {
        char log[2048];
        GetProgramInfoLog(p, sizeof log, nullptr, log);
        err->appendf("shader link: %s", log);
        ok = false;
        break;
      }
      program_ready(v);
    }
    DeleteShader(vs);  // flagged: freed with the programs
    for (GLuint s : fs) DeleteShader(s);
    return ok;
  }

  // A linked program's uniforms: texture units, the frame's location.
  void program_ready(u32 v) {
    GLuint p = programs[v];
    UseProgram(p);
    Uniform1i(GetUniformLocation(p, "u_gray"), 0);
    Uniform1i(GetUniformLocation(p, "u_image"), 1);
    Uniform1i(GetUniformLocation(p, "u_clips"), 2);
    Uniform1i(GetUniformLocation(p, "u_gradients"), 3);
    u_frame[v] = GetUniformLocation(p, "u_frame");
  }

  bool init_resources() {
    GenVertexArrays(1, &vao);
    BindVertexArray(vao);
    GenBuffers(1, &vbo);
    GenBuffers(1, &composite_vbo);
    for (GLuint i = 0; i < 6; i++) {
      EnableVertexAttribArray(i);
      VertexAttribDivisor(i, 1);
    }
    GenBuffers(1, &clip_buf);
    GenTextures(1, &clip_tex);
    ActiveTexture(GL_TEXTURE2);
    BindTexture(GL_TEXTURE_BUFFER, clip_tex);
    BindBuffer(GL_TEXTURE_BUFFER, clip_buf);
    TexBuffer(GL_TEXTURE_BUFFER, GL_RGBA32F, clip_buf);
    GenBuffers(1, &grad_buf);
    GenTextures(1, &grad_tex);
    ActiveTexture(GL_TEXTURE3);
    BindTexture(GL_TEXTURE_BUFFER, grad_tex);
    BindBuffer(GL_TEXTURE_BUFFER, grad_buf);
    TexBuffer(GL_TEXTURE_BUFFER, GL_RGBA32F, grad_buf);
    const Gradient none = {};  // a data store until a frame brings gradients
    BufferData(GL_TEXTURE_BUFFER, sizeof none, &none, GL_STREAM_DRAW);
    ActiveTexture(GL_TEXTURE0);

    GenFramebuffers(1, &canvas_fbo);
    GenFramebuffers(1, &util_fbo);
    GenTextures(1, &canvas_tex);
    dummy_gray = make_texture(1, 1, TexFormat::R8);
    if (!dummy_gray) return false;
    dummy_image = make_texture(1, 1, TexFormat::RGBA8);
    if (!dummy_image) return false;
    GenQueries(4, queries);

    Disable(GL_DEPTH_TEST);
    Disable(GL_CULL_FACE);
    Disable(GL_DITHER);
    PixelStorei(GL_UNPACK_ALIGNMENT, 1);
    PixelStorei(GL_PACK_ALIGNMENT, 1);
    BlendFunc(GL_ONE, GL_ONE_MINUS_SRC_ALPHA);  // premultiplied alpha
    return true;
  }

  ~GLBackend() override {
    if (ctx && loaded) {
      for (GLTexture& t : textures)
        if (t.id) DeleteTextures(1, &t.id);
      layers.clear(*this);
      GLuint texs[] = {clip_tex, grad_tex, canvas_tex, dummy_gray, dummy_image};
      DeleteTextures(IW_COUNT(texs), texs);
      GLuint fbos[] = {canvas_fbo, util_fbo};
      DeleteFramebuffers(IW_COUNT(fbos), fbos);
      GLuint bufs[] = {vbo, composite_vbo, clip_buf, grad_buf};
      DeleteBuffers(IW_COUNT(bufs), bufs);
      DeleteQueries(4, queries);
      DeleteVertexArrays(1, &vao);
      for (GLuint p : programs)
        if (p) DeleteProgram(p);
    }
    gl_context_destroy(ctx);
  }

  Str name() override { return name_.str(); }
  Str device() override { return device_.str(); }
  Slice<const Timing> init_timings() override { return {timings.items, timings.count}; }
  const Stats& stats() override { return st; }
  void set_vsync(bool on) override {
    if (!offscreen) gl_context_swap_interval(ctx, on ? 1 : 0);
  }

  GLuint make_texture(i32 w, i32 h, TexFormat format) {
    if (!util_fbo) return 0;
    // Error flags belong to the context. Report prior commands' flags separately
    // so they cannot make a valid allocation look like a refusal.
    for (GLenum previous = GL_NO_ERROR;;) {
      GLenum e = GetError();
      if (e == GL_NO_ERROR) break;
      if (e == previous) return 0;  // no usable context to clear the error
      log_info("gl: error 0x%x before texture creation", e);
      previous = e;
    }
    checking_texture = true;
    GLuint id = 0;
    GenTextures(1, &id);
    if (id) BindTexture(GL_TEXTURE_2D, id);
    bool ok = GetError() == GL_NO_ERROR && id;
    if (ok) {
      TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
      TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
      TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
      TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
      bool gray = format == TexFormat::R8;
      TexImage2D(GL_TEXTURE_2D, 0, gray ? GL_R8 : GL_RGBA8, w, h, 0, gray ? GL_RED : GL_RGBA, GL_UNSIGNED_BYTE, nullptr);
      ok = GetError() == GL_NO_ERROR;
    }
    if (ok) {
      BindFramebuffer(GL_FRAMEBUFFER, util_fbo);
      ok = GetError() == GL_NO_ERROR;
      if (ok) {
        FramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, id, 0);
        ok = GetError() == GL_NO_ERROR && CheckFramebufferStatus(GL_FRAMEBUFFER) == GL_FRAMEBUFFER_COMPLETE;
        if (ok) {
          Disable(GL_SCISSOR_TEST);
          ClearColor(0, 0, 0, 0);
          Clear(GL_COLOR_BUFFER_BIT);
        }
        FramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, 0, 0);
      }
      BindFramebuffer(GL_FRAMEBUFFER, 0);
      if (GetError() != GL_NO_ERROR) ok = false;
    }
    checking_texture = false;
    if (ok) return id;
    if (id) DeleteTextures(1, &id);
    return 0;
  }

  GLTexture& tex(Texture h) {
    IW_CHECK(h && h <= textures.len && textures[h - 1].id);
    return textures[h - 1];
  }

  Texture texture_create(i32 w, i32 h, TexFormat format) override {
    IW_CHECK(w > 0 && h > 0);
    GLTexture t = {make_texture(w, h, format), w, h, format};
    if (!t.id) return 0;
    for (u32 i = 0; i < textures.len; i++) {
      if (!textures[i].id) {
        textures[i] = t;
        return i + 1;
      }
    }
    textures.push(t);
    return textures.len;
  }

  void texture_update(Texture handle, RectI r, const void* pixels, i32 stride) override {
    GLTexture& t = tex(handle);
    if (r.empty()) return;
    IW_CHECK(r.x0 >= 0 && r.y0 >= 0 && r.x1 <= t.w && r.y1 <= t.h && stride >= r.w());
    bool gray = t.format == TexFormat::R8;
    const u8* src = (const u8*)pixels;
    BindTexture(GL_TEXTURE_2D, t.id);
    PixelStorei(GL_UNPACK_ROW_LENGTH, stride);
    TexSubImage2D(GL_TEXTURE_2D, 0, r.x0, r.y0, r.w(), r.h(), gray ? GL_RED : GL_RGBA, GL_UNSIGNED_BYTE, src);
    PixelStorei(GL_UNPACK_ROW_LENGTH, 0);
  }

  void texture_destroy(Texture handle) override {
    if (!handle) return;
    GLTexture& t = tex(handle);
    DeleteTextures(1, &t.id);
    t = {};
  }

  // The canvas grows in 256 px steps and never shrinks, so live resizing rarely reallocates.
  void resize(V2i s) override {
    size = {max(s.x, 0), max(s.y, 0)};
    if (size.x == 0 || size.y == 0) return;
    if (size.x <= canvas_alloc.x && size.y <= canvas_alloc.y) return;
    usize alloc_x = max((usize)canvas_alloc.x, align_up((usize)size.x, 256));
    usize alloc_y = max((usize)canvas_alloc.y, align_up((usize)size.y, 256));
    if (alloc_x > (usize)INT32_MAX || alloc_y > (usize)INT32_MAX) return;
    GLuint next = make_texture((i32)alloc_x, (i32)alloc_y, TexFormat::RGBA8);
    if (!next) return;
    checking_texture = true;
    BindTexture(GL_TEXTURE_2D, next);
    TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    BindFramebuffer(GL_FRAMEBUFFER, canvas_fbo);
    FramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, next, 0);
    bool ok = GetError() == GL_NO_ERROR && CheckFramebufferStatus(GL_FRAMEBUFFER) == GL_FRAMEBUFFER_COMPLETE;
    if (!ok) {
      FramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, canvas_alloc.x > 0 ? canvas_tex : 0, 0);
      GetError();
    }
    checking_texture = false;
    if (!ok) {
      DeleteTextures(1, &next);
      return;
    }
    DeleteTextures(1, &canvas_tex);
    canvas_tex = next;
    canvas_alloc = {(i32)alloc_x, (i32)alloc_y};
  }

  // The canvas keeps device rows as GL window rows (row 0 first, upside down in GL's terms): the
  // rasterizer then breaks ties at pixel centers on horizontal edges the way Direct3D and the CPU
  // rasterizer do. Presenting flips it.
  void scissor(RectI r) { Scissor(r.x0, r.y0, r.w(), r.h()); }

  void set_attribs(u32 first) {
    usize base = (usize)first * sizeof(Quad);
    auto at = [base](usize offset) { return (const void*)(uintptr_t)(base + offset); };
    constexpr GLsizei stride = sizeof(Quad);
    VertexAttribPointer(0, 4, GL_FLOAT, 0, stride, at(offsetof(Quad, x0)));
    VertexAttribPointer(1, 4, GL_UNSIGNED_SHORT, 0, stride, at(offsetof(Quad, u0)));
    VertexAttribPointer(2, 4, GL_UNSIGNED_BYTE, 1, stride, at(offsetof(Quad, color)));
    VertexAttribPointer(3, 4, GL_UNSIGNED_BYTE, 1, stride, at(offsetof(Quad, border_color)));
    VertexAttribPointer(4, 4, GL_UNSIGNED_SHORT, 0, stride, at(offsetof(Quad, radius)));
    VertexAttribPointer(5, 4, GL_UNSIGNED_SHORT, 0, stride, at(offsetof(Quad, border)));
  }

  // Timer queries finish in order, so results are read oldest first until one is not ready.
  void poll_queries() {
    for (u32 k = 0; k < IW_COUNT(queries); k++) {
      u32 i = (query_next + k) % IW_COUNT(queries);
      if (!query_pending[i]) continue;
      GLint ready = 0;
      GetQueryObjectiv(queries[i], GL_QUERY_RESULT_AVAILABLE, &ready);
      if (!ready) break;
      GLuint64 ns = 0;
      GetQueryObjectui64v(queries[i], GL_QUERY_RESULT, &ns);
      st.gpu_ms = (f64)ns * 1e-6;
      query_pending[i] = false;
    }
  }

  void layer_free(GLLayer& l) {
    if (l.fbo) DeleteFramebuffers(1, &l.fbo);
    if (l.tex) DeleteTextures(1, &l.tex);
    l = {};
  }

  bool layer_create(GLLayer& l) {
#ifdef IW_TEST_GL_LAYER_ALLOC
    if (!IW_TEST_GL_LAYER_ALLOC()) return false;
#endif
    for (GLenum previous = GL_NO_ERROR;;) {
      GLenum e = GetError();
      if (e == GL_NO_ERROR) break;
      if (e == previous) return false;
      log_info("gl: error 0x%x before layer creation", e);
      previous = e;
    }
    checking_texture = true;
    GenTextures(1, &l.tex);
    if (l.tex) BindTexture(GL_TEXTURE_2D, l.tex);
    bool ok = GetError() == GL_NO_ERROR && l.tex;
    if (ok) {
      TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
      TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
      TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
      TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
      TexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, l.w, l.h, 0, GL_RGBA, GL_UNSIGNED_BYTE, nullptr);
      ok = GetError() == GL_NO_ERROR;
    }
    if (ok) {
      GenFramebuffers(1, &l.fbo);
      ok = GetError() == GL_NO_ERROR && l.fbo;
      if (ok) {
        BindFramebuffer(GL_FRAMEBUFFER, l.fbo);
        FramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, l.tex, 0);
        ok = GetError() == GL_NO_ERROR && CheckFramebufferStatus(GL_FRAMEBUFFER) == GL_FRAMEBUFFER_COMPLETE;
        BindFramebuffer(GL_FRAMEBUFFER, 0);
        if (GetError() != GL_NO_ERROR) ok = false;
      }
    }
    checking_texture = false;
    if (ok) return true;
    layer_free(l);
    return false;
  }

  void trim() override {
    layers.trim(*this, 0, 0);
    st.layers = 0;
  }

  // DrawList::move: a blit within one framebuffer must not overlap, so the pixels go through a
  // layer target and back, delta away. Applied when given (tests); paint never asks (moves_pixels).
  void move_pixels(const PixelMove& m, u64 now) {
    RectI r = intersect(m.rect, {0, 0, size.x, size.y});
    i32 dx = m.delta.x, dy = m.delta.y;
    if (r.empty() || (!dx && !dy) || dx <= -r.w() || dx >= r.w() || dy <= -r.h() || dy >= r.h()) return;
    RectI src = {r.x0 - min(dx, 0), r.y0 - min(dy, 0), r.x1 - max(dx, 0), r.y1 - max(dy, 0)};
    u32 li = layers.acquire(*this, src.w(), src.h(), now);
    Disable(GL_SCISSOR_TEST);  // blits obey it
    if (li != kNoLayer) {
      GLuint fbo = layers[li].fbo;
      BindFramebuffer(GL_READ_FRAMEBUFFER, canvas_fbo);
      BindFramebuffer(GL_DRAW_FRAMEBUFFER, fbo);
      BlitFramebuffer(src.x0, src.y0, src.x1, src.y1, 0, 0, src.w(), src.h(), GL_COLOR_BUFFER_BIT, GL_NEAREST);
      BindFramebuffer(GL_READ_FRAMEBUFFER, fbo);
      BindFramebuffer(GL_DRAW_FRAMEBUFFER, canvas_fbo);
      BlitFramebuffer(0, 0, src.w(), src.h(), src.x0 + dx, src.y0 + dy, src.x1 + dx, src.y1 + dy, GL_COLOR_BUFFER_BIT,
                      GL_NEAREST);
      layers.release(li);
      return;
    }
    // Scratch allocation failed: copy in place in non-overlapping strips, leading edge first.
    BindFramebuffer(GL_READ_FRAMEBUFFER, canvas_fbo);
    BindFramebuffer(GL_DRAW_FRAMEBUFFER, canvas_fbo);
    i32 shift = dy ? dy : dx, length = dy ? src.h() : src.w();
    for (i32 left = length; left > 0;) {
      i32 n = min(left, shift > 0 ? shift : -shift);
      i32 offset = shift > 0 ? left - n : length - left;
      RectI strip = src;
      if (dy) {
        strip.y0 += offset;
        strip.y1 = strip.y0 + n;
      } else {
        strip.x0 += offset;
        strip.x1 = strip.x0 + n;
      }
      BlitFramebuffer(strip.x0, strip.y0, strip.x1, strip.y1, strip.x0 + dx, strip.y0 + dy, strip.x1 + dx, strip.y1 + dy,
                      GL_COLOR_BUFFER_BIT, GL_NEAREST);
      left -= n;
    }
  }

  // Makes b the render target: its viewport, and the frame constants programs pick up when used.
  void bind_target(const Bound& b) {
    BindFramebuffer(GL_FRAMEBUFFER, b.fbo);
    Viewport(0, 0, b.w, b.h);
    frame[0] = 2.0f / (f32)b.w;
    frame[1] = 2.0f / (f32)b.h;
    frame[2] = (f32)b.origin.x;
    frame[3] = (f32)b.origin.y;
  }

  void use_program(u32 v) {
    UseProgram(programs[v]);
    if (memcmp(frame_set[v], frame, sizeof frame) != 0) {
      Uniform4f(u_frame[v], frame[0], frame[1], frame[2], frame[3]);
      memcpy(frame_set[v], frame, sizeof frame);
    }
  }

  void render(const DrawList& dl) override {
    u64 t0 = time_ns();
    poll_queries();
    if (size.x == 0 || size.y == 0 || size.x > canvas_alloc.x || size.y > canvas_alloc.y) return;
    RectI rects[kMaxDamageRects];
    u32 n = merge_damage(dl.damage.slice(), {0, 0, size.x, size.y}, rects, kMaxDamageRects);
    if (n == 0) return;
    IW_ASSERT(dl.clips.len > 0 && dl.batches.len > 0);
    plan_frame(dl, rects, n, &plan);
    layers.trim(*this, t0);

    u32 qi = query_next;
    bool timed = !query_pending[qi];
    if (timed) BeginQuery(GL_TIME_ELAPSED, queries[qi]);

    move_pixels(dl.move, t0);
    bound.clear();
    bound.push({canvas_fbo, size.x, size.y, {0, 0}, kNoLayer});
    bind_target(bound.last());
    Enable(GL_SCISSOR_TEST);
    f32 a = (f32)dl.clear.a / 255.0f;
    ClearColor((f32)dl.clear.r / 255.0f * a, (f32)dl.clear.g / 255.0f * a, (f32)dl.clear.b / 255.0f * a, a);
    u64 damage_px = 0;
    for (u32 i = 0; i < n; i++) {
      scissor(rects[i]);
      Clear(GL_COLOR_BUFFER_BIT);
      damage_px += (u64)rects[i].area();
    }

    BindBuffer(GL_ARRAY_BUFFER, vbo);
    BufferData(GL_ARRAY_BUFFER, (GLsizeiptr)(dl.quads.len * sizeof(Quad)), dl.quads.data, GL_STREAM_DRAW);
    if (!plan.composites.empty()) {  // the layers' composite quads, in a buffer of their own
      BindBuffer(GL_ARRAY_BUFFER, composite_vbo);
      BufferData(GL_ARRAY_BUFFER, (GLsizeiptr)(plan.composites.len * sizeof(Quad)), plan.composites.data, GL_STREAM_DRAW);
      BindBuffer(GL_ARRAY_BUFFER, vbo);
    }
    BindBuffer(GL_TEXTURE_BUFFER, clip_buf);
    BufferData(GL_TEXTURE_BUFFER, (GLsizeiptr)(dl.clips.len * sizeof(Clip)), dl.clips.data, GL_STREAM_DRAW);
    if (!dl.gradients.empty()) {
      BindBuffer(GL_TEXTURE_BUFFER, grad_buf);
      BufferData(GL_TEXTURE_BUFFER, (GLsizeiptr)(dl.gradients.len * sizeof(Gradient)), dl.gradients.data, GL_STREAM_DRAW);
    }
    BindVertexArray(vao);
    Enable(GL_BLEND);
    batch_needs(dl, &clip_flags, &needs);
    u32 bound_program = ~0u;

    // Scissor rects of a region set, in the bound target's pixels.
    RectI srects[kMaxDamageRects];
    auto scissors = [&](const RegionSet& set) {
      V2i o = bound.last().origin;
      for (u32 i = 0; i < set.count; i++) {
        const RectI& r = plan.rects[set.first + i];
        srects[i] = {r.x0 - o.x, r.y0 - o.y, r.x1 - o.x, r.y1 - o.y};
      }
    };

    // Batch outer, region rect inner: the rects are disjoint, so every pixel still sees the quads
    // in list order.
    u32 batches = 0, draws = 0;
    GLuint bound_gray = 0, bound_image = 0;
    auto bind_textures = [&](GLuint gray, GLuint image) {
      if (gray != bound_gray) {
        ActiveTexture(GL_TEXTURE0);
        BindTexture(GL_TEXTURE_2D, gray);
        bound_gray = gray;
      }
      if (image != bound_image) {
        ActiveTexture(GL_TEXTURE1);
        BindTexture(GL_TEXTURE_2D, image);
        ActiveTexture(GL_TEXTURE0);
        bound_image = image;
      }
    };
    for (u32 i_step = 0; i_step < plan.steps.len; i_step++) {
      const DrawStep& step = plan.steps[i_step];
      const RegionSet& set = plan.sets[step.set];
      if (step.kind == StepBatches) {
        scissors(set);
        for (u32 b = step.a; b < step.b; b++) {
          const Batch& batch = dl.batches[b];
          u32 end = b + 1 < dl.batches.len ? dl.batches[b + 1].first : dl.quads.len;
          if (end <= batch.first) continue;
          u32 v = quad_shader(needs[b]);
          if (v != bound_program) {
            use_program(v);
            bound_program = v;
          }
          bind_textures(batch.gray ? tex(batch.gray).id : dummy_gray, batch.image ? tex(batch.image).id : dummy_image);
          set_attribs(batch.first);
          for (u32 i = 0; i < set.count; i++) {
            scissor(srects[i]);
            DrawArraysInstanced(GL_TRIANGLE_STRIP, 0, 4, (GLsizei)(end - batch.first));
          }
          batches++;
          draws += set.count;
        }
      } else if (step.kind == StepLayerBegin) {
        u32 li = layers.acquire(*this, set.bounds.w(), set.bounds.h(), t0);
        bound_gray = 0;  // creating a target may have bound it to unit 0
        if (li == kNoLayer) {
          BindFramebuffer(GL_FRAMEBUFFER, bound.last().fbo);
          while (i_step + 1 < plan.steps.len && !(plan.steps[i_step].kind == StepLayerEnd && plan.steps[i_step].a == step.a)) {
            i_step++;
          }
          continue;
        }
        const GLLayer& l = layers[li];
        bound.push({l.fbo, l.w, l.h, {set.bounds.x0, set.bounds.y0}, li});
        bind_target(bound.last());
        // Cleared by drawing the composite quad over the zero texels of the dummy image, unblended:
        // Intel's GL driver turns a Clear into a fast clear that does not wait for the composite
        // that just read this target (the previous layer's), a draw is ordered after it.
        use_program(0);
        bound_program = 0;
        bind_textures(dummy_gray, dummy_image);
        BindBuffer(GL_ARRAY_BUFFER, composite_vbo);
        set_attribs(step.b);
        BindBuffer(GL_ARRAY_BUFFER, vbo);
        Disable(GL_BLEND);
        scissors(set);
        for (u32 i = 0; i < set.count; i++) {
          scissor(srects[i]);
          DrawArraysInstanced(GL_TRIANGLE_STRIP, 0, 4, 1);
        }
        Enable(GL_BLEND);
      } else {
        // The layer over the enclosing target: its texels at whole pixels (exact), times the opacity.
        Bound layer = bound.last();
        bound.pop();
        bind_target(bound.last());
        use_program(0);
        bound_program = 0;
        bind_textures(dummy_gray, layers[layer.layer].tex);
        BindBuffer(GL_ARRAY_BUFFER, composite_vbo);
        set_attribs(step.b);
        BindBuffer(GL_ARRAY_BUFFER, vbo);  // the attributes keep their buffer; the next batches use this one
        scissors(set);
        for (u32 i = 0; i < set.count; i++) {
          scissor(srects[i]);
          DrawArraysInstanced(GL_TRIANGLE_STRIP, 0, 4, 1);
        }
        draws += set.count;
        bind_textures(bound_gray, dummy_image);  // unbound before the target can be drawn into again
        layers.release(layer.layer);
      }
    }

    // The back buffer is undefined after a swap, so the whole canvas is copied every frame.
    // Blits obey the scissor test. Offscreen canvases stay in their framebuffer.
    Disable(GL_SCISSOR_TEST);
    if (!offscreen) {
      BindFramebuffer(GL_READ_FRAMEBUFFER, canvas_fbo);
      BindFramebuffer(GL_DRAW_FRAMEBUFFER, 0);
      BlitFramebuffer(0, 0, size.x, size.y, 0, size.y, size.x, 0, GL_COLOR_BUFFER_BIT, GL_NEAREST);  // flipped
    }
    if (timed) {
      EndQuery(GL_TIME_ELAPSED);
      query_pending[qi] = true;
      query_next = (qi + 1) % IW_COUNT(queries);
    }
    st.cpu_ms = ms_since(t0);
    u64 t1 = time_ns();
    if (!offscreen) gl_context_swap(ctx);
    st.swap_ms = ms_since(t1);
    st.quads = dl.quads.len;
    st.batches = batches;
    st.draw_calls = draws;
    st.damage_rects = n;
    st.damage_px = damage_px;
    st.layers = layers.count();
  }

  // Returns premultiplied RGBA8, rows top-down.
  bool read_pixels(RectI r, u8* rgba) override {
    if (r.empty() || size.x > canvas_alloc.x || size.y > canvas_alloc.y || r.x0 < 0 || r.y0 < 0 || r.x1 > size.x || r.y1 > size.y)
      return false;
    BindFramebuffer(GL_READ_FRAMEBUFFER, canvas_fbo);
    ReadPixels(r.x0, r.y0, r.w(), r.h(), GL_RGBA, GL_UNSIGNED_BYTE, rgba);  // canvas rows are top-down
    return true;
  }

  void finish() override {
    Finish();
    poll_queries();
  }
};

Backend* create_gl_backend(void* native_window, const GLOptions& options, String* err) {
  GLBackend* b = heap_new<GLBackend>();
  if (!b->init(native_window, options, err)) {
    heap_delete(b);
    return nullptr;
  }
  return b;
}

}  // namespace iw::gpu
