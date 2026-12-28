#import "EAGLView.h"
#import "MWMMapWidgets.h"
#import "Hikingbook-Swift-Header.h"
#import "iosOGLContextFactory.h"

#include "base/assert.hpp"
#include "base/logging.hpp"

#include "drape/batcher.hpp"
#include "drape/drape_global.hpp"
#include "drape/framebuffer.hpp"
#include "drape/pointers.hpp"
#include "drape/utils/projection.hpp"
#include "drape/utils/vertex_decl.hpp"
#include "drape/vertex_array_buffer.hpp"
#include "drape_frontend/batcher_bucket.hpp"
#include "drape_frontend/drape_engine.hpp"
#include "drape_frontend/path_symbol_shape.hpp"
#include "drape_frontend/screen_operations.hpp"
#include "drape_frontend/visual_params.hpp"
#include "geometry/mercator.hpp"
#include "shaders/program_manager.hpp"

#include <CoreApi/Framework.h>

#include <optional>
#include <mutex>

#ifdef OMIM_METAL_AVAILABLE
#import <MetalKit/MetalKit.h>
#import "MetalContextFactory.h"
#endif

namespace dp
{
class GraphicsContextFactory;
}

namespace
{
using Placement = df::PathSymbolShape::Placement;

struct TrackArrow
{
  m2::PointD m_position;
  m2::PointD m_forwardPoint;

  bool operator==(TrackArrow const &) const = default;
};

struct DirectionLayout
{
  std::vector<TrackArrow> m_arrows;
  UIImage * m_image;
  double m_contentScale;
};

bool SameViewport(ScreenBase const & lhs, ScreenBase const & rhs)
{
  return lhs == rhs && lhs.PixelRectIn3d() == rhs.PixelRectIn3d() && lhs.isPerspective() == rhs.isPerspective() &&
         (!lhs.isPerspective() || lhs.Pto3dMatrix() == rhs.Pto3dMatrix());
}

struct TrackDirections
{
  std::mutex m_mutex;
  std::shared_ptr<DirectionLayout const> m_pending;

