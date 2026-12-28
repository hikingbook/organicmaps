// TrackDirectionOverlay.hpp
// Organic Maps
//
// Created by Codex on 2026/12/28.
// Copyright © 2026 Zheng-Xiang Ke. All rights reserved.

#pragma once

#include "drape/batcher.hpp"
#include "drape/framebuffer.hpp"
#include "drape/utils/projection.hpp"
#include "drape/utils/vertex_decl.hpp"

#include "drape_frontend/batcher_bucket.hpp"
#include "drape_frontend/path_symbol_shape.hpp"
#include "drape_frontend/screen_operations.hpp"
#include "geometry/mercator.hpp"
#include "shaders/program_manager.hpp"

#include <algorithm>
#include <cmath>
#include <memory>
#include <mutex>
#include <optional>

namespace android
{
class TrackDirectionOverlay
{
public:
  struct Arrow
  {
    m2::PointD m_position;
    m2::PointD m_forwardPoint;
    bool operator==(Arrow const &) const = default;
  };

  struct Image
  {
    uint32_t m_width;
    std::vector<uint8_t> m_rgba;
  };

  bool SetArrows(std::vector<Arrow> arrows, float size, std::vector<m2::PointD> markers,
                 float markerDistance, float arrowDistance)
  {
    std::lock_guard lock(m_mutex);
    if (arrows.empty())
    {
      if (!m_pending)
        return false;
      m_pending.reset();
    }
    else
    {
      std::sort(markers.begin(), markers.end(), [](auto const & a, auto const & b) { return a.x < b.x; });
      bool const sameArrows = m_pending && *m_pending->m_arrows == arrows;
      if (sameArrows && m_pending->m_size == size && m_pending->m_markers == markers &&
          m_pending->m_markerDistance == markerDistance && m_pending->m_arrowDistance == arrowDistance)
        return false;
      auto geometry = sameArrows ? m_pending->m_arrows : std::make_shared<std::vector<Arrow> const>(std::move(arrows));
      m_pending = std::make_shared<Layout>(Layout{std::move(geometry), size, std::move(markers),
                                                  markerDistance, arrowDistance});
    }
    return true;
  }

  void SetImage(Image image)
  {
    std::lock_guard lock(m_mutex);
    m_image = std::make_shared<Image>(std::move(image));
  }

