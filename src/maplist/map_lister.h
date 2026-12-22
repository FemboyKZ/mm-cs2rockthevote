#ifndef _INCLUDE_RTV_MAP_LISTER_H_
#define _INCLUDE_RTV_MAP_LISTER_H_

#include "map_entry.h"
#include "src/timers/timer_system.h"

#include <chrono>
#include <functional>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

struct SteamFile;

// CS2KZ per-course nub_tiers for a map, cached by clean map name.
struct TierLists
{
	std::vector<int> classic;
	std::vector<int> vanilla;
};

class MapLister
{
public:
	// Latches KzApiMaplist for the map, so a config reload cannot switch source mid-map.
	void LoadForMap(const char *path);

	bool UsesApiPool() const
	{
		return m_apiPool;
	}

	bool UsesFileExtras() const
	{
		return m_fileExtras;
	}

	// API mode with no pool fetched yet.
	bool ApiPending() const
	{
		return m_apiPool && !m_poolLoaded;
	}

	// And no maplist.txt maps standing in.
	bool PoolPending() const
	{
		return ApiPending() && m_extras == 0;
	}

	// onDone(count) runs on the game thread, -1 on failure. A call during a fetch waits for it.
	void RefreshAsync(std::function<void(int)> onDone = nullptr);

	// Rereads maplist.txt. Returns the number of maps, or -1 without the file, which then gets generated from the CS2KZ API.
	int Reload();

	// Dynamically add a map (from API lookup / off-maplist nomination).
	// Does not write to disk. Returns pointer to the entry, the existing one for a known workshop id or name.
	// Never picked at random, and dropped when the map changes.
	const MapEntry *AddDynamicMap(const MapEntry &entry);

	const std::vector<MapEntry> &GetMaps() const
	{
		return m_maps;
	}

	// Find exact match by display name or map name (case-insensitive).
	const MapEntry *FindExact(const std::string &name) const;

	// Find exact match by workshop ID.
	const MapEntry *FindByWorkshopId(const std::string &workshopId) const;

	// Resolve a user input string to a single map (exact first, then partial).
	// Returns nullptr if no match or multiple matches (caller should show menu).
	// outMatches is populated with all partial matches when nullptr is returned.
	const MapEntry *Resolve(const std::string &input, std::vector<const MapEntry *> *outMatches) const;

	// Starts the tier fetch and the map validation where the config asks for one that is due.
	void UpdateInBackground();

	bool IsDead(const MapEntry &e) const
	{
		return e.isWorkshop && m_deadIds.count(e.workshopId) > 0;
	}

private:
	std::vector<MapEntry> m_maps;
	std::string m_lastPath;

	// Game thread only.
	static constexpr int kRefreshIntervalSeconds = 1200;
	static constexpr float kRetrySeconds = 30.0f;
	static constexpr size_t kValidationBatch = 100;
	int m_retryTimerId = INVALID_TIMER;
	bool m_apiPool = false;
	bool m_fileExtras = false;
	bool m_poolLoaded = false;
	bool m_refreshInFlight = false;
	// Callbacks of the running fetch.
	std::vector<std::function<void(int)>> m_refreshWaiters;
	bool m_generateInFlight = false;
	std::chrono::steady_clock::time_point m_lastRefresh;

	std::vector<MapEntry> m_apiMaps; // empty while ApiPending
	int m_extras = 0;

	int LoadFromFile(const char *path);
	void GenerateMaplistAsync(const std::string &path);
	bool NeedsRefresh() const;
	void ApplyPool(std::vector<MapEntry> fresh);
	void BuildPool();

	// Cache of CS2KZ tiers keyed by lowercased clean map name -> {classic, vanilla}.
	std::unordered_map<std::string, TierLists> m_tierCache;
	std::chrono::steady_clock::time_point m_tiersFetched;
	bool m_tierFetchInFlight = false;
	void FetchTiersAsync();
	void CacheTiers(const std::vector<MapEntry> &maps);

	bool m_validated = false;
	std::chrono::steady_clock::time_point m_lastValidation;
	std::unordered_set<std::string> m_deadIds;
	std::unordered_set<std::string> m_reportedIds; // to Discord
	// At most once per refresh interval unless Reload asks again.
	void ValidateMapsAsync();
	void ValidateBatch(std::vector<MapEntry> batch);
	void ApplyValidation(bool ok, const std::vector<MapEntry> &batch, const std::vector<SteamFile> &files);

	// Find all maps whose display/map name contains the query string.
	std::vector<const MapEntry *> FindMatching(const std::string &query) const;

	// Fill an entry's tiers from m_tierCache.
	void ApplyCachedTiers(MapEntry &e) const;

	// Parse a single line into a MapEntry. Returns false if line should be
	// skipped.
	static bool ParseLine(const std::string &line, MapEntry &out);

	// Appends to out. False when the file cannot be opened.
	static bool ReadFile(const char *path, std::vector<MapEntry> &out);
};

extern MapLister g_MapLister;

// Sorts map menus by mmu::MapNameLess, which RTVMenuDef::mapList's jump letters match.
void SortMapsByName(std::vector<const MapEntry *> &maps);

#endif // _INCLUDE_RTV_MAP_LISTER_H_
