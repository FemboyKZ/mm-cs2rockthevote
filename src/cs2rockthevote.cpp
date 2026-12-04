#include "cs2rockthevote.h"
#include "common.h"
#include <cstdio>
#include <cstdlib>
#include <map>
#include <new>
#include <utility>

#include "config/config.h"
#include "lang/translations.h"
#include "maplist/map_lister.h"
#include "menu/map_menu.h"
#include "menu/menu_bridge.h"
#include "nominate/nominate.h"
#include "player/player_manager.h"
#include "src/forwards/forwards.h"
#include "interfaces/cs2rockthevote/ics2rtv.h"
#include "rtv/rtv_manager.h"
#include "timelimit/timelimit.h"
#include "timers/timer_system.h"
#include "utils/http_client.h"
#include "utils/print_utils.h"
#include "vote/map_vote.h"

#include "sdk/entity/cgamerules.h"
#include "sdk/entity/ccsplayercontroller.h"
#include "game/say.h"
#include "utils/chat_command.h"
#include "utils/command_args.h"
#include "game/cvarquery.h"
#include "utils/log.h"
#include "whitelist/whitelist_bridge.h"

#include <engine2/igameeventsystem.h>
#include <engine2/inetworkserverservice.h>
#include <engine2/networkgameserverbase.h>
#include <networksystem/inetworkmessages.h>
#include <filesystem/ifilesystem.h>

// Global interface pointers (defined here, declared extern in common.h)
// g_pNetworkServerService, g_pFullFileSystem and g_pNetworkMessages are defined in interfaces.lib
IServerGameDLL *g_pServerGameDLL = nullptr;
IServerGameClients *g_pGameClients = nullptr;
IVEngineServer *g_pEngine = nullptr;
ICvar *g_pICvar = nullptr;
IGameEventSystem *g_pGameEventSystem = nullptr;
CGameEntitySystem *g_pEntitySystem = nullptr;
mmu::AdminAccess g_RTVAdmin("cs2rtv");

// Called after each config load so phrases and the default language stay in sync with core.cfg.
static void RTV_LoadTranslations()
{
	g_RTVTranslations.Load(g_SMAPI->GetBaseDir(), "cs2rockthevote");
	g_RTVTranslations.SetDefaultLanguage(g_RTVConfig.general.defaultLanguage);
}

// False keeps the settings already in use.
static bool RTV_ReloadConfig()
{
	char cfgPath[512];
	snprintf(cfgPath, sizeof(cfgPath), "%s/cfg/cs2rtv/core.cfg", g_SMAPI->GetBaseDir());
	if (!RTV_LoadConfig(cfgPath, g_RTVConfig))
	{
		MMU_LOG_WARN("Could not load '%s', keeping the settings already in use.\n", cfgPath);
		return false;
	}
	RTV_LoadTranslations();
	return true;
}

