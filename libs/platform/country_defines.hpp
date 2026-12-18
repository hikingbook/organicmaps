// This file is updated for Hikingbook Pro Maps by Zheng-Xiang Ke on 2022.
#pragma once

#include <cstdint>
#include <string>
#include <utility>

// Note: new values must be added before MapFileType::Count.
enum class MapFileType : uint8_t
{
  Map,
  Diff,
  // A terrain (.twm) block, keyed by the block name (see storage terrain downloading);
  // never registered as a LocalCountryFile - the terrain registry is the TwmSet.
  Terrain,

  Count
};

using MwmCounter = uint32_t;
using MwmSize = uint64_t;
using LocalAndRemoteSize = std::pair<MwmSize, MwmSize>;

std::string DebugPrint(MapFileType type);

// Hikingbook Pro Maps
enum class MapSource : uint8_t
{
  Organicmaps,
  HikingbookProMaps,

  Count
};