  // Only the Drape thread touches these resources.
  std::shared_ptr<DirectionLayout const> m_drawn;
  std::optional<ScreenBase> m_drawnViewport;
  std::vector<Placement> m_placements;
  drape_ptr<dp::FramebufferTexture> m_texture;
  drape_ptr<dp::VertexArrayBuffer> m_buffer;
  std::vector<gpu::SolidTexturingVertex> m_vertices;
  dp::RenderState m_state = df::CreateRenderState(gpu::Program::PathSymbol, df::DepthLayer::GuiLayer);
  dp::IndicesRange m_range;
  gpu::MapProgramParams m_params;
};

void UpdateArrowBuffer(ref_ptr<dp::GraphicsContext> context, ref_ptr<dp::GpuProgram> program,
                       DirectionLayout const & layout, ScreenBase const & screen, TrackDirections & directions)
{
  // UIKit resolves placement and collisions asynchronously. Keep those arrows attached to the track
  // by projecting them with the current render camera between layout updates.
  auto & placements = directions.m_placements;
  placements.clear();
  placements.reserve(layout.m_arrows.size());
  auto bounds = screen.PixelRectIn3d();
  auto const margin = layout.m_image.size.width * layout.m_contentScale;
  bounds.Inflate(margin, margin);
  for (auto const & arrow : layout.m_arrows)
  {
    auto const world = df::AdjustPointForViewport(arrow.m_position, screen);
    auto const center = screen.GtoP(world);
    if (screen.IsReverseProjection3d(center))
      continue;
    auto const position = screen.PtoP3d(center);
    if (!bounds.IsPointInside(position))
      continue;

    m2::PointD const forwardWorld(mercator::NearestWrapX(arrow.m_forwardPoint.x, world.x), arrow.m_forwardPoint.y);
    auto const forward = screen.PtoP3d(screen.GtoP(forwardWorld)) - position;
    auto const length = forward.Length();
    if (length > 0 && std::isfinite(length))
      placements.push_back({position / layout.m_contentScale, forward / length});
  }

  auto const count = static_cast<uint32_t>(placements.size());
  directions.m_range = {0, count * dp::Batcher::IndexPerQuad};
  if (placements.empty())
    return;

  static auto const binding = []
  {
    auto const & source = gpu::SolidTexturingVertex::GetBindingInfo();
    dp::BindingInfo dynamic(source.GetCount(), 1 /* dynamic stream */);
    for (uint8_t i = 0; i < source.GetCount(); ++i)
      dynamic.GetBindingDecl(i) = source.GetBindingDecl(i);
    return dynamic;
  }();

  auto & vertices = directions.m_vertices;
  auto & buffer = directions.m_buffer;
  df::PathSymbolShape::BuildScreenVertices(placements, layout.m_image.size.width, vertices);
  if (buffer && buffer->GetIndexCount() >= directions.m_range.m_idxCount)
  {
    dp::AttributeBufferMutator mutator;
    mutator.AddMutation(binding, {0, static_cast<uint32_t>(vertices.size())}, make_ref(vertices.data()));
    buffer->ApplyMutation(context, nullptr, make_ref(&mutator));
    return;
  }

  // Allocate spare quads for arrows entering the viewport. Draw only the active range.
  uint32_t const capacity = (count + 15) / 16 * 16;
  auto const padding = vertices.back();
  vertices.resize(capacity * dp::Batcher::VertexPerQuad, padding);
  dp::Batcher batcher(capacity * dp::Batcher::IndexPerQuad, capacity * dp::Batcher::VertexPerQuad);
  batcher.SetBatcherHash(static_cast<uint64_t>(df::BatcherBucket::Default));
  dp::SessionGuard guard(context, batcher, [&](dp::RenderState const &, drape_ptr<dp::RenderBucket> && bucket)
  {
    buffer = bucket->MoveBuffer();
    buffer->Build(context, program);
  });
  dp::AttributeProvider provider(1, static_cast<uint32_t>(vertices.size()));
  provider.InitStream(0, binding, make_ref(vertices.data()));
  batcher.InsertListOfStrip(context, directions.m_state, make_ref(&provider), dp::Batcher::VertexPerQuad);
}

drape_ptr<dp::FramebufferTexture> MakeArrowTexture(ref_ptr<dp::GraphicsContext> context, CGImageRef image)
{
  if (!image)
    return nullptr;
  dp::Texture::Params params;
  params.m_width = static_cast<uint32_t>(CGImageGetWidth(image));
  params.m_height = static_cast<uint32_t>(CGImageGetHeight(image));
  params.m_format = dp::TextureFormat::RGBA8;
  params.m_allocator = dp::GetDefaultAllocator(context);

  std::vector<uint8_t> pixels(params.m_width * params.m_height * 4);
  auto colorSpace = CGColorSpaceCreateDeviceRGB();
  CGBitmapInfo const flags = static_cast<CGBitmapInfo>(kCGImageAlphaPremultipliedLast) | kCGBitmapByteOrder32Big;
  auto bitmap = CGBitmapContextCreate(pixels.data(), params.m_width, params.m_height, 8, params.m_width * 4,
                                      colorSpace, flags);
  CGColorSpaceRelease(colorSpace);
  if (!bitmap)
    return nullptr;
  CGContextDrawImage(bitmap, CGRectMake(0, 0, params.m_width, params.m_height), image);
  CGContextRelease(bitmap);

  // Drape blends with source alpha, whereas Core Graphics stores premultiplied RGB.
  for (size_t i = 0; i < pixels.size(); i += 4)
  {
    auto const alpha = pixels[i + 3];
    if (alpha != 0 && alpha != 255)
      for (size_t c = i; c < i + 3; ++c)
        pixels[c] = static_cast<uint8_t>((pixels[c] * 255 + alpha / 2) / alpha);
  }
  auto texture = make_unique_dp<dp::FramebufferTexture>();
  texture->Create(context, params, make_ref(pixels.data()));
  return texture;
}

}  // namespace

