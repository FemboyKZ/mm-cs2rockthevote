#include "rtv_api.h"
#include "src/common.h"
#include "src/config/config.h"
#include "src/lang/translations.h"
#include "src/maplist/map_commands.h"
#include "src/maplist/map_lister.h"
#include "src/maplist/map_tiers.h"
#include "src/menu/map_menu.h"
#include "src/menu/menu_bridge.h"
#include "src/rtv/rtv_manager.h"
#include "src/utils/print_utils.h"
#include "src/vote/map_change.h"
#include "src/vote/map_vote.h"

#include <map>
#include <new>
#include <string>
#include <utility>

// Public status/maplist interface, queried via CS2RTV_INTERFACE.
class CS2RTVAPI : public ICS2RTV
{
	bool IsVoteActive() override
	{
		return g_MapVoteManager.IsVoteActive();
	}

	bool IsRTVVote() override
	{
		return g_MapVoteManager.IsRTVVote();
	}

	bool IsMapChangeScheduled() override
	{
		return g_MapChanger.IsScheduled();
	}

	int GetRTVVoteCount() override
	{
		return g_RTVManager.GetVoteCount();
	}

	int GetRTVVotesNeeded() override
	{
		return g_RTVManager.GetVotesNeeded();
	}

	bool HasPlayerRockedVote(int slot) override
	{
		return g_RTVManager.HasVoted(slot);
	}

	int GetMapCount() override
	{
		return static_cast<int>(g_MapLister.GetMaps().size());
	}

	const char *GetMapName(int index) override
	{
		const MapEntry *e = MapAt(index);
		return e ? e->mapName.c_str() : "";
	}

	const char *GetMapDisplayName(int index) override
	{
		const MapEntry *e = MapAt(index);
		return e ? e->displayName.c_str() : "";
	}

	const char *GetMapWorkshopId(int index) override
	{
		const MapEntry *e = MapAt(index);
		return e ? e->workshopId.c_str() : "";
	}

	const char *GetCurrentMap() override
	{
		return g_MapChanger.GetCurrentMap();
	}

	const char *GetMapMenuLabel(int index) override
	{
		const MapEntry *e = MapAt(index);
		if (!e)
		{
			return "";
		}
		static std::string label;
		label = RTV_MapLabel(*e, false);
		return label.c_str();
	}

	void CancelVote() override
	{
		if (g_MapVoteManager.IsVoteActive() || g_MapChanger.IsScheduled())
		{
			g_MapVoteManager.CancelVote();
			RTV_ChatToAllT("The map is being changed - active vote cancelled.");
		}
	}

	bool ShowMapMenu(PluginId owner, int slot, const char *title, bool push, RTVMapPickFn onPick) override
	{
		if (!mmu::ValidSlot(slot) || !onPick || !g_RTVMenus.Available() || g_MapLister.GetMaps().empty())
		{
			return false;
		}
		m_mapPicks[{slot, owner}] = std::move(onPick);

		MapMenu menu;
		menu.title = title ? title : "";
		menu.show = push ? MenuShow::Push : MenuShow::Display;
		menu.mark = [](int playerSlot, const MapEntry &e, bool &disabled)
		{
			disabled = g_MapChanger.IsCurrentMap(e);
			return disabled ? " " + RTV_Translate(playerSlot, "[current]") : std::string();
		};
		// Looked up per pick, so CloseMapMenus takes effect. By owner too, so another plugin's menu on the slot keeps its own.
		menu.onPick = [this, owner](int playerSlot, const MapEntry &e)
		{
			auto it = m_mapPicks.find({playerSlot, owner});
			if (it != m_mapPicks.end() && it->second)
			{
				RTVMapPickFn pick = it->second;
				pick(playerSlot, (e.workshopId.empty() ? e.mapName : e.workshopId).c_str());
			}
		};
		RTV_ShowMapMenu(slot, menu);
		return true;
	}

	void CloseMapMenus(PluginId owner) override
	{
		std::erase_if(m_mapPicks, [owner](const auto &pick) { return pick.first.second == owner; });
	}

	void ReloadMaps() override
	{
		RTV_ReloadMaps(-1);
	}

	int GetWorkshopDownloadTimeout() override
	{
		return g_RTVConfig.mapvote.workshopDownloadTimeout;
	}

public:
	// Leaks: destroying an unloaded owner's callback runs unmapped code, so each is replaced undestroyed before the erase.
	void DropMapMenus(PluginId owner)
	{
		for (auto &pick : m_mapPicks)
		{
			if (pick.first.second == owner)
			{
				new (&pick.second) RTVMapPickFn();
			}
		}
		CloseMapMenus(owner);
	}

private:
	static const MapEntry *MapAt(int index)
	{
		const auto &maps = g_MapLister.GetMaps();
		return index >= 0 && index < static_cast<int>(maps.size()) ? &maps[index] : nullptr;
	}

	std::map<std::pair<int, PluginId>, RTVMapPickFn> m_mapPicks;
};

static CS2RTVAPI g_CS2RTVAPI;

ICS2RTV *RTV_API()
{
	return &g_CS2RTVAPI;
}

void RTV_API_DropMapMenus(PluginId owner)
{
	g_CS2RTVAPI.DropMapMenus(owner);
}