// slot -1 is the server console.
static void RTV_ReloadMaps(int slot)
{
	if (g_MapLister.UsesApiPool())
	{
		RTV_PrintToChatT(slot, "Refreshing the map pool from the CS2KZ API...");

		// A running ballot holds copies of its maps, so the pool can change under it.
		uint64_t callerId = g_NominateManager.CallerId(slot);
		uint32_t callerSerial = g_NominateManager.MapSerial();
		g_MapLister.RefreshAsync(
			[slot, callerId, callerSerial](int count)
			{
				// The server console has no slot to go stale.
				if (slot >= 0 && !g_NominateManager.CallerStillPresent(slot, callerId, callerSerial))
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

	if (g_MapVoteManager.IsVoteActive() || g_MapVoteManager.IsChangeScheduled())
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

// Plugin globals
CS2RTVPlugin g_ThisPlugin;

// Public forwards registry, queried by other plugins via CS2RTV_FORWARDS_INTERFACE.
CS2RTVForwards g_CS2RTVForwards;

PLUGIN_EXPOSE(CS2RTVPlugin, g_ThisPlugin);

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
		return g_MapVoteManager.IsChangeScheduled();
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
		const auto &maps = g_MapLister.GetMaps();
		if (index < 0 || index >= static_cast<int>(maps.size()))
		{
			return "";
		}
		return maps[index].mapName.c_str();
	}

	const char *GetMapDisplayName(int index) override
	{
		const auto &maps = g_MapLister.GetMaps();
		if (index < 0 || index >= static_cast<int>(maps.size()))
		{
			return "";
		}
		return maps[index].displayName.c_str();
	}

	const char *GetMapWorkshopId(int index) override
	{
		const auto &maps = g_MapLister.GetMaps();
		if (index < 0 || index >= static_cast<int>(maps.size()))
		{
			return "";
		}
		return maps[index].workshopId.c_str();
	}

	const char *GetCurrentMap() override
	{
		return g_MapVoteManager.GetCurrentMap();
	}

	const char *GetMapMenuLabel(int index, bool disabled) override
	{
		const auto &maps = g_MapLister.GetMaps();
		if (index < 0 || index >= static_cast<int>(maps.size()))
		{
			return "";
		}
		// Reset colors as in NominateManager's list.
		static std::string label;
		label = g_MapLister.GetDisplayLabel(maps[index], true, disabled ? "\x08" : "\x01");
		return label.c_str();
	}

	void CancelVote() override
	{
		if (g_MapVoteManager.IsVoteActive() || g_MapVoteManager.IsChangeScheduled())
		{
			g_MapVoteManager.CancelVote();
			RTV_ChatToAllT("An admin is changing the map - active vote cancelled.");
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
		menu.title = title;
		menu.show = push ? CS2MenusClient::Show::Push : CS2MenusClient::Show::Display;
		menu.mark = [](int playerSlot, const MapEntry &e, bool &disabled)
		{
			disabled = g_MapVoteManager.IsCurrentMap(e);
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
	std::map<std::pair<int, PluginId>, RTVMapPickFn> m_mapPicks;
};

static CS2RTVAPI g_CS2RTVAPI;

void *CS2RTVPlugin::OnMetamodQuery(const char *iface, int *ret)
{
	if (!strcmp(iface, CS2RTV_INTERFACE) || !strcmp(iface, "ICS2RTV003") || !strcmp(iface, "ICS2RTV002") || !strcmp(iface, "ICS2RTV001"))
	{
		if (ret)
		{
			*ret = META_IFACE_OK;
		}
		return static_cast<ICS2RTV *>(&g_CS2RTVAPI);
	}
	if (!strcmp(iface, CS2RTV_FORWARDS_INTERFACE))
	{
		if (ret)
		{
			*ret = META_IFACE_OK;
		}
		return static_cast<ICS2RTVForwards *>(&g_CS2RTVForwards);
	}

	if (ret)
	{
		*ret = META_IFACE_FAILED;
	}
	return nullptr;
}

CS2RTVPlugin::CS2RTVPlugin()
	: m_GameFrame(&IServerGameDLL::GameFrame, this, nullptr, &CS2RTVPlugin::Hook_GameFrame),
	  m_OnClientConnected(&IServerGameClients::OnClientConnected, this, &CS2RTVPlugin::Hook_OnClientConnected, nullptr),
	  m_ClientPutInServer(&IServerGameClients::ClientPutInServer, this, nullptr, &CS2RTVPlugin::Hook_ClientPutInServer),
	  m_ClientDisconnect(&IServerGameClients::ClientDisconnect, this, nullptr, &CS2RTVPlugin::Hook_ClientDisconnect),
	  m_DispatchConCommand(&ICvar::DispatchConCommand, this, &CS2RTVPlugin::Hook_DispatchConCommand, nullptr)
{
}

static void RTV_RegisterMapsCommand();
static void RTV_UnregisterMapsCommand();
static bool s_loadedLate = false;

bool CS2RTVPlugin::Load(PluginId id, ISmmAPI *ismm, char *error, size_t maxlen, bool late)
{
	s_loadedLate = late;
	PLUGIN_SAVEVARS();

	mmu::log::Init("CS2RTV", "cs2rockthevote");

	mmu::http::SetUserAgent((std::string("CS2RTV/") + PLUGIN_FULL_VERSION).c_str());
	mmu::http::ResetShutdownLatch();

	MMU_GET_CORE_INTERFACES();
	GET_V_IFACE_CURRENT(GetFileSystemFactory, g_pFullFileSystem, IFileSystem, FILESYSTEM_INTERFACE_VERSION);
	GET_V_IFACE_ANY(GetEngineFactory, g_pNetworkServerService, INetworkServerService, NETWORKSERVERSERVICE_INTERFACE_VERSION);
	GET_V_IFACE_ANY(GetEngineFactory, g_pSchemaSystem, ISchemaSystem, SCHEMASYSTEM_INTERFACE_VERSION);
	GET_V_IFACE_ANY(GetEngineFactory, g_pGameResourceServiceServer, IGameResourceService, GAMERESOURCESERVICESERVER_INTERFACE_VERSION);

	g_SMAPI->AddListener(this, this);

	// Non fatal, translations fall back to the default language.
	mmu::cvarquery::Init(g_pEngine);

	m_GameFrame.Add(g_pServerGameDLL);
	m_OnClientConnected.Add(g_pGameClients);
	m_ClientPutInServer.Add(g_pGameClients);
	m_ClientDisconnect.Add(g_pGameClients);
	m_DispatchConCommand.Add(g_pICvar);

	g_pCVar = g_pICvar;
	META_CONVAR_REGISTER(FCVAR_RELEASE | FCVAR_GAMEDLL);

	if (late)
	{
		OnLateLoad();
	}

	MMU_LOG_INFO("Plugin loaded.\n");
	return true;
}

void CS2RTVPlugin::OnLateLoad()
{
	INetworkGameServer *server = g_pNetworkServerService ? g_pNetworkServerService->GetIGameServer() : nullptr;
	const char *mapName = server ? server->GetMapName() : "";
	OnLevelInit(mapName ? mapName : "", "", "", "", false, false);

	g_RTVPlayerManager.OnLateLoad();
	for (int slot = 0; slot < MAXPLAYERS; slot++)
	{
		if (const PlayerInfo *p = g_RTVPlayerManager.Get(slot))
		{
			mmu::cvarquery::OnClientConnected(slot, p->fakePlayer);
		}
	}

	MMU_LOG_INFO("Late load on '%s', restored %d player(s).\n", mapName ? mapName : "", g_RTVPlayerManager.GetHumanPlayerCount());
}

bool CS2RTVPlugin::Unload(char *error, size_t maxlen)
{
	RTV_UnregisterMapsCommand();
	ConVar_Unregister();
	mmu::http::DrainMainThread();

	m_GameFrame.Remove(g_pServerGameDLL);
	m_OnClientConnected.Remove(g_pGameClients);
	m_ClientPutInServer.Remove(g_pGameClients);
	m_ClientDisconnect.Remove(g_pGameClients);
	m_DispatchConCommand.Remove(g_pICvar);

	// Drops pending callbacks pointing into this binary.
	mmu::cvarquery::Shutdown();

	g_Timers.KillAll();
	g_MapVoteManager.OnUnload();
	mmu::http::Shutdown();

	mmu::http::ClearMainQueue();

	g_RTVAdmin.Shutdown();
	RTV_WhitelistBridge_Shutdown();
	g_RTVMenus.Shutdown();

	g_CS2RTVForwards.Shutdown();

	g_RTVTimeLimit.RestoreRoundTimeCap();

	mmu::log::Shutdown();

	return true;
}

static void RTV_RefreshAdmin()
{
	switch (g_RTVAdmin.Refresh())
	{
		case mmu::BridgeChange::Loaded:
			MMU_LOG_INFO("mm-cs2admin loaded - admin bridge active.\n");
			break;
		case mmu::BridgeChange::Unloaded:
			MMU_LOG_INFO("mm-cs2admin unloaded - admin commands will be blocked.\n");
			break;
		case mmu::BridgeChange::Unchanged:
			break;
	}
}

void CS2RTVPlugin::AllPluginsLoaded()
{
	RTV_RefreshAdmin();
	if (!g_RTVAdmin.Available())
	{
		MMU_LOG_WARN("mm-cs2admin not found - admin commands will be blocked.\n");
	}
	RTV_WhitelistBridge_Init();
	g_RTVMenus.Init();
	g_RTVTimeLimit.ApplyRoundTimeCap();

	// On a late load mm-cs2admin still holds mm_maps here.
	if (!s_loadedLate)
	{
		RTV_RegisterMapsCommand();
	}
}

void CS2RTVPlugin::OnPluginLoad(PluginId /*id*/)
{
	RTV_RefreshAdmin();
	RTV_WhitelistBridge_Refresh();
	g_RTVMenus.Refresh();
}

void CS2RTVPlugin::OnPluginUnload(PluginId id)
{
	RTV_RefreshAdmin();
	RTV_WhitelistBridge_Refresh();
	g_RTVMenus.Refresh();
	g_CS2RTVForwards.DropOwnedBy(id);
	g_CS2RTVAPI.DropMapMenus(id);
}

// IMetamodListener: map load/unload
void CS2RTVPlugin::OnLevelInit(char const *pMapName, char const * /*pMapEntities*/, char const * /*pOldLevel*/, char const * /*pLandmarkName*/,
							   bool /*loadGame*/, bool /*background*/)
{
	g_pEntitySystem = GameEntitySystem();
	mmu::ResetGameRules();

	RTV_ReloadConfig();

	char mapPath[512];
	snprintf(mapPath, sizeof(mapPath), "%s/cfg/maplist.txt", g_SMAPI->GetBaseDir());
	g_MapLister.LoadForMap(mapPath);

	// Also ends the change-failure timer: the change took.
	g_Timers.KillAll();
	g_RTVManager.OnMapStart();
	g_MapVoteManager.OnMapStart(pMapName);
	g_NominateManager.OnMapStart();
}

void CS2RTVPlugin::OnLevelShutdown()
{
	g_Timers.KillAll();
	g_MapVoteManager.Reset();

	// Both are freed on level end, so drop them before GameFrame can read them.
	g_pEntitySystem = nullptr;
	mmu::ResetGameRules();
}

KHook::Return<void> CS2RTVPlugin::Hook_GameFrame(IServerGameDLL *, bool /*simulating*/, bool /*bFirstTick*/, bool /*bLastTick*/)
{
	RTV_RegisterMapsCommand();

	CGlobalVars *globals = mmu::GetGameGlobals();
	if (!globals)
	{
		return {KHook::Action::Ignore};
	}

	float curtime = globals->curtime;
	mmu::http::DrainMainThread();
	g_Timers.Process(curtime);

	// Before the end-of-map check, so no vote opens in the intermission.
	if (CCSGameRules *rules = mmu::FindGameRules(); rules && rules->IsMatchEnded())
	{
		g_MapVoteManager.OnMatchEnded();
	}

	g_RTVManager.OnGameFrame();

	return {KHook::Action::Ignore};
}

KHook::Return<void> CS2RTVPlugin::Hook_OnClientConnected(IServerGameClients *, CPlayerSlot slot, const char *pszName, uint64 xuid,
														 const char * /*pszNetworkID*/, const char * /*pszAddress*/, bool bFakePlayer)
{
	int s = slot.Get();
	g_RTVPlayerManager.OnClientConnected(s, pszName ? pszName : "", xuid, "", bFakePlayer);
	mmu::cvarquery::OnClientConnected(s, bFakePlayer);
	return {KHook::Action::Ignore};
}

KHook::Return<void> CS2RTVPlugin::Hook_ClientPutInServer(IServerGameClients *, CPlayerSlot slot, char const * /*pszName*/,
														 ClientPutInServerType_t /*type*/, uint64 /*xuid*/)
{
	g_RTVPlayerManager.OnClientPutInServer(slot.Get());
	return {KHook::Action::Ignore};
}

KHook::Return<void> CS2RTVPlugin::Hook_ClientDisconnect(IServerGameClients *, CPlayerSlot slot, ENetworkDisconnectionReason reason,
														const char * /*pszName*/, uint64 /*xuid*/, const char * /*pszNetworkID*/)
{
	int s = slot.Get();
	g_RTVManager.OnPlayerDisconnect(s);
	g_MapVoteManager.OnPlayerDisconnect(s);
	g_NominateManager.OnPlayerDisconnect(s);
	g_RTVPlayerManager.OnClientDisconnect(s);
	mmu::cvarquery::OnClientDisconnect(s);

	// A map change or shutdown drops everyone at once, and each departure would otherwise count toward starting a vote.
	bool serverLeaving = reason == NETWORK_DISCONNECT_SHUTDOWN || reason == NETWORK_DISCONNECT_LOOPSHUTDOWN || reason == NETWORK_DISCONNECT_EXITING
						 || reason == NETWORK_DISCONNECT_RECONNECTION || reason == NETWORK_DISCONNECT_LOOP_LEVELLOAD_ACTIVATE;
	if (serverLeaving)
	{
		return {KHook::Action::Ignore};
	}
	if (g_RTVPlayerManager.GetHumanPlayerCount() <= 0)
	{
		g_MapVoteManager.OnServerEmpty();
		return {KHook::Action::Ignore};
	}
	g_RTVManager.RecheckThreshold();
	return {KHook::Action::Ignore};
}

// Connected and put in server. A client that isn't yet can't legitimately chat, so its commands don't count either.
static bool RTV_PlayerReady(int slot)
{
	const PlayerInfo *player = g_RTVPlayerManager.Get(slot);
	return player && player->inGame;
}

// The value of a one-key command like !nominate, typed bare or as key=, "" when left out.
// False after telling the player what was wrong.
static bool RTV_MainArg(int slot, const std::string &line, const char *key, std::string &value)
{
	mmu::Args args;
	std::string what;
	switch (mmu::ParseArgs(line, {{{key}}, key}, args, &what))
	{
		case mmu::ArgError::None:
			value = args.GetOr(key, "");
			return true;
		case mmu::ArgError::UnknownKey:
			RTV_PrintToChatT(slot, "Unknown key %s=.", what.c_str());
			return false;
		default:
			RTV_PrintToChatT(slot, "A quote is left open.");
			return false;
	}
}

// False after telling the player.
static bool RTV_Allowed(int slot, const char *command, const std::string &permission = "")
{
	uint32_t flag = permission.empty() ? 0 : ParseAdminFlagName(permission);
	if (g_RTVAdmin.CanUseCommand(slot, command, flag))
	{
		return true;
	}
	RTV_PrintToChatT(slot, "You don't have permission to use this command.");
	return false;
}

static void RTV_CmdRtv(int slot, const std::string & /*argLine*/)
{
	if (RTV_Allowed(slot, "rtv"))
	{
		g_RTVManager.CommandHandler(slot);
	}
}

static void RTV_CmdNominate(int slot, const std::string &argLine)
{
	std::string map;
	if (RTV_Allowed(slot, "nominate", g_RTVConfig.permissions.nominate) && RTV_MainArg(slot, argLine, "map", map))
	{
		g_NominateManager.CommandNominate(slot, map.c_str());
	}
}

static void RTV_CmdListMaps(int slot, const std::string & /*argLine*/)
{
	if (RTV_Allowed(slot, "maps"))
	{
		g_NominateManager.CommandMaps(slot);
	}
}

// From maplist.txt it cancels a running vote or a scheduled change, so it is admin-only.
static void RTV_CmdReloadMaps(int slot, const std::string & /*argLine*/)
{
	if (RTV_Allowed(slot, "reloadmaps", g_RTVConfig.permissions.admin))
	{
		RTV_ReloadMaps(slot);
	}
}

static void RTV_CmdExtend(int slot, const std::string &argLine)
{
	std::string arg;
	if (!RTV_Allowed(slot, "extend", g_RTVConfig.permissions.extend) || !RTV_MainArg(slot, argLine, "time", arg))
	{
		return;
	}

	const ExtendCfg &cfg = g_RTVConfig.extend;
	if (!cfg.enabled)
	{
		RTV_PrintToChatT(slot, "Map extending is disabled.");
		return;
	}

	// 0 or left out: the configured step.
	int minutes = atoi(arg.c_str());
	if (minutes <= 0)
	{
		minutes = cfg.minutes;
	}

	if (g_MapVoteManager.IsChangeScheduled())
	{
		RTV_PrintToChatT(slot, "A map change is already scheduled.");
		return;
	}

	// The ballot could still pick a map, making the extension moot.
	if (g_MapVoteManager.IsVoteActive())
	{
		RTV_PrintToChatT(slot, "A vote is already in progress.");
		return;
	}

	if (g_RTVTimeLimit.ExtendLimitReached())
	{
		RTV_PrintToChatT(slot, "The map has reached its extension limit.");
		return;
	}

	if (g_RTVTimeLimit.GetSource() == LimitSource::None)
	{
		RTV_PrintToChatT(slot, "This map has no time limit to extend.");
		return;
	}

	ExtendResult res = g_RTVTimeLimit.Extend(minutes);
	RTV_AnnounceExtend(res);

	if (res.applied)
	{
		g_RTVManager.OnMapExtended();
	}
}

static void RTV_CmdVote(int slot, const std::string & /*argLine*/)
{
	if (RTV_Allowed(slot, "vote"))
	{
		g_MapVoteManager.CommandVote(slot);
	}
}

static void RTV_CmdRevote(int slot, const std::string & /*argLine*/)
{
	if (RTV_Allowed(slot, "revote"))
	{
		g_MapVoteManager.CommandRevote(slot);
	}
}

static void RTV_CmdReloadRtv(int slot, const std::string & /*argLine*/)
{
	if (!RTV_Allowed(slot, "reloadrtv", g_RTVConfig.permissions.admin))
	{
		return;
	}

	if (RTV_ReloadConfig())
	{
		g_RTVTimeLimit.ApplyRoundTimeCap();
		RTV_PrintToChatT(slot, "RTV config reloaded.");
	}
	else
	{
		RTV_PrintToChatT(slot, "Failed to reload RTV config.");
	}
}

using RTVCommandFn = void (*)(int slot, const std::string &argLine);

struct RTVChatCommand
{
	const char *name;
	const char *alias;
	RTVCommandFn run;
};

// clang-format off
static const RTVChatCommand s_chatCommands[] = {
	{"rtv", nullptr, RTV_CmdRtv},
	{"nominate", "nom", RTV_CmdNominate},
	{"maps", "listmaps", RTV_CmdListMaps},
	{"reloadmaps", nullptr, RTV_CmdReloadMaps},
	{"extend", nullptr, RTV_CmdExtend},
	{"vote", nullptr, RTV_CmdVote},
	{"revote", nullptr, RTV_CmdRevote},
	{"reloadrtv", nullptr, RTV_CmdReloadRtv},
};
// clang-format on

// False when the name is not one of ours.
static bool RTV_RunChatCommand(int slot, const mmu::ChatCommand &chatCmd)
{
	for (const RTVChatCommand &command : s_chatCommands)
	{
		if (chatCmd.name == command.name || (command.alias && chatCmd.name == command.alias))
		{
			command.run(slot, chatCmd.argLine);
			return true;
		}
	}
	return false;
}

KHook::Return<void> CS2RTVPlugin::Hook_DispatchConCommand(ICvar *, ConCommandRef cmd, const CCommandContext &ctx, const CCommand &args)
{
	int slot = mmu::SaySlot(cmd, ctx);
	if (slot < 0)
	{
		return {KHook::Action::Ignore};
	}

	if (!RTV_PlayerReady(slot))
	{
		return {KHook::Action::Ignore};
	}

	const char *rawMsg = args.ArgS(); // everything after the command name
	if (!rawMsg || !rawMsg[0])
	{
		return {KHook::Action::Ignore};
	}

	std::string msg = mmu::StripSayQuotes(rawMsg);

	mmu::ChatCommand chatCmd;
	if (!mmu::ParseChatCommand(msg, g_RTVConfig.general.commandPrefix, g_RTVConfig.general.silentCommandPrefix, chatCmd)
		|| !RTV_RunChatCommand(slot, chatCmd))
	{
		return {KHook::Action::Ignore};
	}

	// Normal prefix: message stays visible in chat. Silent prefix: suppress it.
	return {chatCmd.silent ? KHook::Action::Supersede : KHook::Action::Ignore};
}

// Client-executable, so a client that isn't put in server yet can reach these the same way it could reach chat.
// playerOnly: the server console has no vote or nomination of its own to cast.
static void RTV_RunFromConsole(const CCommandContext &context, const CCommand &args, RTVCommandFn run, bool playerOnly = false)
{
	int slot = context.GetPlayerSlot().Get();
	if (slot < 0 && playerOnly)
	{
		RTV_PrintToChatT(slot, "This command is for players only.");
		return;
	}
	if (slot < 0 || RTV_PlayerReady(slot))
	{
		run(slot, args.ArgS());
	}
}

CON_COMMAND_F(mm_rtv, "Rock the vote for a map change", FCVAR_RELEASE | FCVAR_CLIENT_CAN_EXECUTE)
{
	RTV_RunFromConsole(context, args, RTV_CmdRtv, true);
}

CON_COMMAND_F(mm_nominate, "Nominate a map for the next vote", FCVAR_RELEASE | FCVAR_CLIENT_CAN_EXECUTE)
{
	RTV_RunFromConsole(context, args, RTV_CmdNominate, true);
}

// Not a CON_COMMAND: mm-cs2admin holds mm_maps until it hears of us, which is after our Load.
static ConCommand *s_mapsCommand = nullptr;

static void RTV_MapsConsoleCommand(const CCommandContext &context, const CCommand &args)
{
	RTV_RunFromConsole(context, args, RTV_CmdListMaps);
}

static void RTV_RegisterMapsCommand()
{
	if (!s_mapsCommand)
	{
		s_mapsCommand =
			new ConCommand("mm_maps", RTV_MapsConsoleCommand, "List available maps to your console", FCVAR_RELEASE | FCVAR_CLIENT_CAN_EXECUTE);
	}
}

static void RTV_UnregisterMapsCommand()
{
	if (s_mapsCommand)
	{
		// Metamod tracks commands created after META_CONVAR_REGISTER and walks them again at plugin unload.
		g_SMAPI->UnregisterConCommand(g_PLAPI, s_mapsCommand);
		delete s_mapsCommand;
		s_mapsCommand = nullptr;
	}
}

CON_COMMAND_F(mm_reloadmaps, "Reload the map list", FCVAR_RELEASE | FCVAR_CLIENT_CAN_EXECUTE)
{
	RTV_RunFromConsole(context, args, RTV_CmdReloadMaps);
}

CON_COMMAND_F(mm_vote, "Open the ballot of an active map vote", FCVAR_RELEASE | FCVAR_CLIENT_CAN_EXECUTE)
{
	RTV_RunFromConsole(context, args, RTV_CmdVote, true);
}

CON_COMMAND_F(mm_revote, "Change your vote in an active map vote", FCVAR_RELEASE | FCVAR_CLIENT_CAN_EXECUTE)
{
	RTV_RunFromConsole(context, args, RTV_CmdRevote, true);
}

CON_COMMAND_F(mm_extend, "Admin: extend the current map's time limit", FCVAR_RELEASE | FCVAR_CLIENT_CAN_EXECUTE)
{
	RTV_RunFromConsole(context, args, RTV_CmdExtend);
}

CON_COMMAND_F(mm_rtv_reload, "Admin: reload cs2rtv config from disk", FCVAR_RELEASE | FCVAR_CLIENT_CAN_EXECUTE)
{
	RTV_RunFromConsole(context, args, RTV_CmdReloadRtv);
}

CON_COMMAND_F(mm_rtv_status, "Print the plugin's state for debugging", FCVAR_RELEASE)
{
	MMU_LOG_INFO("Version %s. Bridges: menus %d, admin %d, whitelist %d. Map vote enabled %d, %d options, %d s.\n", PLUGIN_FULL_VERSION,
				 g_RTVMenus.Available(), g_RTVAdmin.Available(), RTV_WhitelistBridge_Available(), g_RTVConfig.mapvote.enabled,
				 g_RTVConfig.mapvote.options, g_RTVConfig.mapvote.voteDuration);

	int workshop = 0;
	int installed = 0;
	for (const MapEntry &e : g_MapLister.GetMaps())
	{
		if (e.isWorkshop)
		{
			workshop++;
			installed += mmu::workshop::IsReady(std::strtoull(e.workshopId.c_str(), nullptr, 10)) ? 1 : 0;
		}
	}
	const char *source = g_MapLister.UsesFileExtras() ? "CS2KZ API + maplist.txt" : g_MapLister.UsesApiPool() ? "CS2KZ API" : "maplist.txt";
	const char *state = g_MapLister.PoolPending() ? "pending" : g_MapLister.ApiPending() ? "API pending, maplist.txt only" : "ready";
	MMU_LOG_INFO("Pool: %s, %s, %d maps, %d workshop of which %d on disk.\n", source, state, static_cast<int>(g_MapLister.GetMaps().size()), workshop,
				 installed);

	std::string noms;
	for (const std::string &n : g_NominateManager.GetNominations())
	{
		noms += " " + n;
	}
	MMU_LOG_INFO("Nominations:%s.\n", noms.empty() ? " none" : noms.c_str());

	MMU_LOG_INFO("Players: %d human, %d eligible.\n", g_RTVPlayerManager.GetHumanPlayerCount(), g_RTVPlayerManager.GetEligiblePlayerCount());
	for (int slot = 0; slot < MAXPLAYERS; slot++)
	{
		const PlayerInfo *p = g_RTVPlayerManager.Get(slot);
		if (p)
		{
			MMU_LOG_INFO("  slot %d %s %llu: in game %d, bot %d, team %d, eligible %d, rtv %d\n", slot, g_RTVPlayerManager.DisplayName(slot),
						 static_cast<unsigned long long>(p->steamid64), p->inGame, p->fakePlayer, RTVPlayerManager::GetTeam(slot),
						 g_RTVPlayerManager.IsEligible(slot), g_RTVManager.HasVoted(slot));
		}
	}

	g_RTVManager.PrintStatus();
	g_MapVoteManager.PrintStatus();
	g_RTVTimeLimit.PrintStatus();
}

CON_COMMAND_F(mm_rtv_version, "Print the plugin version", FCVAR_RELEASE)
{
	MMU_LOG_INFO("Plugin version %s, interfaces %s and %s.\n", PLUGIN_FULL_VERSION, CS2RTV_INTERFACE, CS2RTV_FORWARDS_INTERFACE);
}
