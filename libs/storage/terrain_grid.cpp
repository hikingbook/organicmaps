#include "storage/terrain_grid.hpp"

#include "base/exception.hpp"
#include "base/stl_helpers.hpp"

#include <glaze/json.hpp>

#include <algorithm>

namespace storage
{
namespace twm_grid_json
{
// The grid uses countries.json-style "s" size and truncated-BLAKE3 "h" hash per block,
// the extents in whole degrees, the per-block
// version "v" (the top-level index version when omitted) and the region coverage.
struct Block
{
  std::string id;
  int sx = 0;
  int sy = 0;
  uint64_t s = 0;
  std::string h;
  int64_t v = 0;
};
struct Layer
{
  int64_t v = -1;
  std::vector<Block> blocks;
  std::map<std::string, std::vector<std::string>> mwms;
};
struct Grid
{
  int64_t v = -1;
  std::vector<Block> blocks;
  std::map<std::string, std::vector<std::string>> mwms;
  std::optional<Layer> hikingbook_pro;
};
}  // namespace twm_grid_json

void TerrainGrid::Parse(std::string const & jsonBuffer)
{
  twm_grid_json::Grid grid;
  glz::opts constexpr opts{.error_on_unknown_keys = false, .error_on_missing_keys = false};
  if (auto const error = glz::read<opts>(grid, jsonBuffer); error)
    MYTHROW(RootException, ("Can't parse the terrain grid:", glz::format_error(error, jsonBuffer)));

  if (grid.v <= 0)
    MYTHROW(RootException, ("Invalid terrain grid version", grid.v));

  ASSERT(IsEmpty(), ());
  auto const addLayer = [&](auto const & layer, bool pro, auto & coverage)
  {
    if (layer.v <= 0)
      MYTHROW(RootException, ("Invalid terrain layer version", layer.v));

    for (auto const & json : layer.blocks)
    {
      terrain::GridBlock gridBlock;
      gridBlock.m_width = json.sx;
      gridBlock.m_height = json.sy;
      if (!terrain::ParseBlockName(json.id, gridBlock.m_bottom, gridBlock.m_left) || !terrain::IsValidBlock(gridBlock) ||
          json.s == 0 || json.h.empty() || json.v < 0)
        MYTHROW(RootException, ("Invalid terrain grid block", json.id));
      auto id = pro ? std::string(terrain::kProTerrainPrefix) + json.id : json.id;
      m_blocks.push_back({std::move(id), gridBlock.GetRectMercator(), json.s, json.h, json.v > 0 ? json.v : layer.v});
    }

    // The Pro prefix sorts after the canonical N/S block ids, so existing Basic indices stay valid.
    std::sort(m_blocks.begin(), m_blocks.end(), [](Block const & l, Block const & r) { return l.m_id < r.m_id; });
    auto const duplicate = std::adjacent_find(m_blocks.begin(), m_blocks.end(),
                                              [](Block const & l, Block const & r) { return l.m_id == r.m_id; });
    if (duplicate != m_blocks.end())
      MYTHROW(RootException, ("Duplicate terrain grid block", duplicate->m_id));

    if (layer.mwms.empty() && !layer.blocks.empty())
      MYTHROW(RootException, ("No region coverage in the terrain grid"));
    for (auto const & [region, ids] : layer.mwms)
    {
      if (ids.empty())
        MYTHROW(RootException, ("Empty coverage of", region));
      auto & regionBlocks = coverage[region];
      if (pro)
        if (auto const * basic = FindCoverage(region))
          regionBlocks = *basic;
      for (auto const & id : ids)
      {
        auto const index = FindIndex(pro ? std::string(terrain::kProTerrainPrefix) + id : id);
        if (!index || terrain::IsProTerrain(m_blocks[*index].m_id) != pro)
          MYTHROW(RootException, ("Unknown block", id, "in the coverage of", region));
        regionBlocks.push_back(*index);
      }
      base::SortUnique(regionBlocks);
    }
  };

  addLayer(grid, false, m_coverage);
  if (grid.hikingbook_pro)
  {
    addLayer(*grid.hikingbook_pro, true, m_proCoverage);
    m_proVersion = grid.hikingbook_pro->v;
  }
  m_version = grid.v;
}

std::optional<uint32_t> TerrainGrid::FindIndex(terrain::TerrainId const & id) const
{
  auto const it = std::lower_bound(m_blocks.begin(), m_blocks.end(), id,
                                   [](Block const & block, terrain::TerrainId const & id) { return block.m_id < id; });
  if (it == m_blocks.end() || it->m_id != id)
    return {};
  return static_cast<uint32_t>(it - m_blocks.begin());
}

CountriesSet TerrainGrid::GetRegions(uint32_t index) const
{
  CountriesSet regions;
  for (auto const & [region, coverage] : m_coverage)
    if (std::binary_search(coverage.begin(), coverage.end(), index))
      regions.insert(region);
  for (auto const & [region, coverage] : m_proCoverage)
    if (std::binary_search(coverage.begin(), coverage.end(), index))
      regions.insert(region);
  return regions;
}

TerrainGrid::Coverage const * TerrainGrid::FindCoverage(CountryId const & region, bool includePro) const
{
  if (includePro)
    if (auto const it = m_proCoverage.find(region); it != m_proCoverage.end())
      return &it->second;
  auto const it = m_coverage.find(region);
  return it == m_coverage.end() ? nullptr : &it->second;
}
}  // namespace storage
