#pragma once

#include "drape_frontend/map_shape.hpp"
#include "drape_frontend/shape_view_params.hpp"

#include "geometry/spline.hpp"

#include <functional>
#include <span>
#include <vector>

namespace gpu
{
struct SolidTexturingVertex;
}

namespace df
{
class PathSymbolShape : public MapShape
{
public:
  struct Placement
  {
    m2::PointD m_position;
    m2::PointD m_direction;

    bool operator==(Placement const &) const = default;
  };

  // Viewport overlays supply distance-anchored targets and resolve collisions across paths before batching.
  static void PlaceSymbols(m2::Spline const & spline, std::span<double const> targets, double length,
                           double maxDeviation, double searchRadius, std::function<void(Placement const &)> const & emit);
  static void BuildScreenVertices(std::span<Placement const> placements, float size,
                                  std::vector<gpu::SolidTexturingVertex> & vertices);

  PathSymbolShape(m2::SharedSpline const & spline, PathSymbolViewParams const & params);
  void Draw(ref_ptr<dp::GraphicsContext> context, ref_ptr<dp::Batcher> batcher,
            ref_ptr<dp::TextureManager> textures) const override;

private:
  PathSymbolViewParams m_params;
  m2::SharedSpline m_spline;
};
}  // namespace df
