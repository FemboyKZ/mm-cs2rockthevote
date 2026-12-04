#ifndef _INCLUDE_RTV_NOMINATE_H_
#define _INCLUDE_RTV_NOMINATE_H_

#include "src/common.h"
#include "src/maplist/map_lister.h"

#include <string>
#include <unordered_map>
#include <vector>

class NominateManager
{
public:
	// Called when a new map loads
	void OnMapStart();

	// Handle !nominate [mapname] from a player, after the command's permission check.
	// If mapname is empty, shows a map-selection menu.
	void CommandNominate(int slot, const char *arg);

	// Handle !maps command - list all maps to the player's console
	void CommandMaps(int slot) const;

	// True if the slot still holds the player who asked and the map has not changed since.
	// Pass CallerId and MapSerial as they were when the request was made.
	bool CallerStillPresent(int slot, uint64_t steamid64, uint32_t mapSerial) const;
	uint64_t CallerId(int slot) const;

	uint32_t MapSerial() const
	{
		return m_mapSerial;
	}

	// Get the ordered list of nominated map names for use in the vote builder.
	// Returns maps sorted by nomination count (highest first), then FIFO.
	std::vector<std::string> GetNominations() const;

	// Called when a player disconnects (removes their nominations)
	void OnPlayerDisconnect(int slot);

	// Reset nominations (e.g. map start)
	void Reset();

private:
	// slot -> list of nominated mapNames
	std::unordered_map<int, std::vector<std::string>> m_playerNoms;

	struct Nomination
	{
		int count = 0;
		// Lower was nominated earlier.
		uint32_t order = 0;
	};

	// mapName -> total nomination count
	std::unordered_map<std::string, Nomination> m_nomCounts;
	uint32_t m_nextNomOrder = 0;
	// Bumped each map, so a lookup started on the previous one is recognisable.
	uint32_t m_mapSerial = 0;

	void NominateMap(int slot, const MapEntry *entry);
	void DropNomination(const std::string &mapName);
	void ShowNominateMenu(int slot);
	// `only` these maps by name, all of them when empty.
	void ShowMapMenu(int slot, const char *title, std::vector<std::string> only);
};

extern NominateManager g_NominateManager;

#endif // _INCLUDE_RTV_NOMINATE_H_