@interface EAGLView ()
{
  dp::ApiVersion m_apiVersion;
  drape_ptr<dp::GraphicsContextFactory> m_factory;
  // Do not call onSize from layoutSubViews when real size wasn't changed.
  // It's possible when we add/remove subviews (bookmark balloons) and it hangs the map without this check
  CGRect m_lastViewSize;
  bool m_presentAvailable;
  std::shared_ptr<TrackDirections> m_trackDirections;
}
@property(nonatomic, readwrite) BOOL graphicContextInitialized;
@end

@implementation EAGLView

+ (dp::ApiVersion)getSupportedApiVersion
{
  static dp::ApiVersion apiVersion = dp::ApiVersion::Invalid;
  if (apiVersion != dp::ApiVersion::Invalid)
    return apiVersion;

#ifdef OMIM_METAL_AVAILABLE
  if (GetFramework().LoadPreferredGraphicsAPI() == dp::ApiVersion::Metal)
  {
    id<MTLDevice> tempDevice = MTLCreateSystemDefaultDevice();
    if (tempDevice)
      apiVersion = dp::ApiVersion::Metal;
  }
#endif

  if (apiVersion == dp::ApiVersion::Invalid)
  {
    EAGLContext * tempContext = [[EAGLContext alloc] initWithAPI:kEAGLRenderingAPIOpenGLES3];
    if (tempContext != nil)
      apiVersion = dp::ApiVersion::OpenGLES3;
    else
      CHECK(false, ("OpenGL ES3 is not supported"));
  }

  return apiVersion;
}

// You must implement this method
+ (Class)layerClass
{
#ifdef OMIM_METAL_AVAILABLE
  auto const apiVersion = [EAGLView getSupportedApiVersion];
  return apiVersion == dp::ApiVersion::Metal ? [CAMetalLayer class] : [CAEAGLLayer class];
#else
  return [CAEAGLLayer class];
#endif
}

// The GL view is stored in the nib file. When it's unarchived it's sent -initWithCoder:
- (id)initWithCoder:(NSCoder *)coder
{
  NSLog(@"EAGLView initWithCoder Started");
  self = [super initWithCoder:coder];
  if (self)
    [self initialize];

  NSLog(@"EAGLView initWithCoder Ended");
  return self;
}

- (void)initialize
{
  m_presentAvailable = false;
  m_lastViewSize = CGRectZero;
  m_apiVersion = [EAGLView getSupportedApiVersion];

  // Correct retina display support in renderbuffer.
  self.contentScaleFactor = [[UIScreen mainScreen] nativeScale];

  if (m_apiVersion == dp::ApiVersion::Metal)
  {
#ifdef OMIM_METAL_AVAILABLE
    CAMetalLayer * layer = (CAMetalLayer *)self.layer;
    layer.device = MTLCreateSystemDefaultDevice();
    NSAssert(layer.device != NULL, @"Metal is not supported on this device");
    layer.opaque = YES;
#endif
  }
  else
  {
    CAEAGLLayer * layer = (CAEAGLLayer *)self.layer;
    layer.opaque = YES;
    layer.drawableProperties =
        @{kEAGLDrawablePropertyRetainedBacking: @NO, kEAGLDrawablePropertyColorFormat: kEAGLColorFormatRGBA8};
  }
  auto & f = GetFramework();
  f.SetGraphicsContextInitializationHandler([self]()
  {
    self.graphicContextInitialized = YES;
    void (^handler)(void) = self.graphicContextDidInitializeHandler;
    self.graphicContextDidInitializeHandler = nil;
    if (handler)
      handler();
  });
}

- (void)createDrapeEngine
{
  CGSize const objcSize = [self pixelSize];
  m2::PointU const s = m2::PointU(static_cast<uint32_t>(objcSize.width), static_cast<uint32_t>(objcSize.height));

  if (m_apiVersion == dp::ApiVersion::Metal)
  {
#ifdef OMIM_METAL_AVAILABLE
    m_factory = make_unique_dp<MetalContextFactory>((CAMetalLayer *)self.layer, s);
#endif
  }
  else
  {
    m_factory = make_unique_dp<dp::ThreadSafeFactory>(
        new iosOGLContextFactory((CAEAGLLayer *)self.layer, m_apiVersion, m_presentAvailable));
  }
  [self createDrapeEngineWithWidth:s.x height:s.y];
}

