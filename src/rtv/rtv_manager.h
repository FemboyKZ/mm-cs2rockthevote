#ifndef _INCLUDE_RTV_RTV_MANAGER_H_
#define _INCLUDE_RTV_RTV_MANAGER_H_

#include "src/common.h"
#include "src/timers/timer_system.h"

#include <unordered_set>

// The !rtv petition. Whether a vote runs is MapVoteManager's to say, whether a change is scheduled MapChanger's.
class RTVManager
{
public:
	// Called when a new map loads
	void OnMapStart();

	// Called when a player disconnects
	void OnPlayerDisconnect(int slot);

	// Handle !rtv from a player slot. Opens the ballot when a vote is already running.
	void CommandHandler(int slot);

	// Rechecks the threshold while spectators are left out, which a team change can cross unannounced.
	void OnGameFrame();

	// A leaving player lowers the required count, which can complete a petition nobody else will push over the line.
	// Call after the player manager has dropped the leaving player.
	void RecheckThreshold();

	// The vote ended with no result, or an RTV vote was refused: the petition starts over after the cooldown.
	void OnVoteEndedNoVotes();

	void PrintStatus() const;

	// Eligible voters only.
	int GetVoteCount() const;

	bool HasVoted(int slot) const
	{
		return m_votes.count(slot) > 0;
	}

	// Number of !rtv votes required to trigger the vote,
	// computed from the current eligible player count.
	int GetVotesNeeded() const;

private:
	std::unordered_set<int> m_votes;
	float m_cooldownExpireTime = 0.0f;
	float m_mapStartTime = 0.0f;
	float m_nextRecheckTime = 0.0f;

	bool IsThresholdReached() const;
	void StartRtvVote();
	void StartReminderTimer();
	void StopReminderTimer();
	int m_reminderTimerId = INVALID_TIMER;
};

extern RTVManager g_RTVManager;

#endif // _INCLUDE_RTV_RTV_MANAGER_H_
