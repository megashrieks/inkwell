// Metal backend, the default on macOS. Objective-C++ (ARC).
//
// Frame: upload the quads (a shared buffer per frame in flight), apply any explicit pixel move,
// redraw each damage rect of the persistent canvas texture (scissored strips; cleared by a quad
// drawn without blending), copy the canvas to the layer's drawable and present. CAMetalLayer
// drawables do not keep their contents between frames, hence the canvas. Shaders are a metallib
// compiled at build time (quad.metal, which includes the shared quad_math.h).
//
// The first frame appears atomically: the CAMetalLayer joins the view's layer tree in the same Core
// Animation transaction that presents it, so no empty layer ever covers the CPU first frame.
#include "gpu/layer_pool.h"
#include "gpu/metal_move_internal.h"
#include "platform/native.h"

#import <Metal/Metal.h>
#import <QuartzCore/QuartzCore.h>

#include "quad_metallib.h"  // build/<config>/gen: kQuadMetallib, from src/gpu/shaders/quad.metal

namespace iw::gpu {

namespace {

constexpr u32 kFramesInFlight = 3;

struct MetalTexture {
  id<MTLTexture> tex;
  i32 w, h;
  TexFormat format;
};

// A layer's render target (group opacity), pooled across frames.
struct MetalLayer : LayerSlot {
  id<MTLTexture> tex;
  explicit operator bool() const { return tex != nil; }
};

struct MetalBackend final : Backend {
  id<MTLDevice> mtl;
  id<MTLCommandQueue> queue;
  // Premultiplied alpha, per pixel shader variant (batch_needs): rects, glyphs and images; and
  // effects (shadows, dashed borders); and transforms.
  id<MTLRenderPipelineState> blend_pso[QuadShaderCount];
  id<MTLRenderPipelineState> replace_pso;  // no blending: clears damage rects
  id<MTLTexture> dummy[2];                 // 1x1 zero R8 and RGBA8 for batches without that texture
  const MacNative* native = nullptr;
  CAMetalLayer* layer = nil;
  bool layer_attached = false;
  id<MTLTexture> canvas;
  V2i size, canvas_size;
  id<MTLBuffer> quad_buf[kFramesInFlight];
  id<MTLBuffer> clip_buf[kFramesInFlight];
  id<MTLBuffer> grad_buf[kFramesInFlight];  // gradients, for the fragment stage
  u32 frame = 0;
  dispatch_semaphore_t in_flight;
  id<MTLCommandBuffer> last_cb;
  Array<MetalTexture> textures;  // handle = index + 1, tex nil = free slot
  Array<u8> clip_flags, needs;   // batch_needs, reused every frame
  LayerPool<MetalLayer> layers;
  FramePlan plan;
  // The target stack of a frame: the canvas, then open layers.
  struct Bound {
    u32 layer;   // layers index, kNoLayer for the canvas
    V2i size;    // the viewport: the drawable size for the canvas, the target's for layers
    V2i origin;  // device px of its top-left pixel
  };
  Array<Bound> bound;
  bool vsync = true;
  Stats st;
  u64 gpu_ns_bits = 0;  // the last finished frame's GPU time (written by completion handlers)
  String name_, device_;
  Timing timings[8];
  u32 timing_count = 0;
  u64 timing_t = 0;

  void mark(Str step) {
    u64 now = time_ns();
    if (timing_count < IW_COUNT(timings)) timings[timing_count++] = {step, (f64)(now - timing_t) * 1e-6};
    timing_t = now;
  }

  ~MetalBackend() override {
    if (last_cb) [last_cb waitUntilCompleted];
    if (layer_attached) [layer removeFromSuperlayer];
  }

