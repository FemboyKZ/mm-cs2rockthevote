#include "map_commands.h"
#include "map_lister.h"
#include "map_tiers.h"
#include "src/lang/translations.h"
#include "src/player/player_manager.h"
#include "src/utils/print_utils.h"
#include "src/vote/map_change.h"
#include "src/vote/map_vote.h"

#include <vector>

void RTV_PrintNoMaps(int slot)
{
	RTV_PrintToChatT(slot, g_MapLister.PoolPending() ? "The map pool has not loaded yet, try again shortly." : "No maps in the map list.");
}

void RTV_PrintMaps(int slot)
{
	const std::vector<MapEntry> &maps = g_MapLister.GetMaps();
	if (maps.empty())
	{
		RTV_PrintNoMaps(slot);
		return;
	}

	std::vector<const MapEntry *> sorted;
	sorted.reserve(maps.size());
	for (const MapEntry &e : maps)
	{
		sorted.push_back(&e);
	}
	SortMapsByName(sorted);

	RTV_PrintToClient(slot, (RTV_Translate(slot, "Available maps (%d):") + "\n").c_str(), static_cast<int>(maps.size()));
	for (const MapEntry *e : sorted)
	{
		RTV_PrintToClient(slot, "  %s\n", RTV_MapLabel(*e, false).c_str());
	}
	if (slot >= 0)
	{
		RTV_PrintToChatT(slot, "The map list is in your console.");
	}
}

void RTV_ReloadMaps(int slot)
{
	if (g_MapLister.UsesApiPool())
	{
		RTV_PrintToChatT(slot, "Refreshing the map pool from the CS2KZ API...");

		// A running ballot holds copies of its maps, so the pool can change under it.
		const RTVPlayerManager::Caller caller = g_RTVPlayerManager.CallerOf(slot);
		g_MapLister.RefreshAsync(
			[slot, caller](int count)
			{
				// The server console has no slot to go stale.
				if (slot >= 0 && !g_RTVPlayerManager.StillPresent(caller))
				{
					return;
				}
				if (count < 0)
				{
					RTV_PrintToChatT(slot, "Failed to refresh the map pool.");
				}
				else
				{
					RTV_PrintToChatT(slot, "Map pool refreshed. (%d maps)", count);
				}
			});
		return;
	}

	if (g_MapVoteManager.IsVoteActive() || g_MapChanger.IsScheduled())
	{
		g_MapVoteManager.CancelVote();
		RTV_ChatToAllT("Map list reloaded by admin - active vote cancelled.");
	}

	int count = g_MapLister.Reload();
	if (count < 0)
	{
		RTV_PrintToChatT(slot, "Failed to reload map list.");
	}
	else
	{
		RTV_PrintToChatT(slot, "Map list reloaded. (%d maps)", count);
	}
}