  void Render(ref_ptr<dp::GraphicsContext> context, ref_ptr<gpu::ProgramManager> programs, ScreenBase const * screen)
  {
    if (!screen)
    {
      m_buffer.reset();
      m_state.SetColorTexture(nullptr);
      m_texture.reset();
      m_drawn.reset();
      m_drawnImage.reset();
      m_viewport.reset();
      m_bufferViewport.reset();
      return;
    }

    std::shared_ptr<Layout const> layout;
    std::shared_ptr<Image> image;
    {
      std::lock_guard lock(m_mutex);
      layout = m_pending;
      image = m_image;
    }
    if (!layout || !image || screen->PixelRectIn3d().SizeX() <= 0 || screen->PixelRectIn3d().SizeY() <= 0)
      return;

    if (image != m_drawnImage)
    {
      dp::Texture::Params params;
      params.m_width = params.m_height = image->m_width;
      params.m_format = dp::TextureFormat::RGBA8;
      params.m_allocator = dp::GetDefaultAllocator(context);
      m_state.SetColorTexture(nullptr);
      m_texture = make_unique_dp<dp::FramebufferTexture>();
      m_texture->Create(context, params, make_ref(image->m_rgba.data()));
      m_state.SetColorTexture(make_ref(m_texture));
      m_state.SetDepthTestEnabled(false);
      m_drawnImage = image;
    }

    auto program = programs->GetProgram(gpu::Program::PathSymbol);
    program->Bind();
    auto const & rect = screen->PixelRectIn3d();
    if (!m_viewport || m_viewport->PixelRectIn3d() != rect)
    {
      auto const projection = dp::MakeProjection(context->GetApiVersion(), 0, rect.SizeX(), rect.SizeY(), 0);
      m_params.m_projection = glsl::make_mat4(projection.data());
      m_params.m_pivotTransform = glsl::mat4(1.0f);
    }

    bool const viewportChanged = !m_viewport || *m_viewport != *screen ||
                                 m_viewport->PixelRectIn3d() != rect ||
                                 m_viewport->isPerspective() != screen->isPerspective() ||
                                 (screen->isPerspective() && m_viewport->Pto3dMatrix() != screen->Pto3dMatrix());
    if (layout != m_drawn || viewportChanged)
    {
      SelectVisibleArrows(*layout, *screen);
      bool const sameGeometry = m_drawn && layout->m_size == m_drawn->m_size && layout->m_arrows == m_drawn->m_arrows;
      bool const sameBuffer = sameGeometry && m_visibleArrows == m_bufferArrows;
      // A flat camera can reuse the buffer while the same arrows pass collision checks.
      if (viewportChanged && sameBuffer && m_bufferViewport && !m_bufferViewport->isPerspective() &&
          !screen->isPerspective() && m_bufferViewport->ClipRect().IsIntersect(screen->ClipRect()))
      {
        auto const & previous = *m_bufferViewport;
        auto const width = previous.PixelRectIn3d().SizeX();
        auto const height = previous.PixelRectIn3d().SizeY();
        auto const origin = screen->GtoP(previous.PtoG({0, 0}));
        auto const x = (screen->GtoP(previous.PtoG({width, 0})) - origin) / width;
        auto const y = (screen->GtoP(previous.PtoG({0, height})) - origin) / height;
        m_params.m_modelView = glsl::mat4(
            x.x * df::kShapeCoordScalar, -y.x * df::kShapeCoordScalar, 0, origin.x,
            x.y * df::kShapeCoordScalar, -y.y * df::kShapeCoordScalar, 0, origin.y,
            0, 0, 1, 0, 0, 0, 0, 1);
      }
      else if (!sameBuffer || viewportChanged)
      {
        UpdateBuffer(context, program, *layout, *screen);
        m_params.m_modelView = glsl::mat4(1.0f);
        m_params.m_modelView[0][0] = df::kShapeCoordScalar;
        m_params.m_modelView[1][1] = -df::kShapeCoordScalar;
        m_bufferViewport = *screen;
        m_bufferArrows = m_visibleArrows;
      }
      m_drawn = layout;
      m_viewport = *screen;
    }
    if (!m_range.IsValid())
      return;
    dp::ApplyState(context, program, m_state);
    programs->GetParamsSetter()->Apply(context, program, m_params);
    m_buffer->RenderRange(context, false /* drawAsLine */, m_range);
  }

private:
  struct Layout
  {
    std::shared_ptr<std::vector<Arrow> const> m_arrows;
    float m_size;
    std::vector<m2::PointD> m_markers;
    double m_markerDistance;
    double m_arrowDistance;
  };

  void SelectVisibleArrows(Layout const & layout, ScreenBase const & screen)
  {
    m_visibleArrows.clear();
    m_visibleCenters.clear();
    auto bounds = screen.PixelRectIn3d();
    bounds.Inflate(layout.m_size, layout.m_size);
    double const spacingSquared = layout.m_arrowDistance * layout.m_arrowDistance;
    int constexpr kMaxCellsPerAxis = 128;
    double const cellSize =
        std::max({1.0, layout.m_arrowDistance, std::max(bounds.SizeX(), bounds.SizeY()) / kMaxCellsPerAxis});
    // Pad each side with an empty cell so every lookup can visit the same 3x3 neighborhood.
    int const columns = static_cast<int>(bounds.SizeX() / cellSize) + 3;
    int const rows = static_cast<int>(bounds.SizeY() / cellSize) + 3;
    if (spacingSquared > 0)
    {
      m_collisionCells.assign(columns * rows, 0);
      m_nextInCollisionCell.clear();
    }

    auto const tryAddToCollisionGrid = [&](m2::PointD const & center)
    {
      int const column = static_cast<int>((center.x - bounds.minX()) / cellSize) + 1;
      int const row = static_cast<int>((center.y - bounds.minY()) / cellSize) + 1;
      for (int y = row - 1; y <= row + 1; ++y)
      {
        for (int x = column - 1; x <= column + 1; ++x)
        {
          // Zero marks the end of a list of one-based center indices.
          for (size_t entry = m_collisionCells[y * columns + x]; entry != 0;
               entry = m_nextInCollisionCell[entry - 1])
            if (m_visibleCenters[entry - 1].SquaredLength(center) < spacingSquared)
              return false;
        }
      }

      auto & cell = m_collisionCells[row * columns + column];
      m_nextInCollisionCell.push_back(cell);
      cell = m_visibleCenters.size() + 1;
      return true;
    };

    auto const & arrows = *layout.m_arrows;
    for (size_t i = 0; i < arrows.size(); ++i)
    {
      auto const pixel = df::GtoPWrap(arrows[i].m_position, screen);
      if (screen.IsReverseProjection3d(pixel))
        continue;
      auto const center = screen.PtoP3d(pixel);
      if (!std::isfinite(center.x) || !std::isfinite(center.y) || !bounds.IsPointInside(center))
        continue;

      // Compose markers stay at their submitted screen positions until its next layout pass.
      auto const left = center.x - layout.m_markerDistance;
      auto const right = center.x + layout.m_markerDistance;
      auto marker = std::upper_bound(layout.m_markers.begin(), layout.m_markers.end(), left,
                                     [](double x, auto const & p) { return x < p.x; });
      for (; marker != layout.m_markers.end() && marker->x < right; ++marker)
        if (std::abs(marker->y - center.y) < layout.m_markerDistance)
          break;

      if (marker != layout.m_markers.end() && marker->x < right)
        continue;
      if (spacingSquared > 0 && !tryAddToCollisionGrid(center))
        continue;

      m_visibleArrows.push_back(i);
      m_visibleCenters.push_back(center);
    }
  }

