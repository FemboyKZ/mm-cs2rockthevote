#ifndef _INCLUDE_RTV_PLAYER_MANAGER_H_
#define _INCLUDE_RTV_PLAYER_MANAGER_H_

#include "src/common.h"
#include "game/players.h"
#include <string>

using PlayerInfo = mmu::Player;

class RTVPlayerManager : public mmu::Players<PlayerInfo>
{
public:
	// Name for announcements. Never null.
	const char *DisplayName(int slot);

	// Number of connected, non-fake human players
	int GetHumanPlayerCount() const;

	// Number of connected non-fake players eligible to vote
	// (spec and players without a team excluded if general.includeSpectator = false, and with mm-cs2whitelist loaded everyone not whitelisted).
	int GetEligiblePlayerCount() const;
	bool IsEligible(int slot) const;

	// From the controller, 0 without one. 1=spec, 2=T, 3=CT.
	static int GetTeam(int slot);

	// False for spectators and dead players alike, both are observers on the client.
	bool IsAlive(int slot);

	// For a reply that outlives the request: the slot may since be empty, reused, or on the next map.
	struct Caller
	{
		int slot = -1;
		uint64_t steamid64 = 0;
		uint32_t mapSerial = 0;
	};

	Caller CallerOf(int slot) const;
	bool StillPresent(const Caller &caller) const;

	void OnMapStart()
	{
		m_mapSerial++;
	}

private:
	uint32_t m_mapSerial = 0;
};

extern RTVPlayerManager g_RTVPlayerManager;

#endif // _INCLUDE_RTV_PLAYER_MANAGER_H_