- (void)createDrapeEngineWithWidth:(int)width height:(int)height
{
  LOG(LINFO, ("CreateDrapeEngine Started", width, height, m_apiVersion));
  CHECK(m_factory != nullptr, ());

  Framework::DrapeCreationParams p;
  p.m_apiVersion = m_apiVersion;
  p.m_surfaceWidth = width;
  p.m_surfaceHeight = height;
  p.m_visualScale = df::CSF2VS(self.contentScaleFactor);
  p.m_hints.m_isFirstLaunch = [FirstSession isFirstSession];
  // Custom-scheme and universal links alike: the pending link sets the viewport, so Drape must not
  // start following the current position.
  p.m_hints.m_isLaunchByDeepLink = DeepLinkHandler.shared.hasPendingColdLaunchDeepLink;

  m_trackDirections = std::make_shared<TrackDirections>();
  p.m_renderInjectionHandler = [directions = m_trackDirections](auto context, auto, auto programs, ScreenBase const * screen)
  {
    if (!screen)
    {
      directions->m_buffer.reset();
      directions->m_state.SetColorTexture(nullptr);
      directions->m_texture.reset();
      directions->m_drawn.reset();
      directions->m_drawnViewport.reset();
      return;
    }

    std::shared_ptr<DirectionLayout const> layout;
    {
      std::lock_guard lock(directions->m_mutex);
      layout = directions->m_pending;
    }
    if (!layout)
      return;

    auto program = programs->GetProgram(gpu::Program::PathSymbol);
    program->Bind();
    if (layout != directions->m_drawn || !SameViewport(*directions->m_drawnViewport, *screen))
    {
      if (!directions->m_drawn || layout->m_image != directions->m_drawn->m_image)
      {
        auto texture = MakeArrowTexture(context, layout->m_image.CGImage);
        if (!texture)
          return;
        directions->m_state.SetDepthTestEnabled(false);
        directions->m_state.SetColorTexture(make_ref(texture));
        directions->m_texture = std::move(texture);
      }
      UpdateArrowBuffer(context, program, *layout, *screen, *directions);
      auto const & viewport = screen->PixelRectIn3d();
      if (!directions->m_drawnViewport || directions->m_drawnViewport->PixelRectIn3d() != viewport ||
          directions->m_drawn->m_contentScale != layout->m_contentScale)
      {
        auto const projection =
            dp::MakeProjection(context->GetApiVersion(), 0, viewport.SizeX() / layout->m_contentScale,
                               viewport.SizeY() / layout->m_contentScale, 0);
        auto & params = directions->m_params;
        params.m_projection = glsl::make_mat4(projection.data());
        params.m_pivotTransform = glsl::mat4(1.0f);
        params.m_modelView = glsl::mat4(1.0f);
        params.m_modelView[0][0] = df::kShapeCoordScalar;
        params.m_modelView[1][1] = -df::kShapeCoordScalar;
      }
      directions->m_drawn = layout;
      directions->m_drawnViewport = *screen;
    }
    if (!directions->m_range.IsValid())
      return;
    dp::ApplyState(context, program, directions->m_state);
    programs->GetParamsSetter()->Apply(context, program, directions->m_params);
    directions->m_buffer->RenderRange(context, false /* drawAsLine */, directions->m_range);
  };

  [self.widgetsManager setupWidgets:p];
  GetFramework().CreateDrapeEngine(make_ref(m_factory), std::move(p));

  self->_drapeEngineCreated = YES;
  LOG(LINFO, ("CreateDrapeEngine Finished"));
}

