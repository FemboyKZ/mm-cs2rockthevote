#ifndef _INCLUDE_RTV_RTV_MANAGER_H_
#define _INCLUDE_RTV_RTV_MANAGER_H_

#include "src/common.h"
#include "src/timers/timer_system.h"

#include <unordered_set>

// The !rtv petition and the end-of-map trigger. Whether a vote runs or a change is scheduled is MapVoteManager's to say.
class RTVManager
{
public:
	// Called when a new map loads
	void OnMapStart();

	// Called when a player disconnects
	void OnPlayerDisconnect(int slot);

	// Handle !rtv from a player slot. Opens the ballot when a vote is already running.
	void CommandHandler(int slot);

	// The end-of-map vote, and the threshold while spectators are left out, which a team change can cross unannounced.
	void OnGameFrame();

	// A leaving player lowers the required count, which can complete a petition nobody else will push over the line.
	// Call after the player manager has dropped the leaving player.
	void RecheckThreshold();

	// The vote ended with no result, or an RTV vote was refused: the petition starts over after the cooldown.
	void OnVoteEndedNoVotes();

	// An admin cancelled a running vote or a scheduled change.
	// Every gate goes back to where it was before the vote, including the end-of-map latch,
	// otherwise the map has no way left to end.
	void OnVoteCancelled();

	// Re-arm the end-of-map vote after an extension.
	// Stays latched when the extension was shorter than EndOfMapVote.TriggerTime, which would re-fire at once.
	void OnMapExtended();

	void PrintStatus() const;

	// Undoes our mp_endmatch_votenextmap 0.
	void RestoreBuiltinVote();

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
	bool m_endOfMapVoteTriggered = false;
	// Retries go unannounced.
	bool m_endOfMapVoteRefused = false;
	bool m_builtinVoteOff = false;
	float m_nextEomCheckTime = 0.0f;
	float m_nextRecheckTime = 0.0f;

	int RequiredVotes(int eligibleCount) const;
	bool IsThresholdReached(int eligibleCount) const;
	void CheckEndOfMapVote();
	void StartRtvVote();
	void StartReminderTimer();
	void StopReminderTimer();
	int m_reminderTimerId = INVALID_TIMER;
};

extern RTVManager g_RTVManager;

#endif // _INCLUDE_RTV_RTV_MANAGER_H_
