#ifndef _INCLUDE_RTV_MAP_VOTE_H_
#define _INCLUDE_RTV_MAP_VOTE_H_

#include "src/common.h"
#include "src/maplist/map_entry.h"
#include "src/menu/menu_bridge.h"
#include "src/timers/timer_system.h"

#include <array>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

enum class VoteOptionKind
{
	Map,
	NoChange,
	Extend,
};

struct VoteOption
{
	// A copy, since a dynamic map added mid-vote can reallocate the map list under a pointer.
	MapEntry entry; // set only for Map options
	VoteOptionKind kind = VoteOptionKind::Map;
	std::string label; // map display name, or a phrase key for the other kinds
	int extendMinutes = 0;
};

class MapVoteManager
{
public:
	void OnMapStart();

	// Start a vote. isRTV=true adds a "Don't Change" option.
	// Uses nominations first, fills remainder with random maps.
	// announceRefusal false: refusals stay out of chat.
	void StartVote(bool isRTV, bool announceRefusal = true);

	// Returns whether a vote is currently in progress
	bool IsVoteActive() const
	{
		return m_voteActive;
	}

	// True if the current/most recent vote was an RTV vote (vs end-of-map).
	bool IsRTVVote() const
	{
		return m_isRTV;
	}

	// Installed if it is a stock map, not dead on the Workshop, and no change to it failed this map.
	static bool IsPlayable(const MapEntry &entry);

	// Re-open the vote menu for a player (e.g. they typed !rtv while vote runs)
	void ShowVoteMenuToPlayer(int slot, bool quiet = false);

	// Eligible and, with mm-cs2whitelist loaded, whitelisted. `tell` says why not.
	bool CanVote(int slot, bool tell = false) const;

	void CommandVote(int slot);

	// Handle !revote command
	void CommandRevote(int slot);

	// Called from RTV on player disconnect to free their vote
	void OnPlayerDisconnect(int slot);

	// Force end any in-progress vote and reset (map end)
	void Reset();

	// The last player left. The server hibernates and GameFrame stops, so no timer runs until someone joins.
	void OnServerEmpty();

	// Admin cancel of a running vote or scheduled change.
	// Unlike Reset the map keeps running, so the RTV gates have to reopen with it.
	void CancelVote();

	// A scheduled change was dropped: the petition and the end-of-map vote start over.
	void OnChangeGivenBack();

	void EndIfAllVoted();

	// The engine changes map itself after mp_match_restart_delay, never to a workshop map.
	void OnMatchEnded();

	bool IsMatchEnded() const
	{
		return m_matchEnded;
	}

	// A match can restart on the same map.
	void OnMatchLive();

	void PrintStatus() const;

private:
	bool m_voteActive = false;
	bool m_isRTV = false;
	bool m_runoffActive = false;
	bool m_matchEnded = false;
	std::vector<VoteOption> m_options;
	std::unordered_map<int, int> m_playerVotes; // slot -> option index, the only tally
	std::unordered_set<int> m_dismissed;        // closed the vote menu without voting
	std::unordered_set<int> m_prompted;         // had the ballot or the notice
	std::array<MenuHandle, MAXPLAYERS> m_ballotMenus {};

	// Timers
	int m_countdownTimerId = INVALID_TIMER;
	int m_reminderTimerId = INVALID_TIMER;
	int m_verifyTimerId = INVALID_TIMER;
	float m_voteEndTime = 0.0f;

	void BuildOptions(const std::vector<std::string> &nominations, bool includeNoChange);
	// Per option, the ballots of players who can still vote. `total` gets their sum.
	std::vector<int> CountVotes(int &total) const;
	// Per recipient, since the no-change and extend labels are phrase keys.
	void AnnounceBallot(const char *phrase, int voter, const VoteOption &opt) const;
	void ArmVoteTimers();
	void ApplyExtendWin(int minutes);
	void SendVoteMenuToAll();
	// The ballot, or the notice with VoteNotice on.
	void PromptPlayer(int slot);
	// False for a player who gets no notice.
	bool ShowVoteNotice(int slot);
	void SendCountdownReminder(int secsLeft);
	void SendChoiceReminders(bool remind);
	void CastVote(int slot, int index);
	void StopBallot();
	void FinishVote();
	void StartRunoff(const std::vector<int> &tiedIndices);
	// Choose random maps (excluding the current one, off-list lookups and already-chosen ones)
	std::vector<const MapEntry *> PickRandomMaps(int count, const std::vector<std::string> &exclude) const;
	// Prefers maps on disk: a download would outlast the engine's change.
	const MapEntry *PickMatchEndMap() const;
};

extern MapVoteManager g_MapVoteManager;

#endif // _INCLUDE_RTV_MAP_VOTE_H_