  Str name() override { return name_.str(); }
  Str device() override { return device_.str(); }
  Slice<const Timing> init_timings() override { return {timings, timing_count}; }
  const Stats& stats() override {
    u64 ns = __atomic_load_n(&gpu_ns_bits, __ATOMIC_RELAXED);
    if (ns) st.gpu_ms = (f64)ns * 1e-6;
    return st;
  }
  void set_vsync(bool on) override {
    vsync = on;
    if (layer) layer.displaySyncEnabled = on;
  }

  MTLResourceOptions texture_storage() const {
    return mtl.hasUnifiedMemory ? MTLResourceStorageModeShared : MTLResourceStorageModeManaged;
  }

  id<MTLTexture> make_texture(i32 w, i32 h, TexFormat format) {
    MTLTextureDescriptor* td =
        [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:format == TexFormat::R8 ? MTLPixelFormatR8Unorm
                                                                                         : MTLPixelFormatRGBA8Unorm
                                                           width:(NSUInteger)w
                                                          height:(NSUInteger)h
                                                       mipmapped:NO];
    td.usage = MTLTextureUsageShaderRead;
    td.resourceOptions = texture_storage();
    id<MTLTexture> t = [mtl newTextureWithDescriptor:td];
    if (!t) return nil;
    // Contents start zeroed (Metal leaves them undefined).
    usize bpp = format == TexFormat::R8 ? 1 : 4;
    void* zeros = heap_alloc_zero((usize)w * (usize)h * bpp);
    [t replaceRegion:MTLRegionMake2D(0, 0, (NSUInteger)w, (NSUInteger)h) mipmapLevel:0 withBytes:zeros
         bytesPerRow:(NSUInteger)w * bpp];
    heap_free(zeros);
    return t;
  }

  bool init(const MacNative* n, String* err) {
    timing_t = time_ns();
    native = n;
    mtl = MTLCreateSystemDefaultDevice();
    if (!mtl) {
      err->append("no Metal device");
      return false;
    }
    mark("MTLCreateSystemDefaultDevice");
    queue = [mtl newCommandQueue];
    NSError* error = nil;
    dispatch_data_t data = dispatch_data_create(kQuadMetallib, sizeof kQuadMetallib, nullptr, DISPATCH_DATA_DESTRUCTOR_DEFAULT);
    id<MTLLibrary> lib = [mtl newLibraryWithData:data error:&error];
    if (!lib) {
      err->appendf("metallib: %s", error.localizedDescription.UTF8String);
      return false;
    }
    MTLRenderPipelineDescriptor* pd = [MTLRenderPipelineDescriptor new];
    pd.vertexFunction = [lib newFunctionWithName:@"vs_main"];
    pd.fragmentFunction = [lib newFunctionWithName:@"ps_plain"];
    pd.colorAttachments[0].pixelFormat = MTLPixelFormatBGRA8Unorm;
    replace_pso = [mtl newRenderPipelineStateWithDescriptor:pd error:&error];
    pd.colorAttachments[0].blendingEnabled = YES;
    pd.colorAttachments[0].sourceRGBBlendFactor = MTLBlendFactorOne;
    pd.colorAttachments[0].sourceAlphaBlendFactor = MTLBlendFactorOne;
    pd.colorAttachments[0].destinationRGBBlendFactor = MTLBlendFactorOneMinusSourceAlpha;
    pd.colorAttachments[0].destinationAlphaBlendFactor = MTLBlendFactorOneMinusSourceAlpha;
    NSString* const fragments[QuadShaderCount] = {@"ps_plain", @"ps_effects", @"ps_main", @"ps_side_border"};
    bool ok = replace_pso != nil;
    for (u32 v = 0; v < QuadShaderCount && ok; v++) {
      pd.fragmentFunction = [lib newFunctionWithName:fragments[v]];
      blend_pso[v] = [mtl newRenderPipelineStateWithDescriptor:pd error:&error];
      ok = blend_pso[v] != nil;
    }
    if (!ok) {
      err->appendf("pipeline: %s", error ? error.localizedDescription.UTF8String : "?");
      return false;
    }
    dummy[0] = make_texture(1, 1, TexFormat::R8);
    if (dummy[0]) dummy[1] = make_texture(1, 1, TexFormat::RGBA8);
    if (!dummy[1]) {
      err->append("could not create initial Metal textures");
      return false;
    }
    in_flight = dispatch_semaphore_create(kFramesInFlight);
    name_.append("Metal");
    device_.append(cstr(mtl.name.UTF8String));
    mark("pipeline");
    if (native && native->layer) {
      layer = [CAMetalLayer layer];
      layer.device = mtl;
      layer.pixelFormat = MTLPixelFormatBGRA8Unorm;
      layer.framebufferOnly = NO;  // the canvas is copied into the drawable
      layer.opaque = YES;
      layer.contentsScale = native->scale;
      layer.maximumDrawableCount = 2;  // lowest latency
      layer.displaySyncEnabled = YES;
      CGColorSpaceRef srgb = CGColorSpaceCreateWithName(kCGColorSpaceSRGB);  // as the CPU frame's image
      layer.colorspace = srgb;
      CGColorSpaceRelease(srgb);
      CALayer* parent = (__bridge CALayer*)native->layer;
      layer.frame = parent.bounds;
      layer.autoresizingMask = kCALayerWidthSizable | kCALayerHeightSizable;
      mark("layer");
    }
    return true;
  }

