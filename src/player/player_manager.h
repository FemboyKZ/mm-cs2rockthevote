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
	// (spec excluded if general.includeSpectator = false).
	int GetEligiblePlayerCount() const;
	bool IsEligible(int slot) const;

	// From the controller, 0 without one. 1=spec, 2=T, 3=CT.
	static int GetTeam(int slot);

	// False for spectators and dead players alike, both are observers on the client.
	bool IsAlive(int slot);
};

extern RTVPlayerManager g_RTVPlayerManager;

#endif // _INCLUDE_RTV_PLAYER_MANAGER_H_
