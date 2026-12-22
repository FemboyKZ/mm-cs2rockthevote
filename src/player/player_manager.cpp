#include "player_manager.h"
#include "src/config/config.h"
#include "src/whitelist/whitelist_bridge.h"
#include "sdk/entity/ccsplayercontroller.h"

RTVPlayerManager g_RTVPlayerManager;

const char *RTVPlayerManager::DisplayName(int slot)
{
	// Live from the controller, the stored connect-time name misses a rename.
	CCSPlayerController *controller = CCSPlayerController::FromSlot(slot);
	const char *live = controller ? controller->GetPlayerName() : nullptr;
	if (live && *live)
	{
		return live;
	}
	PlayerInfo *p = Get(slot);
	return (p && !p->name.empty()) ? p->name.c_str() : "Unknown";
}

int RTVPlayerManager::GetHumanPlayerCount() const
{
	return Count([](const PlayerInfo &p) { return p.inGame && !p.fakePlayer; });
}

int RTVPlayerManager::GetTeam(int slot)
{
	CCSPlayerController *controller = CCSPlayerController::FromSlot(slot);
	return controller ? controller->m_iTeamNum() : 0;
}

bool RTVPlayerManager::IsEligible(int slot) const
{
	const PlayerInfo *p = Get(slot);
	if (!p || !p->inGame || p->fakePlayer)
	{
		return false;
	}

	// Read live rather than tracking team changes, the controller is the only source that cannot go stale.
	return g_RTVConfig.general.includeSpectator || GetTeam(slot) > CS_TEAM_SPECTATOR;
}

bool RTVPlayerManager::IsAlive(int slot)
{
	CCSPlayerController *controller = CCSPlayerController::FromSlot(slot);
	return controller && controller->m_bPawnIsAlive();
}

int RTVPlayerManager::GetEligiblePlayerCount() const
{
	int count = 0;
	for (int slot = 0; slot < MAXPLAYERS; slot++)
	{
		count += IsEligible(slot) && g_RTVWhitelist.IsPlayerAllowed(slot) ? 1 : 0;
	}
	return count;
}

RTVPlayerManager::Caller RTVPlayerManager::CallerOf(int slot) const
{
	const PlayerInfo *pi = Get(slot);
	return {slot, pi ? pi->steamid64 : 0, m_mapSerial};
}

bool RTVPlayerManager::StillPresent(const Caller &caller) const
{
	if (caller.mapSerial != m_mapSerial)
	{
		return false;
	}
	const PlayerInfo *pi = Get(caller.slot);
	return pi && pi->steamid64 == caller.steamid64;
}
