#include "kz_api.h"
#include "map_tiers.h"
#include "utils/http_client.h"
#include "utils/json_doc.h"
#include "utils/log.h"

#include <iterator>
#include <memory>
#include <utility>

static constexpr int kPageSize = 500;

// A course with no tier for the mode is skipped.
// API structure: map.courses[].filters.{vanilla|classic}.nub_tier (string)
static void ParseTierListForMode(const nlohmann::json &map, const char *mode, std::vector<int> &out)
{
	const nlohmann::json *courses = mmu::json::Field(map, "courses");
	if (!courses || !courses->is_array())
	{
		return;
	}
	for (const nlohmann::json &course : *courses)
	{
		const nlohmann::json *filters = mmu::json::Field(course, "filters");
		const nlohmann::json *filter = filters ? mmu::json::Field(*filters, mode) : nullptr;
		int tier = filter ? RTV_TierFromName(mmu::json::StringField(*filter, "nub_tier")) : 0;
		if (tier > 0)
		{
			out.push_back(tier);
		}
	}
}

// Null when the reply has none.
static const nlohmann::json *MapList(const nlohmann::json &doc)
{
	const nlohmann::json *values = doc.is_array() ? &doc : mmu::json::Field(doc, "values");
	return values && values->is_array() ? values : nullptr;
}

void RTV_QueryKzMaps(const std::string &query, KzMapsFn onReply)
{
	mmu::http::Get("https://api.cs2kz.org/maps?state=approved&" + query,
				   [onReply = std::move(onReply)](bool ok, std::string body)
				   {
					   const nlohmann::json doc = nlohmann::json::parse(ok ? body : std::string(), nullptr, false);
					   const nlohmann::json *values = MapList(doc);
					   std::vector<MapEntry> maps;
					   for (size_t i = 0; values && i < values->size(); i++)
					   {
						   const nlohmann::json &map = (*values)[i];
						   MapEntry e;
						   e.mapName = mmu::json::StringField(map, "name");
						   if (e.mapName.empty())
						   {
							   continue;
						   }
						   e.displayName = e.mapName;
						   e.workshopId = mmu::json::ScalarField(map, "workshop_id");
						   e.isWorkshop = !e.workshopId.empty();
						   ParseTierListForMode(map, "classic", e.classicTiers);
						   ParseTierListForMode(map, "vanilla", e.vanillaTiers);
						   maps.push_back(std::move(e));
					   }
					   onReply(values != nullptr, std::move(maps));
				   });
}

using MapsPtr = std::shared_ptr<std::vector<MapEntry>>;

static void FetchPage(int offset, const MapsPtr &collected, const std::function<void(std::vector<MapEntry>)> &onDone)
{
	RTV_QueryKzMaps("limit=" + std::to_string(kPageSize) + "&offset=" + std::to_string(offset),
					[offset, collected, onDone](bool ok, std::vector<MapEntry> page)
					{
						if (ok && !page.empty())
						{
							collected->insert(collected->end(), std::make_move_iterator(page.begin()), std::make_move_iterator(page.end()));
							FetchPage(offset + kPageSize, collected, onDone);
							return;
						}
						if (!ok)
						{
							// A half-finished sweep is not a map list,
							// so hand back nothing rather than let a caller cache or write it.
							MMU_LOG_WARN("CS2KZ map fetch failed at offset %d, discarding %d partial result(s).\n", offset,
										 static_cast<int>(collected->size()));
							collected->clear();
						}
						mmu::http::QueueMainThread([collected, onDone]() { onDone(std::move(*collected)); });
					});
}

void RTV_FetchKzMaps(std::function<void(std::vector<MapEntry>)> onDone)
{
	FetchPage(0, std::make_shared<std::vector<MapEntry>>(), onDone);
}
