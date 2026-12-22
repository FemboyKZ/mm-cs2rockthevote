#ifndef _INCLUDE_RTV_KZ_API_H_
#define _INCLUDE_RTV_KZ_API_H_

// Approved maps from the CS2KZ API.

#include "map_entry.h"

#include <functional>
#include <string>
#include <vector>

// Runs on an HTTP worker. `ok` is false when the reply is not a map list.
using KzMapsFn = std::function<void(bool ok, std::vector<MapEntry> maps)>;

// `query` is what follows "state=approved&", already encoded.
void RTV_QueryKzMaps(const std::string &query, KzMapsFn onReply);

// Every approved map, on the game thread. Empty when any page of it failed.
void RTV_FetchKzMaps(std::function<void(std::vector<MapEntry>)> onDone);

#endif // _INCLUDE_RTV_KZ_API_H_
