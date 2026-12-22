#include "map_lister.h"
#include "kz_api.h"
#include "map_tiers.h"
#include "steam_files.h"
#include "src/config/config.h"
#include "utils/discord.h"
#include "utils/http_client.h"
#include "utils/log.h"
#include "utils/maplist.h"
#include "utils/str.h"

#include <algorithm>
#include <cstdio>
#include <filesystem>
#include <system_error>

#include <tier0/tier0_strtools.h>

MapLister g_MapLister;

bool MapLister::ParseLine(const std::string &rawLine, MapEntry &out)
{
	mmu::MapListEntry parsed;
	if (!mmu::ParseMapListLine(rawLine, parsed))
	{
		return false;
	}

	out.displayName = parsed.displayName;
	out.mapName = parsed.mapName;
	out.workshopId = parsed.workshopId;
	out.isWorkshop = parsed.isWorkshop;

	RTV_ReadTierAnnotation(out);
	return true;
}

void MapLister::LoadForMap(const char *path)
{
	m_apiPool = g_RTVConfig.general.kzApiMaplist != 0;
	m_fileExtras = g_RTVConfig.general.kzApiMaplist == 2;
	if (!m_apiPool)
	{
		LoadFromFile(path);
		return;
	}

	m_lastPath = path;
	if (!m_poolLoaded)
	{
		// Left over from file mode.
		m_maps.clear();
	}
	// Off-pool nominations end with the map, so BuildPool must not carry them over.
	std::erase_if(m_maps, [](const MapEntry &e) { return e.dynamic; });
	// Mode 2 has maplist.txt alone until the API answers.
	BuildPool();
	if (NeedsRefresh())
	{
		RefreshAsync();
	}
}

bool MapLister::NeedsRefresh() const
{
	if (m_refreshInFlight)
	{
		return false;
	}
	if (!m_poolLoaded)
	{
		return true;
	}
	return std::chrono::steady_clock::now() - m_lastRefresh >= std::chrono::seconds(kRefreshIntervalSeconds);
}

void MapLister::RefreshAsync(std::function<void(int)> onDone)
{
	if (onDone)
	{
		m_refreshWaiters.push_back(std::move(onDone));
	}
	if (m_refreshInFlight)
	{
		return;
	}
	m_refreshInFlight = true;

	RTV_FetchKzMaps(
		[this](std::vector<MapEntry> maps)
		{
			m_refreshInFlight = false;
			// Taken first: a waiter may start another refresh.
			auto finish = [waiters = std::exchange(m_refreshWaiters, {})](int count)
			{
				for (const auto &waiter : waiters)
				{
					waiter(count);
				}
			};

			// Landed after a switch to maplist.txt mode.
			if (!m_apiPool)
			{
				finish(-1);
				return;
			}

			if (maps.empty())
			{
				// So !reloadmaps still rereads maplist.txt.
				BuildPool();
				const char *keeping = m_poolLoaded   ? " Keeping the previous pool."
									  : m_extras > 0 ? " Using the maplist.txt maps until it loads."
													 : "";
				MMU_LOG_WARN("CS2KZ map pool fetch failed or returned no maps.%s\n", keeping);
				if (!m_poolLoaded)
				{
					g_Timers.KillTimer(m_retryTimerId);
					// Not PoolPending: maplist.txt standing in must not stop the retries.
					m_retryTimerId = g_Timers.CreateTimer(kRetrySeconds,
														  [this]()
														  {
															  if (ApiPending())
															  {
																  RefreshAsync();
															  }
														  });
				}
				finish(-1);
				return;
			}

			ApplyPool(std::move(maps));
			if (m_fileExtras)
			{
				MMU_LOG_INFO("Map pool loaded: %d maps from the CS2KZ API, %d more from maplist.txt.\n", static_cast<int>(m_apiMaps.size()),
							 m_extras);
			}
			else
			{
				MMU_LOG_INFO("Map pool loaded: %d maps from the CS2KZ API.\n", static_cast<int>(m_apiMaps.size()));
			}

			UpdateInBackground();

			finish(static_cast<int>(m_maps.size()));
		});
}

void MapLister::ApplyPool(std::vector<MapEntry> fresh)
{
	m_apiMaps = std::move(fresh);
	m_poolLoaded = true;
	m_lastRefresh = std::chrono::steady_clock::now();
	BuildPool();
}