  MetalTexture& tex(Texture h) {
    IW_CHECK(h && h <= textures.len && textures[h - 1].tex);
    return textures[h - 1];
  }

  Texture texture_create(i32 w, i32 h, TexFormat format) override {
    IW_CHECK(w > 0 && h > 0);
    MetalTexture t = {make_texture(w, h, format), w, h, format};
    if (!t.tex) return 0;
    for (u32 i = 0; i < textures.len; i++) {
      if (!textures[i].tex) {
        textures[i] = t;
        return i + 1;
      }
    }
    textures.push(t);
    return textures.len;
  }

  void texture_update(Texture handle, RectI r, const void* pixels, i32 stride) override {
    MetalTexture& t = tex(handle);
    if (r.empty()) return;
    IW_CHECK(r.x0 >= 0 && r.y0 >= 0 && r.x1 <= t.w && r.y1 <= t.h && stride >= r.w());
    usize bpp = t.format == TexFormat::R8 ? 1 : 4;
    const u8* src = (const u8*)pixels;
    [t.tex replaceRegion:MTLRegionMake2D((NSUInteger)r.x0, (NSUInteger)r.y0, (NSUInteger)r.w(), (NSUInteger)r.h())
             mipmapLevel:0
               withBytes:src
             bytesPerRow:(NSUInteger)stride * bpp];
  }

  void texture_destroy(Texture handle) override {
    if (!handle) return;
    tex(handle) = {};
  }

  // The canvas grows in 256 px steps and never shrinks, so live resizing rarely reallocates.
  void resize(V2i s) override {
    size = {max(s.x, 0), max(s.y, 0)};
    if (layer) layer.drawableSize = CGSizeMake(size.x, size.y);
    if (size.x == 0 || size.y == 0) return;
    if (size.x <= canvas_size.x && size.y <= canvas_size.y) return;
    usize alloc_x = max((usize)canvas_size.x, align_up((usize)size.x, 256));
    usize alloc_y = max((usize)canvas_size.y, align_up((usize)size.y, 256));
    if (alloc_x > (usize)INT32_MAX || alloc_y > (usize)INT32_MAX) return;
    MTLTextureDescriptor* td = [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:MTLPixelFormatBGRA8Unorm
                                                                                  width:(NSUInteger)alloc_x
                                                                                 height:(NSUInteger)alloc_y
                                                                              mipmapped:NO];
    td.usage = MTLTextureUsageRenderTarget;
    td.storageMode = MTLStorageModePrivate;
#ifdef IW_TEST_METAL_CANVAS_TEXTURE
    id<MTLTexture> next = IW_TEST_METAL_CANVAS_TEXTURE([mtl newTextureWithDescriptor:td]);
#else
    id<MTLTexture> next = [mtl newTextureWithDescriptor:td];
#endif
    if (!next) return;
    canvas = next;
    canvas_size = {(i32)alloc_x, (i32)alloc_y};
  }