  void UpdateBuffer(ref_ptr<dp::GraphicsContext> context, ref_ptr<dp::GpuProgram> program, Layout const & layout,
                    ScreenBase const & screen)
  {
    // Project the last accepted layout with the live render camera.
    auto & placements = m_placements;
    placements.clear();
    placements.reserve(m_visibleArrows.size());
    for (size_t i = 0; i < m_visibleArrows.size(); ++i)
    {
      auto const & arrow = (*layout.m_arrows)[m_visibleArrows[i]];
      auto const & position = m_visibleCenters[i];
      auto const world = df::AdjustPointForViewport(arrow.m_position, screen);
      m2::PointD const forwardWorld(mercator::NearestWrapX(arrow.m_forwardPoint.x, world.x), arrow.m_forwardPoint.y);
      auto const forward = screen.PtoP3d(screen.GtoP(forwardWorld)) - position;
      auto const length = forward.Length();
      if (length > 0 && std::isfinite(length))
        placements.push_back({position, forward / length});
    }

    auto const count = static_cast<uint32_t>(placements.size());
    m_range = {0, count * dp::Batcher::IndexPerQuad};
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

    auto & vertices = m_vertices;
    auto & buffer = m_buffer;
    df::PathSymbolShape::BuildScreenVertices(placements, layout.m_size, vertices);
    if (buffer && buffer->GetIndexCount() >= m_range.m_idxCount)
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
    batcher.InsertListOfStrip(context, m_state, make_ref(&provider), dp::Batcher::VertexPerQuad);
  }

  std::mutex m_mutex;
  std::shared_ptr<Layout const> m_pending;
  std::shared_ptr<Image> m_image;

  // Only the Drape thread accesses the drawing resources.
  std::shared_ptr<Layout const> m_drawn;
  std::shared_ptr<Image const> m_drawnImage;
  std::optional<ScreenBase> m_viewport;
  std::optional<ScreenBase> m_bufferViewport;
  std::vector<size_t> m_visibleArrows;
  std::vector<size_t> m_bufferArrows;
  std::vector<m2::PointD> m_visibleCenters;
  std::vector<size_t> m_collisionCells;
  std::vector<size_t> m_nextInCollisionCell;
  std::vector<df::PathSymbolShape::Placement> m_placements;
  std::vector<gpu::SolidTexturingVertex> m_vertices;
  drape_ptr<dp::FramebufferTexture> m_texture;
  drape_ptr<dp::VertexArrayBuffer> m_buffer;
  dp::RenderState m_state = df::CreateRenderState(gpu::Program::PathSymbol, df::DepthLayer::GuiLayer);
  dp::IndicesRange m_range;
  gpu::MapProgramParams m_params;
};
}  // namespace android