void MapLister::BuildPool()
{
	std::vector<MapEntry> old = std::move(m_maps);
	m_maps = m_apiMaps;

	// FindExact per entry took 100 ms for 1000 maps.
	std::unordered_set<std::string> names;
	std::unordered_set<std::string> ids;
	auto note = [&](const MapEntry &e)
	{
		names.insert(str::ToLower(e.displayName));
		names.insert(str::ToLower(e.mapName));
		if (e.isWorkshop)
		{
			ids.insert(e.workshopId);
		}
	};
	auto inPool = [&](const MapEntry &e) { return names.count(str::ToLower(e.mapName)) || (!e.workshopId.empty() && ids.count(e.workshopId)); };
	auto append = [&](MapEntry &e)
	{
		note(e);
		m_maps.push_back(std::move(e));
	};
	for (const auto &e : m_maps)
	{
		note(e);
	}

	m_extras = 0;
	std::vector<MapEntry> file;
	// Missing maplist.txt: no extras, nothing generated.
	if (m_fileExtras && ReadFile(m_lastPath.c_str(), file))
	{
		for (auto &e : file)
		{
			if (!inPool(e))
			{
				append(e);
				m_extras++;
			}
		}
	}

	// Keep off-pool nominations resolvable.
	for (auto &e : old)
	{
		if (e.dynamic && !inPool(e))
		{
			append(e);
		}
	}
}

int MapLister::LoadFromFile(const char *path)
{
	m_maps.clear();
	m_poolLoaded = false;
	m_apiMaps.clear();
	m_lastPath = path;

	if (!ReadFile(path, m_maps))
	{
		MMU_LOG_WARN("maplist.txt not found at '%s' - attempting "
					 "auto-generate from CS2KZ API.\n",
					 path);
		GenerateMaplistAsync(path);
		return -1;
	}

	// Apply any already-cached CS2KZ tiers to the freshly loaded entries.
	for (auto &e : m_maps)
	{
		ApplyCachedTiers(e);
	}

	UpdateInBackground();

	return static_cast<int>(m_maps.size());
}

void MapLister::UpdateInBackground()
{
	// The API pool comes with its tiers.
	if (!m_apiPool && RTV_TiersShown()
		&& (m_tierCache.empty() || std::chrono::steady_clock::now() - m_tiersFetched >= std::chrono::seconds(kRefreshIntervalSeconds)))
	{
		FetchTiersAsync();
	}

	if (g_RTVConfig.general.mapValidationEnabled)
	{
		ValidateMapsAsync();
	}
}

// Nominations are kept by name.
static void MakeNameUnique(MapEntry &e)
{
	e.mapName += " (" + e.workshopId + ")";
}

bool MapLister::ReadFile(const char *path, std::vector<MapEntry> &out)
{
	FILE *fp = fopen(path, "r");
	if (!fp)
	{
		return false;
	}

	std::unordered_set<std::string> listed;
	std::unordered_set<std::string> ids;
	std::unordered_map<std::string, bool> mapNames; // whether a workshop map has it
	char line[512];
	while (fgets(line, sizeof(line), fp))
	{
		MapEntry entry;
		if (!ParseLine(std::string(line), entry))
		{
			continue;
		}
		// Workshop maps can have any display name, so "Grotto Beginner" and "Grotto Pro" both read as map "Grotto".
		const auto sameName = mapNames.find(str::ToLower(entry.mapName));
		const bool clash = sameName != mapNames.end();
		if (listed.count(str::ToLower(RTV_BareMapName(entry))) || (entry.isWorkshop && ids.count(entry.workshopId))
			|| (clash && !(entry.isWorkshop && sameName->second)))
		{
			MMU_LOG_WARN("maplist.txt lists '%s' more than once, keeping the first entry.\n", entry.displayName.c_str());
			continue;
		}
		listed.insert(str::ToLower(RTV_BareMapName(entry)));
		ids.insert(entry.workshopId);
		mapNames.emplace(str::ToLower(entry.mapName), entry.isWorkshop);
		if (clash)
		{
			MakeNameUnique(entry);
		}
		out.push_back(std::move(entry));
	}

	fclose(fp);
	return true;
}