  id<MTLBuffer> fit(id<MTLBuffer> buf, usize bytes) {
    if (buf && buf.length >= bytes) return buf;
    usize cap = max<usize>(bytes + bytes / 2, 64 * 1024);
    return [mtl newBufferWithLength:cap options:MTLResourceStorageModeShared | MTLResourceCPUCacheModeWriteCombined];
  }

  void layer_free(MetalLayer& l) { l = {}; }

  bool layer_create(MetalLayer& l) {
    MTLTextureDescriptor* td = [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:MTLPixelFormatBGRA8Unorm
                                                                                  width:(NSUInteger)l.w
                                                                                 height:(NSUInteger)l.h
                                                                              mipmapped:NO];
    td.usage = MTLTextureUsageRenderTarget | MTLTextureUsageShaderRead;
    td.storageMode = MTLStorageModePrivate;
#ifdef IW_TEST_METAL_LAYER_TEXTURE
    l.tex = IW_TEST_METAL_LAYER_TEXTURE([mtl newTextureWithDescriptor:td]);
#else
    l.tex = [mtl newTextureWithDescriptor:td];
#endif
    return l.tex != nil;
  }

  void trim() override {
    layers.trim(*this, 0, 0);
    st.layers = 0;
  }

  void move_pixels(id<MTLCommandBuffer> cb, const PixelMove& m, u64 now) {
    id<MTLBlitCommandEncoder> blit = nil;
    auto acquire = [&](i32 w, i32 h) {
      u32 scratch = layers.acquire(*this, w, h, now);
      blit = [cb blitCommandEncoder];
      return scratch;
    };
    auto copy = [&](u32 from, RectI src, u32 to, V2i dst) {
      id<MTLTexture> source = from == kNoLayer ? canvas : layers[from].tex;
      id<MTLTexture> target = to == kNoLayer ? canvas : layers[to].tex;
      [blit copyFromTexture:source sourceSlice:0 sourceLevel:0 sourceOrigin:MTLOriginMake(src.x0, src.y0, 0)
                 sourceSize:MTLSizeMake(src.w(), src.h(), 1) toTexture:target destinationSlice:0 destinationLevel:0
          destinationOrigin:MTLOriginMake(dst.x, dst.y, 0)];
    };
    u32 scratch = metal_detail::encode_move(m, size, acquire, copy);
    if (blit) [blit endEncoding];
    if (scratch != kNoLayer) layers.release(scratch);
  }

  // A render pass into the target b (its contents kept, or cleared to transparent), with the
  // frame's buffers and b's frame constants (scale and origin) bound.
  id<MTLRenderCommandEncoder> begin_pass(id<MTLCommandBuffer> cb, const Bound& b, bool clear, u32 slot) {
    MTLRenderPassDescriptor* rp = [MTLRenderPassDescriptor renderPassDescriptor];
    rp.colorAttachments[0].texture = b.layer == kNoLayer ? canvas : layers[b.layer].tex;
#ifdef IW_TEST_METAL_PASS
    IW_TEST_METAL_PASS(rp.colorAttachments[0].texture);
#endif
    rp.colorAttachments[0].loadAction = clear ? MTLLoadActionClear : MTLLoadActionLoad;
    rp.colorAttachments[0].clearColor = MTLClearColorMake(0, 0, 0, 0);
    rp.colorAttachments[0].storeAction = MTLStoreActionStore;
    id<MTLRenderCommandEncoder> enc = [cb renderCommandEncoderWithDescriptor:rp];
    MTLViewport vp = {0, 0, (double)b.size.x, (double)b.size.y, 0, 1};
    [enc setViewport:vp];
    const f32 frame_constants[4] = {2.0f / (f32)b.size.x, -2.0f / (f32)b.size.y, (f32)b.origin.x, (f32)b.origin.y};
    [enc setVertexBuffer:quad_buf[slot] offset:0 atIndex:0];
    [enc setVertexBuffer:clip_buf[slot] offset:0 atIndex:1];
    [enc setVertexBytes:frame_constants length:sizeof frame_constants atIndex:2];
    [enc setFragmentBuffer:grad_buf[slot] offset:0 atIndex:0];
    [enc setFragmentBuffer:clip_buf[slot] offset:0 atIndex:2];
    [enc setFragmentBytes:frame_constants length:sizeof frame_constants atIndex:1];
    return enc;
  }

