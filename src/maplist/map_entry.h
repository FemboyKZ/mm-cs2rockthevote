#ifndef _INCLUDE_RTV_MAP_ENTRY_H_
#define _INCLUDE_RTV_MAP_ENTRY_H_

#include <cstdint>
#include <cstdlib>
#include <string>
#include <vector>

struct MapEntry
{
	std::string displayName; // Full display name, e.g. "kz_grotto (T3, Linear)"
	std::string mapName;     // Clean name for changelevel, e.g. "kz_grotto"
	std::string workshopId;  // Workshop ID if present, else empty
	bool isWorkshop = false;
	// Off-list lookup, kept across API pool refreshes.
	bool dynamic = false;
	// CS2KZ nub_tier per course (1-10), in course order.
	// One entry per course that has a tier for that mode. Empty = unknown.
	std::vector<int> classicTiers;
	std::vector<int> vanillaTiers;

	// 0 for a stock map.
	uint64_t FileId() const
	{
		return isWorkshop ? std::strtoull(workshopId.c_str(), nullptr, 10) : 0;
	}

	const std::string &Name() const
	{
		return displayName.empty() ? mapName : displayName;
	}
};

#endif // _INCLUDE_RTV_MAP_ENTRY_H_