int MapLister::Reload()
{
	if (m_lastPath.empty())
	{
		return -1;
	}

	// An admin reload is how new maps arrive, so check them now.
	m_validated = false;

	// Keep off-list nominations resolvable, as BuildPool does.
	std::vector<MapEntry> old = std::move(m_maps);
	int count = LoadFromFile(m_lastPath.c_str());
	for (const auto &e : old)
	{
		if (e.dynamic)
		{
			AddDynamicMap(e);
		}
	}
	return count;
}

const MapEntry *MapLister::FindExact(const std::string &name) const
{
	for (const auto &entry : m_maps)
	{
		if (V_stricmp(entry.displayName.c_str(), name.c_str()) == 0 || V_stricmp(entry.mapName.c_str(), name.c_str()) == 0)
		{
			return &entry;
		}
	}
	return nullptr;
}

std::vector<const MapEntry *> MapLister::FindMatching(const std::string &query) const
{
	std::vector<const MapEntry *> results;
	for (const auto &entry : m_maps)
	{
		if (V_stristr(entry.displayName.c_str(), query.c_str()) || V_stristr(entry.mapName.c_str(), query.c_str()))
		{
			results.push_back(&entry);
		}
	}
	return results;
}

const MapEntry *MapLister::Resolve(const std::string &input, std::vector<const MapEntry *> *outMatches) const
{
	// Exact match first. Several custom names can start with the same word, like "Grotto Beginner" and "Grotto Pro".
	auto same = [&input](const std::string &name) { return V_stricmp(name.c_str(), input.c_str()) == 0; };
	const MapEntry *byWord = nullptr;
	int words = 0;
	for (const MapEntry &e : m_maps)
	{
		if (same(e.displayName) || same(RTV_BareMapName(e)))
		{
			return &e;
		}
		if (same(mmu::StripMapAnnotation(e.Name())))
		{
			byWord = &e;
			words++;
		}
	}
	if (words == 1)
	{
		return byWord;
	}

	// Partial matches
	std::vector<const MapEntry *> matches = FindMatching(input);
	if (matches.size() == 1)
	{
		return matches[0];
	}

	if (outMatches)
	{
		*outMatches = std::move(matches);
	}
	return nullptr;
}

const MapEntry *MapLister::FindByWorkshopId(const std::string &workshopId) const
{
	for (const auto &e : m_maps)
	{
		if (e.isWorkshop && e.workshopId == workshopId)
		{
			return &e;
		}
	}
	return nullptr;
}

const MapEntry *MapLister::AddDynamicMap(const MapEntry &entry)
{
	if (const MapEntry *sameId = entry.workshopId.empty() ? nullptr : FindByWorkshopId(entry.workshopId))
	{
		return sameId;
	}
	const MapEntry *sameName = FindExact(entry.mapName);
	if (sameName && (entry.workshopId.empty() || sameName->workshopId == entry.workshopId))
	{
		return sameName;
	}

	m_maps.push_back(entry);
	MapEntry &added = m_maps.back();
	added.dynamic = true;
	// A Steam page title can repeat another map's name.
	if (sameName)
	{
		MakeNameUnique(added);
		added.displayName = added.mapName;
	}
	return &added;
}

static bool WriteMaplist(const std::string &path, const std::vector<MapEntry> &maps)
{
	FILE *fp = fopen(path.c_str(), "w");
	if (!fp)
	{
		return false;
	}
	for (const MapEntry &e : maps)
	{
		fprintf(fp, "%s\n", (e.isWorkshop ? e.displayName + ":" + e.workshopId : e.mapName).c_str());
	}
	return fclose(fp) == 0;
}

void MapLister::CacheTiers(const std::vector<MapEntry> &maps)
{
	for (const MapEntry &e : maps)
	{
		m_tierCache[str::ToLower(e.mapName)] = {e.classicTiers, e.vanillaTiers};
	}
	m_tiersFetched = std::chrono::steady_clock::now();
}

void MapLister::GenerateMaplistAsync(const std::string &path)
{
	// Every map start retries until the sweep lands.
	if (m_generateInFlight)
	{
		return;
	}
	m_generateInFlight = true;

	RTV_FetchKzMaps(
		[this, path](std::vector<MapEntry> maps)
		{
			m_generateInFlight = false;
			if (maps.empty())
			{
				MMU_LOG_INFO("No maps returned from CS2KZ API.\n");
				return;
			}
			// The server has since switched to the API pool.
			if (m_apiPool)
			{
				return;
			}
			CacheTiers(maps);

			// An admin can have added one meanwhile.
			std::error_code ec;
			if (!std::filesystem::exists(path, ec))
			{
				if (!WriteMaplist(path, maps))
				{
					MMU_LOG_WARN("Cannot write '%s'.\n", path.c_str());
					return;
				}
				MMU_LOG_INFO("Wrote %d maps to '%s'.\n", static_cast<int>(maps.size()), path.c_str());
			}
			Reload();
		});
}

