#ifndef _INCLUDE_RTV_MAP_TIERS_H_
#define _INCLUDE_RTV_MAP_TIERS_H_

// CS2KZ tiers: names, maplist.txt annotations and how DisplayKzTiers shows them.

#include "interfaces/cs2menus/ics2menus.h"
#include "map_entry.h"

#include <string>
#include <vector>

// 1-10 for a CS2KZ nub_tier name, 0 for an unknown one.
int RTV_TierFromName(const std::string &name);

// Sets the entry's tiers from its display name: "(T3)" for both modes, "(CKZ 3, VNL 4)" per mode.
void RTV_ReadTierAnnotation(MapEntry &e);

// The display name without its "(T3, Linear)".
std::string RTV_BareMapName(const MapEntry &e);

// False when DisplayKzTiers is off/none.
bool RTV_TiersShown();

// The modes DisplayKzTiers shows.
void RTV_TierModes(bool &classic, bool &vanilla);

// Player-facing label for a map:
// displayName (or mapName) plus the CS2KZ tiers (" [CKZ: x | VNL: x]") when DisplayKzTiers is enabled.
// When colorize is true the tier values are wrapped in chat color codes.
std::string RTV_MapLabel(const MapEntry &e, bool colorize = true);

// For menus with columns, which draw the tiers apart from the name.
// `cells` gets them toned by tier, `columns` per mode shown and "" where a mode has no more. Nothing for a map without tiers.
std::string RTV_MapNameAndCells(const MapEntry &e, int columns, std::vector<MenuCell> &cells);
// The cells a mode needs for the map with the most courses, 5 at most.
int RTV_TierCells(const std::vector<MapEntry> &maps);
// A line per course with its tier in each mode shown, for a map with more courses than cells.
std::vector<std::string> RTV_TierDetails(const MapEntry &e);

#endif // _INCLUDE_RTV_MAP_TIERS_H_
