#ifndef _INCLUDE_RTV_MAP_LISTER_H_
#define _INCLUDE_RTV_MAP_LISTER_H_

#include "interfaces/cs2menus/ics2menus.h"

#include <atomic>
#include <chrono>
#include <functional>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

struct MapEntry
{
	std::string displayName; // Full display name, e.g. "kz_grotto (T3, Linear)"
	std::string mapName;     // Clean name for changelevel, e.g. "kz_grotto"
	std::string workshopId;  // Workshop ID if present, else empty
	bool isWorkshop = false;
	// Off-list lookup, kept across API pool refreshes.
	bool dynamic = false;
	// CS2KZ nub_tier per course (1-10), in course order. One entry per course that
	// has a tier for that mode. Empty = unknown.
	std::vector<int> classicTiers;
	std::vector<int> vanillaTiers;
};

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

	// onDone(count) runs on the game thread, -1 on failure or when a fetch is already running.
	void RefreshAsync(std::function<void(int)> onDone = nullptr);

	// Load maps from file. Returns number of maps loaded, or -1 on error.
	// If the file doesn't exist, triggers auto-generate from the CS2KZ API.
	int LoadFromFile(const char *path);

	// Reload using the last used path.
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

	// Find all maps whose display/map name contains the query string.
	std::vector<const MapEntry *> FindMatching(const std::string &query) const;

	// Resolve a user input string to a single map (exact first, then partial).
	// Returns nullptr if no match or multiple matches (caller should show menu).
	// outMatches is populated with all partial matches when nullptr is returned.
	const MapEntry *Resolve(const std::string &input, std::vector<const MapEntry *> *outMatches) const;

	// Player-facing label for a map: displayName (or mapName) plus the CS2KZ tier
	// annotation ("CKZ: x VNL: x") when DisplayKzTiers is enabled.
	// When colorize is true the tier values are wrapped in chat color codes.
	// resetColor is the color restored after each colored tier value, so trailing
	// text keeps the surrounding row color (e.g. "\x08" grey for disabled rows).
	std::string GetDisplayLabel(const MapEntry &e, bool colorize = true, const char *resetColor = "\x01") const;

	// GetDisplayLabel's two parts: returns the name, `tiers` gets "CKZ: x | VNL: x" or nothing.
	std::string GetNameAndTiers(const MapEntry &e, bool colorize, std::string &tiers) const;

	// For menus with columns, which draw the tiers apart from the name. `cells` gets them toned by tier,
	// `columns` per mode shown and "" where a mode has no more. Nothing for a map without tiers.
	std::string GetNameAndCells(const MapEntry &e, int columns, std::vector<MenuCell> &cells) const;
	// The cells a mode needs for the map with the most courses, 5 at most.
	int TierCells() const;
	// A line per course with its tier in each mode shown, for a map with more courses than cells.
	std::vector<std::string> GetTierDetails(const MapEntry &e) const;

	// The modes DisplayKzTiers shows.
	static void TierModes(bool &classic, bool &vanilla);

	// Async API lookups. The callback runs on the game thread.

	// Look up a map by workshop ID via CS2KZ API, then Steam fallback.
	// callback(entry) where entry.mapName is empty on failure.
	void LookupByWorkshopIdAsync(const std::string &workshopId, std::function<void(MapEntry)> callback) const;

	// Look up a map by name via CS2KZ API. ambiguous: several maps matched and none exactly.
	void LookupByNameAsync(const std::string &name, std::function<void(MapEntry, bool ambiguous)> callback) const;

	// Fetch all approved maps from CS2KZ API and write maplist.txt.
	// Called automatically when LoadFromFile() returns missing file.
	void GenerateMaplistAsync(const std::string &outputPath) const;

	// Validate all workshop maps via Steam API, at most once per refresh interval unless Reload asks again.
	// Dead maps are reported to server console and optionally Discord webhook.
	void ValidateMapsAsync();

	// Fetch classic+vanilla tiers for all approved maps from the CS2KZ API into
	// the tier cache, then apply them to currently loaded maps. Async.
	void FetchTiersAsync();

private:
	std::vector<MapEntry> m_maps;
	std::string m_lastPath;

	// Game thread only.
	static constexpr int kRefreshIntervalSeconds = 1200;
	static constexpr float kRetrySeconds = 30.0f;
	int m_retryTimerId = -1;
	bool m_apiPool = false;
	bool m_fileExtras = false;
	bool m_poolLoaded = false;
	bool m_refreshInFlight = false;
	std::chrono::steady_clock::time_point m_lastRefresh;

	std::vector<MapEntry> m_apiMaps; // empty while ApiPending
	int m_extras = 0;

	bool NeedsRefresh() const;
	void ApplyPool(std::vector<MapEntry> fresh);
	void BuildPool();

	// Cache of CS2KZ tiers keyed by lowercased clean map name -> {classic, vanilla}.
	// Populated by FetchTiersAsync(); read/written on the game thread only.
	std::unordered_map<std::string, TierLists> m_tierCache;
	std::chrono::steady_clock::time_point m_tiersFetched;

	bool m_validated = false;
	std::chrono::steady_clock::time_point m_lastValidation;

	// True while a tier fetch is in progress. Prevents overlapping API sweeps
	// when maps change faster than a fetch completes. Set/cleared from both the
	// game thread and the HTTP worker thread, hence atomic.
	std::atomic<bool> m_tierFetchInFlight {false};

	// Fill an entry's tiers from m_tierCache.
	void ApplyCachedTiers(MapEntry &e) const;

	// Paginate the CS2KZ approved-maps endpoint, parsing tiers into each entry.
	// onComplete is invoked on a BACKGROUND thread with the full list.
	static void FetchAllApprovedMapsAsync(std::function<void(std::vector<MapEntry>)> onComplete);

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
