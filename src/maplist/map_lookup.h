#ifndef _INCLUDE_RTV_MAP_LOOKUP_H_
#define _INCLUDE_RTV_MAP_LOOKUP_H_

// Maps that are not in the pool, for off-list nominations. The callbacks run on the game thread.

#include "map_entry.h"

#include <functional>
#include <string>

// Asks the CS2KZ API, then Steam. entry.mapName is empty on failure.
void RTV_LookupMapById(const std::string &workshopId, std::function<void(MapEntry)> callback);

// Asks the CS2KZ API. ambiguous: several maps matched and none exactly.
void RTV_LookupMapByName(const std::string &name, std::function<void(MapEntry, bool ambiguous)> callback);

#endif // _INCLUDE_RTV_MAP_LOOKUP_H_