- (void)setTrackDirections:(HBTrackSegment const *)segments
                     count:(NSInteger)count
                     image:(UIImage *)image
                    accept:(BOOL (NS_NOESCAPE ^)(CGPoint))accept
{
  if (!m_trackDirections)
    return;

  std::vector<TrackArrow> arrows;
  auto const contentScale = self.contentScaleFactor;
  if (segments && count > 0 && image && contentScale > 0)
  {
    double constexpr kMaxDeviation = 1.0;  // Match the projected track simplification tolerance in points.
    double constexpr kSearchRadius = 24.0;
    // The 20 pt image includes padding. Its chevron spans 20% of the image along the path, plus the outline stroke.
    double const chevronLength = image.size.width * 0.2 + 6.4;
    auto const & framework = GetFramework();
    m2::Spline path;
    std::vector<double> targets;
    double length = 0;
    auto const flush = [&]
    {
      df::PathSymbolShape::PlaceSymbols(path, targets, chevronLength, kMaxDeviation, kSearchRadius,
                                       [&](Placement const & placement)
      {
        if (!accept(CGPointMake(placement.m_position.x, placement.m_position.y)))
          return;
        auto const position = placement.m_position * contentScale;
        auto const ahead = position + placement.m_direction * (image.size.width * contentScale);
        arrows.push_back({framework.P3dtoG(position), framework.P3dtoG(ahead)});
      });
      path.Clear();
      targets.clear();
      length = 0;
    };

    for (NSInteger i = 0; i < count; ++i)
    {
      auto const & segment = segments[i];
      if (!(segment.length > 0 && segment.step > 0))
        continue;
      m2::PointD const start(segment.start.x, segment.start.y);
      m2::PointD const end(segment.end.x, segment.end.y);
      if (!path.IsEmpty() && (segment.startsPath || !path.GetPath().back().EqualDxDy(start, 1e-6)))
        flush();
      if (path.IsEmpty())
        path.AddPoint(start);
      path.AddPoint(end, (end - start) / segment.length, segment.length);
      for (double d = segment.offset; d <= segment.length; d += segment.step)
        targets.push_back(length + d);
      length += segment.length;
    }
    flush();
  }

  {
    std::lock_guard lock(m_trackDirections->m_mutex);
    auto & pending = m_trackDirections->m_pending;
    if (arrows.empty())
    {
      if (!pending)
        return;
      pending.reset();
    }
    else
    {
      if (pending && pending->m_image == image && pending->m_contentScale == contentScale &&
          pending->m_arrows == arrows)
        return;
      pending = std::make_shared<DirectionLayout>(DirectionLayout{std::move(arrows), image, contentScale});
    }
  }
  if (auto engine = GetFramework().GetDrapeEngine())
    engine->RequestFrame();
}

- (CGSize)pixelSize
{
  CGSize const s = self.bounds.size;

  CGFloat const w = s.width * self.contentScaleFactor;
  CGFloat const h = s.height * self.contentScaleFactor;
  return CGSizeMake(w, h);
}

- (void)layoutSubviews
{
  if (!CGRectEqualToRect(m_lastViewSize, self.frame))
  {
    m_lastViewSize = self.frame;
    CGSize const objcSize = [self pixelSize];
    GetFramework().OnSize(static_cast<int>(objcSize.width), static_cast<int>(objcSize.height));
    [self.widgetsManager resize:objcSize];
  }
  [super layoutSubviews];
}

- (void)deallocateNative
{
  GetFramework().PrepareToShutdown();
  m_factory.reset();
}

- (void)setPresentAvailable:(BOOL)available
{
  m_presentAvailable = available;
  if (m_factory != nullptr)
    m_factory->SetPresentAvailable(m_presentAvailable);
}

- (MWMMapWidgets *)widgetsManager
{
  if (!_widgetsManager)
    _widgetsManager = [[MWMMapWidgets alloc] init];
  return _widgetsManager;
}

- (void)updateVisualScaleWithContentScaleFactor:(CGFloat)contentScaleFactor
{
  // Convert and clamp like createDrapeEngine: an external display may report a scale below kMinVisualScale.
  double const vs = df::CSF2VS(contentScaleFactor);
  LOG(LINFO, ("The visual scale is being updated to:", vs));
  GetFramework().UpdateVisualScale(vs);
}

@end