void MapLister::FetchTiersAsync()
{
	if (m_tierFetchInFlight)
	{
		return;
	}
	m_tierFetchInFlight = true;

	RTV_FetchKzMaps(
		[this](std::vector<MapEntry> maps)
		{
			m_tierFetchInFlight = false;
			if (maps.empty())
			{
				return;
			}
			CacheTiers(maps);
			for (MapEntry &e : m_maps)
			{
				ApplyCachedTiers(e);
			}
			MMU_LOG_INFO("Loaded CS2KZ tiers for %d maps.\n", static_cast<int>(maps.size()));
		});
}

void MapLister::ApplyCachedTiers(MapEntry &e) const
{
	auto it = m_tierCache.find(str::ToLower(e.mapName));
	if (it == m_tierCache.end())
	{
		return;
	}
	// Per mode, the API wins over an annotation's tier.
	if (!it->second.classic.empty())
	{
		e.classicTiers = it->second.classic;
	}
	if (!it->second.vanilla.empty())
	{
		e.vanillaTiers = it->second.vanilla;
	}
}

void SortMapsByName(std::vector<const MapEntry *> &maps)
{
	std::stable_sort(maps.begin(), maps.end(), [](const MapEntry *a, const MapEntry *b) { return mmu::MapNameLess(a->Name(), b->Name()); });
}

void MapLister::ValidateMapsAsync()
{
	// File mode loads the list every map, and a map does not die that often.
	const auto now = std::chrono::steady_clock::now();
	if (m_validated && now - m_lastValidation < std::chrono::seconds(kRefreshIntervalSeconds))
	{
		return;
	}

	std::vector<MapEntry> batch;
	for (const MapEntry &e : m_maps)
	{
		if (!e.isWorkshop)
		{
			continue;
		}
		batch.push_back(e);
		if (batch.size() == kValidationBatch)
		{
			ValidateBatch(std::exchange(batch, {}));
		}
	}
	if (!batch.empty())
	{
		ValidateBatch(std::move(batch));
	}
	m_validated = true;
	m_lastValidation = now;
}

void MapLister::ValidateBatch(std::vector<MapEntry> batch)
{
	std::vector<std::string> ids;
	for (const MapEntry &e : batch)
	{
		ids.push_back(e.workshopId);
	}
	RTV_GetSteamFiles(ids, [this, batch = std::move(batch)](bool ok, const std::vector<SteamFile> &files)
					  { mmu::http::QueueMainThread([this, ok, batch, files]() { ApplyValidation(ok, batch, files); }); });
}

void MapLister::ApplyValidation(bool ok, const std::vector<MapEntry> &batch, const std::vector<SteamFile> &files)
{
	if (!ok)
	{
		MMU_LOG_WARN("Steam did not answer the map validation, trying again on the next map.\n");
		m_validated = false;
		return;
	}
	for (const SteamFile &file : files)
	{
		auto e = std::find_if(batch.begin(), batch.end(), [&file](const MapEntry &entry) { return entry.workshopId == file.id; });
		if (e == batch.end())
		{
			continue;
		}
		// k_EResultFileNotFound and k_EResultAccessDenied. Any other failure says nothing about the map.
		if (!file.banned && file.result != "9" && file.result != "15")
		{
			if (file.result == "1")
			{
				m_deadIds.erase(file.id);
			}
			continue;
		}
		m_deadIds.insert(file.id);
		MMU_LOG_WARN("Dead workshop map detected: %s (id=%s, result=%s, banned=%d), kept off the ballot.\n", e->displayName.c_str(), file.id.c_str(),
					 file.result.c_str(), file.banned);
		if (!g_RTVConfig.discord.webhookUrl.empty() && m_reportedIds.insert(file.id).second)
		{
			mmu::discord::SendText(g_RTVConfig.discord.webhookUrl, ("Dead workshop map: " + e->displayName + " (ID: " + file.id + ")").c_str());
		}
	}
}