  void render(const DrawList& dl) override {
    if (!canvas || size.x <= 0 || size.y <= 0 || size.x > canvas_size.x || size.y > canvas_size.y) return;
    RectI rects[kMaxDamageRects];
    u32 n = merge_damage(dl.damage.slice(), {0, 0, size.x, size.y}, rects, kMaxDamageRects);
    if (n == 0) return;
    IW_ASSERT(dl.clips.len > 0 && dl.batches.len > 0);
    u64 wait_start = time_ns();
    dispatch_semaphore_wait(in_flight, DISPATCH_TIME_FOREVER);  // this frame's buffers are free again
    f64 wait_ms = ms_since(wait_start);
    u64 t0 = time_ns();
    plan_frame(dl, rects, n, &plan);
    layers.trim(*this, t0);
    @autoreleasepool {
      // Quads, then one clear quad per damage rect (drawn first, without blending), then the
      // layers' composite quads.
      u32 slot = frame++ % kFramesInFlight;
      u32 clears = dl.quads.len, composites = dl.quads.len + n;
      quad_buf[slot] = fit(quad_buf[slot], (composites + plan.composites.len) * sizeof(Quad));
      clip_buf[slot] = fit(clip_buf[slot], dl.clips.len * sizeof(Clip));
      grad_buf[slot] = fit(grad_buf[slot], max<u32>(dl.gradients.len, 1) * sizeof(Gradient));
      Quad* q = (Quad*)quad_buf[slot].contents;
      if (dl.quads.len) memcpy(q, dl.quads.data, dl.quads.len * sizeof(Quad));
      u64 damage_px = 0;
      for (u32 i = 0; i < n; i++) {
        const RectI& r = rects[i];
        q[clears + i] = {.x0 = (f32)r.x0 - 2, .y0 = (f32)r.y0 - 2, .x1 = (f32)r.x1 + 2, .y1 = (f32)r.y1 + 2,
                         .color = dl.clear, .kind = QuadRect};
        damage_px += (u64)r.area();
      }
      if (plan.composites.len) memcpy(q + composites, plan.composites.data, plan.composites.len * sizeof(Quad));
      memcpy(clip_buf[slot].contents, dl.clips.data, dl.clips.len * sizeof(Clip));
      if (!dl.gradients.empty()) memcpy(grad_buf[slot].contents, dl.gradients.data, dl.gradients.len * sizeof(Gradient));

      id<MTLCommandBuffer> cb = [queue commandBuffer];
      move_pixels(cb, dl.move, t0);
      bound.clear();
      bound.push({kNoLayer, size, {0, 0}});
      id<MTLRenderCommandEncoder> enc = begin_pass(cb, bound.last(), false, slot);
      // Scissor rects in the current target's pixels.
      auto scissor = [&](const RectI& r) {
        V2i o = bound.last().origin;
        MTLScissorRect s = {(NSUInteger)(r.x0 - o.x), (NSUInteger)(r.y0 - o.y), (NSUInteger)r.w(), (NSUInteger)r.h()};
        [enc setScissorRect:s];
      };
      [enc setRenderPipelineState:replace_pso];
      [enc setVertexTexture:dummy[0] atIndex:0];
      [enc setVertexTexture:dummy[1] atIndex:1];
      for (u32 i = 0; i < n; i++) {
        scissor(rects[i]);
        [enc drawPrimitives:MTLPrimitiveTypeTriangleStrip vertexStart:0 vertexCount:4 instanceCount:1
               baseInstance:clears + i];
      }
      // Batch outer, region rect inner: the rects are disjoint, so every pixel still sees the
      // quads in list order. Each layer is a render pass of its own.
      batch_needs(dl, &clip_flags, &needs);
      u32 bound_pso = ~0u;
      u32 batches = 0, draws = 0;
      for (u32 i_step = 0; i_step < plan.steps.len; ++i_step) {
        const DrawStep& step = plan.steps[i_step];
        const RegionSet& set = plan.sets[step.set];
        if (step.kind == StepBatches) {
          for (u32 b = step.a; b < step.b; b++) {
            const Batch& batch = dl.batches[b];
            u32 end = b + 1 < dl.batches.len ? dl.batches[b + 1].first : dl.quads.len;
            if (end <= batch.first) continue;
            u32 v = quad_shader(needs[b]);
            if (v != bound_pso) {
              [enc setRenderPipelineState:blend_pso[v]];
              bound_pso = v;
            }
            id<MTLTexture> gray = batch.gray ? tex(batch.gray).tex : dummy[0];
            id<MTLTexture> image = batch.image ? tex(batch.image).tex : dummy[1];
            [enc setVertexTexture:gray atIndex:0];
            [enc setVertexTexture:image atIndex:1];
            [enc setFragmentTexture:gray atIndex:0];
            [enc setFragmentTexture:image atIndex:1];
            for (u32 i = 0; i < set.count; i++) {
              scissor(plan.rects[set.first + i]);
              [enc drawPrimitives:MTLPrimitiveTypeTriangleStrip vertexStart:0 vertexCount:4
                    instanceCount:end - batch.first baseInstance:batch.first];
            }
            batches++;
            draws += set.count;
          }
        } else if (step.kind == StepLayerBegin) {
          u32 li = layers.acquire(*this, set.bounds.w(), set.bounds.h(), t0);
          if (li == kNoLayer) {
            // Omit this group, including nested groups. Keep the enclosing pass open so its
            // earlier draws survive and later siblings still composite into the right target.
            do {
              ++i_step;
            } while (plan.steps[i_step].kind != StepLayerEnd || plan.steps[i_step].a != step.a);
            continue;
          }
          [enc endEncoding];
          bound.push({li, {layers[li].w, layers[li].h}, {set.bounds.x0, set.bounds.y0}});
          enc = begin_pass(cb, bound.last(), true, slot);  // the whole target starts transparent
          bound_pso = ~0u;
        } else {
          // The layer over the enclosing target: its texels at whole pixels (exact), times the opacity.
          [enc endEncoding];
          u32 li = bound.last().layer;
          bound.pop();
          enc = begin_pass(cb, bound.last(), false, slot);
          [enc setRenderPipelineState:blend_pso[0]];
          bound_pso = 0;
          [enc setVertexTexture:dummy[0] atIndex:0];
          [enc setVertexTexture:layers[li].tex atIndex:1];
          [enc setFragmentTexture:dummy[0] atIndex:0];
          [enc setFragmentTexture:layers[li].tex atIndex:1];
          for (u32 i = 0; i < set.count; i++) {
            scissor(plan.rects[set.first + i]);
            [enc drawPrimitives:MTLPrimitiveTypeTriangleStrip vertexStart:0 vertexCount:4 instanceCount:1
                   baseInstance:composites + step.b];
          }
          draws += set.count;
          layers.release(li);
        }
      }
      [enc endEncoding];

      id<CAMetalDrawable> drawable = nil;
      if (layer) {
        drawable = [layer nextDrawable];  // waits for a free drawable (vsync paces this)
        if (drawable) {
          id<MTLBlitCommandEncoder> blit = [cb blitCommandEncoder];
          [blit copyFromTexture:canvas sourceSlice:0 sourceLevel:0 sourceOrigin:MTLOriginMake(0, 0, 0)
                     sourceSize:MTLSizeMake((NSUInteger)size.x, (NSUInteger)size.y, 1) toTexture:drawable.texture
               destinationSlice:0 destinationLevel:0 destinationOrigin:MTLOriginMake(0, 0, 0)];
          [blit endEncoding];
        }
      }
      dispatch_semaphore_t sem = in_flight;
      u64* gpu_ns = &gpu_ns_bits;
      [cb addCompletedHandler:^(id<MTLCommandBuffer> done) {
        CFTimeInterval t = done.GPUEndTime - done.GPUStartTime;
        if (t > 0) __atomic_store_n(gpu_ns, (u64)(t * 1e9), __ATOMIC_RELAXED);
        dispatch_semaphore_signal(sem);
      }];
      if (drawable && !layer_attached) {
        // First frame: present inside a transaction that also inserts the layer.
        layer.presentsWithTransaction = YES;
        [cb commit];
        [cb waitUntilScheduled];
        [CATransaction begin];
        [CATransaction setDisableActions:YES];
        [drawable present];
        [(__bridge CALayer*)native->layer addSublayer:layer];
        [CATransaction commit];
        layer.presentsWithTransaction = NO;
        layer_attached = true;
      } else {
        if (drawable) [cb presentDrawable:drawable];
        [cb commit];
      }
      last_cb = cb;
      st.cpu_ms = ms_since(t0);
      st.swap_ms = wait_ms;
      st.quads = dl.quads.len;
      st.batches = batches;
      st.draw_calls = draws + n;
      st.damage_rects = n;
      st.damage_px = damage_px;
      st.layers = layers.count();
    }
  }

