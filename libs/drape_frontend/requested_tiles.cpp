#include "drape_frontend/requested_tiles.hpp"

#include <utility>

namespace df
{
void RequestedTiles::Set(ScreenBase const & screen, bool have3dBuildings, bool forceRequest, bool forceUserMarksRequest,
                         TTilesCollection && tiles)
{
  std::lock_guard<std::mutex> lock(m_mutex);
  m_tiles = std::move(tiles);
  m_screen = screen;
  m_have3dBuildings = have3dBuildings;
  // A newer viewport replaces the tiles but must carry any unconsumed invalidation.
  m_forceRequest |= forceRequest;
  m_forceUserMarksRequest |= forceUserMarksRequest;
}

TTilesCollection RequestedTiles::Take(ScreenBase & screen, bool & have3dBuildings, bool & forceRequest,
                                      bool & forceUserMarksRequest)
{
  std::lock_guard<std::mutex> lock(m_mutex);
  if (m_tiles.empty())
    return {};

  screen = m_screen;
  have3dBuildings = m_have3dBuildings;
  forceRequest = std::exchange(m_forceRequest, false);
  forceUserMarksRequest = std::exchange(m_forceUserMarksRequest, false);
  return std::exchange(m_tiles, {});
}

}  // namespace df
