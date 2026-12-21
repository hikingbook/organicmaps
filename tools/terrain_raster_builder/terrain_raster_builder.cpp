// terrain_raster_builder.cpp
// Organic Maps
// Created by Codex on 2026/12/21.
// Copyright © 2026 Zheng-Xiang Ke. All rights reserved.

#include "terrain/raster_patch.hpp"
#include "terrain/terrain_reader.hpp"

#include "indexer/cell_value_pair.hpp"
#include "indexer/interval_index_builder.hpp"
#include "coding/blake3.hpp"
#include "coding/file_reader.hpp"

#include <algorithm>
#include <bit>
#include <filesystem>
#include <iostream>
#include <limits>
#include <stdexcept>

namespace
{
using terrain::Altitude;
using CellValue = covering::CellValuePair<uint32_t>;
static_assert(std::endian::native == std::endian::little);
constexpr auto kNoData = std::numeric_limits<Altitude>::min();

void WriteAxis(Writer & writer, std::vector<uint32_t> const & axis)
{
  WriteVarUint(writer, axis.front());
  uint32_t previous = axis[1] - axis[0];
  WriteVarUint(writer, previous);
  for (size_t i = 2; i < axis.size(); ++i)
  {
    uint32_t const delta = axis[i] - axis[i - 1];
    WriteVarInt(writer, int64_t{delta} - previous);
    previous = delta;
  }
}

terrain::MeshGrid SliceGrid(terrain::MeshGrid const & grid, m2::RectU const & rect)
{
  return {{grid.m_colX.begin() + rect.minX() - 1, grid.m_colX.begin() + rect.maxX() + 2},
          {grid.m_rowY.begin() + rect.minY() - 1, grid.m_rowY.begin() + rect.maxY() + 2}};
}

bool Build(std::string const & input, std::string const & output, int south, int west, uint32_t density)
{
  uint32_t const size = density + 1;
  std::vector<Altitude> heights(size_t{size} * size);
  FileReader source(input);
  size_t const bytes = heights.size() * sizeof(Altitude);
  if (source.Size() != bytes)
    throw std::runtime_error("Incorrect DEM raster size");
  source.Read(0, heights.data(), bytes);

  terrain::MeshGrid grid;
  for (int i = -1; i <= static_cast<int>(size); ++i)
  {
    auto const point = PointDToPointU(mercator::FromLatLon(south + static_cast<double>(i) / density,
                                                        west + static_cast<double>(i) / density),
                                    terrain::kTerrainCoordBits);
    grid.m_colX.push_back(point.x);
    grid.m_rowY.push_back(point.y);
  }
  terrain::TwmHeader header;
  header.m_version = terrain::kTwmVersion;
  header.m_geometries = {{17, 0}};
  header.m_limitLB = grid.GetPoint({1, 1});
  header.m_limitRT = grid.GetPoint({size, size});
  std::vector<terrain::MeshGrid> edges;
  std::vector<terrain::RasterRecord> records;

  FilesContainerW container(output);
  m2::PointD firstPatchCenter;
  {
    auto section = container.GetWriter(terrain::kRasterDataTag);
    SubWriter payload(*section);
    auto writePatch = [&](auto && self, m2::RectU const & rect, uint32_t ordinal, bool canUseMainGrid) -> void
    {
      uint32_t valid = 0;
      for (auto y = rect.minY(); y <= rect.maxY(); ++y)
      {
        auto const begin = heights.begin() + size_t{y - 1} * size + rect.minX() - 1;
        valid += std::count_if(begin, begin + rect.SizeX() + 1, [](Altitude height) { return height != kNoData; });
      }
      if (valid == 0)
        return;
      if (valid != (rect.SizeX() + 1) * (rect.SizeY() + 1))
      {
        // Subdivide only along NoData boundaries. Small remaining fragments are left blank.
        auto const x0 = rect.minX(), x1 = rect.maxX(), y0 = rect.minY(), y1 = rect.maxY();
        if (rect.SizeX() >= rect.SizeY() && rect.SizeX() > 16)
        {
          auto const middle = x0 + rect.SizeX() / 2;
          self(self, {x0, y0, middle, y1}, 0, false);
          self(self, {middle, y0, x1, y1}, 0, false);
        }
        else if (rect.SizeY() > 16)
        {
          auto const middle = y0 + rect.SizeY() / 2;
          self(self, {x0, y0, x1, middle}, 0, false);
          self(self, {x0, middle, x1, y1}, 0, false);
        }
        return;
      }

      terrain::RasterRecord record;
      if (canUseMainGrid)
        record.m_patchIndex = ordinal;
      else
      {
        if (edges.size() + 1 >= terrain::kMaxMeshCount)
          throw std::runtime_error("Too many NoData boundary grids in one degree");
        edges.push_back(SliceGrid(grid, rect));
        record.m_gridIndex = static_cast<uint32_t>(edges.size());
      }
      record.m_dataOffset = static_cast<uint32_t>(payload.Pos());
      for (auto y = rect.minY(); y <= rect.maxY(); ++y)
        payload.Write(heights.data() + size_t{y - 1} * size + rect.minX() - 1, (rect.SizeX() + 1) * sizeof(Altitude));
      record.m_dataLength = static_cast<uint32_t>(payload.Pos()) - record.m_dataOffset;
      records.push_back(record);
    };

    uint32_t ordinal = 0;
    for (uint32_t y = 1; y < size; y += terrain::kMaxRasterCells)
      for (uint32_t x = 1; x < size; x += terrain::kMaxRasterCells)
        writePatch(writePatch, {x, y, std::min(x + terrain::kMaxRasterCells, size),
                               std::min(y + terrain::kMaxRasterCells, size)}, ordinal++, true);
  }

  if (records.empty())
    return false;

  header.m_meshCount = static_cast<uint32_t>(edges.size() + 1);
  header.m_rasterPatchCount = static_cast<uint32_t>(records.size());
  header.Serialize(*container.GetWriter(terrain::kHeaderTag));
  {
    auto writer = container.GetWriter(terrain::kGridTag);
    auto const writeGrid = [&](terrain::MeshGrid const & entry)
    {
      // Geographic axes are authoritative; the nominal origin is used only for diagnostics.
      WriteVarInt(*writer, south * static_cast<int32_t>(density) - 1);
      WriteVarInt(*writer, west * static_cast<int32_t>(density) - 1);
      WriteVarUint(*writer, density);
      WriteVarUint(*writer, entry.GetMax().x);
      WriteVarUint(*writer, entry.GetMax().y);
      WriteAxis(*writer, entry.m_rowY);
      WriteAxis(*writer, entry.m_colX);
    };
    writeGrid(grid);
    for (auto const & entry : edges)
      writeGrid(entry);
  }
  {
    auto writer = container.GetWriter(terrain::kFreqTag);
    // No TIN geometry and therefore no symbols in any of its coding contexts.
    WriteZeroesToSink(*writer, terrain::impl::kContextCount);
  }
  constexpr uint32_t kKeyBits = 2 * terrain::kCellDepth + 1;
  std::vector<CellValue> cells;
  BuildIntervalIndex(cells.begin(), cells.end(), *container.GetWriter(terrain::kIndexTag), kKeyBits);
  {
    auto section = container.GetWriter(terrain::kRasterFeaturesTag);
    SubWriter writer(*section);
    for (auto const & record : records)
    {
      auto const & patchGrid = record.m_gridIndex == 0 ? grid : edges[record.m_gridIndex - 1];
      auto const rect = record.GetRect(patchGrid, header.m_coordBits);
      if (cells.empty())
        firstPatchCenter = rect.Center();
      // Index each patch under its tight enclosing cell. The reader also queries ancestor cells.
      auto const cell = covering::GetRectIdAsIs<terrain::kCellDepth>(rect).ToInt64(terrain::kCellDepth);
      cells.emplace_back(cell, static_cast<uint32_t>(writer.Pos()));
      SerializeRasterRecord(writer, record);
    }
  }
  std::sort(cells.begin(), cells.end());
  {
    // The index builder seeks back to fill its header. Container sections append to the file.
    std::vector<uint8_t> index;
    MemWriter writer(index);
    BuildIntervalIndex(cells.begin(), cells.end(), writer, kKeyBits);
    container.Write(index, terrain::kRasterIndexTag);
  }
  container.Finish();
  if (!terrain::Reader(output).GetElevation(firstPatchCenter))
    throw std::runtime_error("Generated terrain could not be read at its first raster patch");
  return true;
}
}  // namespace

int main(int argc, char ** argv)
{
  if (argc != 6)
  {
    std::cerr << "Usage: terrain_raster_builder <int16-dem> <output.twm> <south> <west> <samples-per-degree>\n";
    return 1;
  }
  try
  {
    auto const south = std::stoi(argv[3]), west = std::stoi(argv[4]), density = std::stoi(argv[5]);
    if (south < 20 || south >= 27 || west < 116 || west >= 124 || density < 32 || density > 6000)
      throw std::runtime_error("Invalid Taiwan tile bounds or sample density");
    if (!Build(argv[1], argv[2], south, west, density))
    {
      std::filesystem::remove(argv[2]);
      return 0;
    }
    std::cout << coding::Blake3::CalculateMwmBase64(argv[2]) << '\n';
    return 0;
  }
  catch (std::exception const & error)
  {
    std::cerr << error.what() << '\n';
    return 1;
  }
}
