#include "map_lookup.h"
#include "kz_api.h"
#include "steam_files.h"
#include "utils/http_client.h"
#include "utils/log.h"
#include "utils/str.h"

#include <cctype>
#include <utility>
#include <vector>

using LookupFn = std::function<void(MapEntry)>;

static void Deliver(const LookupFn &callback, const MapEntry &entry)
{
	mmu::http::QueueMainThread([callback, entry]() { callback(entry); });
}

// Without a title, a failed lookup.
static MapEntry WorkshopEntry(const std::string &workshopId, const std::string &title)
{
	MapEntry entry;
	if (!title.empty())
	{
		entry.mapName = title;
		entry.displayName = title;
		entry.workshopId = workshopId;
		entry.isWorkshop = true;
	}
	return entry;
}

static void LookupOnPage(const std::string &workshopId, const LookupFn &callback)
{
	RTV_GetWorkshopPageTitle(workshopId,
							 [workshopId, callback](const std::string &title)
							 {
								 if (title.empty())
								 {
									 MMU_LOG_WARN("Workshop page lookup also failed for %s.\n", workshopId.c_str());
								 }
								 Deliver(callback, WorkshopEntry(workshopId, title));
							 });
}

static void LookupOnSteam(const std::string &workshopId, const LookupFn &callback)
{
	RTV_GetSteamFiles({workshopId},
					  [workshopId, callback](bool /*ok*/, const std::vector<SteamFile> &files)
					  {
						  if (files.empty() || files[0].title.empty())
						  {
							  MMU_LOG_INFO("Steam API returned no title for %s, trying its Workshop page.\n", workshopId.c_str());
							  LookupOnPage(workshopId, callback);
							  return;
						  }
						  if (files[0].appId != "730")
						  {
							  MMU_LOG_WARN("Workshop item %s is not a CS2 item.\n", workshopId.c_str());
							  Deliver(callback, MapEntry());
							  return;
						  }
						  Deliver(callback, WorkshopEntry(workshopId, files[0].title));
					  });
}

void RTV_LookupMapById(const std::string &workshopId, LookupFn callback)
{
	RTV_QueryKzMaps("workshop_id=" + workshopId,
					[workshopId, callback](bool /*ok*/, const std::vector<MapEntry> &maps)
					{
						if (!maps.empty())
						{
							Deliver(callback, maps[0]);
							return;
						}
						// Reads the Steam key from the config, so not on this thread.
						mmu::http::QueueMainThread([workshopId, callback]() { LookupOnSteam(workshopId, callback); });
					});
}

// Percent-encode a query parameter value, so a space, '#' or '&' in a map name cannot break or extend the URL.
static std::string UrlEncodeQuery(const std::string &value)
{
	static const char *kHex = "0123456789ABCDEF";
	std::string out;
	out.reserve(value.size() + 8);
	for (unsigned char c : value)
	{
		if (isalnum(c) || c == '-' || c == '_' || c == '.' || c == '~')
		{
			out += static_cast<char>(c);
			continue;
		}
		out += '%';
		out += kHex[c >> 4];
		out += kHex[c & 0x0F];
	}
	return out;
}

void RTV_LookupMapByName(const std::string &name, std::function<void(MapEntry, bool ambiguous)> callback)
{
	RTV_QueryKzMaps("name=" + UrlEncodeQuery(name) + "&limit=100",
					[callback, name](bool /*ok*/, const std::vector<MapEntry> &maps)
					{
						// The API matches substrings: take the exact name, or the only result.
						const std::string wanted = str::ToLower(name);
						MapEntry found;
						int results = 0;
						bool exact = false;
						for (const MapEntry &e : maps)
						{
							// '_' and '%' are wildcards to the API.
							const std::string got = str::ToLower(e.mapName);
							if (exact || got.find(wanted) == std::string::npos)
							{
								continue;
							}
							results++;
							exact = got == wanted;
							if (exact || results == 1)
							{
								found = e;
							}
						}
						const bool ambiguous = !exact && results > 1;
						if (ambiguous)
						{
							found = MapEntry();
						}
						mmu::http::QueueMainThread([callback, found, ambiguous]() { callback(found, ambiguous); });
					});
}