  // Premultiplied RGBA8, rows top-down: the canvas through a shared buffer (it is private).
  bool read_pixels(RectI r, u8* rgba) override {
    if (!canvas || r.empty() || size.x > canvas_size.x || size.y > canvas_size.y || r.x0 < 0 || r.y0 < 0 || r.x1 > size.x ||
        r.y1 > size.y)
      return false;
    usize row = (usize)r.w() * 4;
    id<MTLBuffer> buf = [mtl newBufferWithLength:row * (usize)r.h() options:MTLResourceStorageModeShared];
    id<MTLCommandBuffer> cb = [queue commandBuffer];
    id<MTLBlitCommandEncoder> blit = [cb blitCommandEncoder];
    [blit copyFromTexture:canvas sourceSlice:0 sourceLevel:0 sourceOrigin:MTLOriginMake((NSUInteger)r.x0, (NSUInteger)r.y0, 0)
               sourceSize:MTLSizeMake((NSUInteger)r.w(), (NSUInteger)r.h(), 1) toBuffer:buf destinationOffset:0
      destinationBytesPerRow:row destinationBytesPerImage:row * (usize)r.h()];
    [blit endEncoding];
    [cb commit];
    [cb waitUntilCompleted];
    const u8* src = (const u8*)buf.contents;
    for (usize i = 0; i < row * (usize)r.h(); i += 4) {  // BGRA to RGBA
      rgba[i + 0] = src[i + 2];
      rgba[i + 1] = src[i + 1];
      rgba[i + 2] = src[i + 0];
      rgba[i + 3] = src[i + 3];
    }
    return true;
  }

  void finish() override {
    if (last_cb) [last_cb waitUntilCompleted];
  }
};

}  // namespace

Backend* create_metal_backend(void* native_window, String* err) {
  MetalBackend* b = heap_new<MetalBackend>();
  if (!b->init((const MacNative*)native_window, err)) {
    heap_delete(b);
    return nullptr;
  }
  return b;
}

}  // namespace iw::gpu
