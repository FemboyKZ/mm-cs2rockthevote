#ifndef _INCLUDE_RTV_MAP_VOTE_H_
#define _INCLUDE_RTV_MAP_VOTE_H_

#include "game/workshop.h"

#include "src/common.h"
#include "src/maplist/map_lister.h"
#include "src/timers/timer_system.h"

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
	// Called when a map loads
	void OnMapStart(const char *currentMap);

	// Start a vote. isRTV=true adds a "Don't Change" option.
	// Uses nominations first, fills remainder with random maps.
	// announceRefusal false: refusals stay out of chat.
	void StartVote(bool isRTV, bool announceRefusal = true);

	// Returns whether a vote is currently in progress
	bool IsVoteActive() const
	{
		return m_voteActive;
	}

	// Returns whether a map change is already scheduled
	bool IsChangeScheduled() const
	{
		return m_changeScheduled;
	}

	// True if the current/most recent vote was an RTV vote (vs end-of-map).
	bool IsRTVVote() const
	{
		return m_isRTV;
	}

	// Clean name of the map currently running.
	const char *GetCurrentMap() const
	{
		return m_currentMap.c_str();
	}

	// Also by workshop id: an entry looked up on Steam is named by its page title.
	bool IsCurrentMap(const MapEntry &entry) const;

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

	// Level shutdown: reads the workshop id while the map is mounted, then resets.
	void OnMapEnd();

	// No menu calls as in Reset: mm-cs2menus may already be unloaded.
	void OnUnload();

	// The last player left. The server hibernates and GameFrame stops, so no timer runs until someone joins.
	void OnServerEmpty();

	// Admin cancel of a running vote or scheduled change.
	// Unlike Reset the map keeps running, so the RTV gates have to reopen with it.
	void CancelVote();

	// The engine changes map itself after mp_match_restart_delay, never to a workshop map.
	void OnMatchEnded();

	void PrintStatus() const;

private:
	bool m_voteActive = false;
	bool m_isRTV = false;
	bool m_changeScheduled = false;
	bool m_runoffActive = false;
	bool m_matchEnded = false;
	std::string m_currentMap;
	// Read from the mount on first use, the id this plugin changed to until then.
	mutable std::string m_currentWorkshopId;
	mutable bool m_workshopIdRead = false;
	const std::string &CurrentWorkshopId() const;
	// Becomes m_currentWorkshopId when the map loads.
	std::string m_changingToWorkshopId;

	struct RecentMap
	{
		std::string name;
		std::string workshopId;
	};

	// Failed changes this map, kept off the ballot.
	std::unordered_set<std::string> m_failedMaps;
	// Newest last.
	std::vector<RecentMap> m_recentMaps;
	// The name the change put in nextlevel (else the winner's clean name), so a cancel can take the backstop back down.
	std::string m_scheduledMap;
	std::vector<VoteOption> m_options;
	std::unordered_map<int, int> m_playerVotes; // slot -> option index, the only tally
	std::unordered_set<int> m_dismissed;        // closed the vote menu without voting

	// Timers
	int m_countdownTimerId = INVALID_TIMER;
	int m_changeTimerId = INVALID_TIMER;
	int m_reminderTimerId = INVALID_TIMER;
	int m_verifyTimerId = INVALID_TIMER;
	int m_failureTimerId = INVALID_TIMER; // detects if map change never fires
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
	void SendChoiceReminders();
	void StopBallot();
	void FinishVote();
	void StartRunoff(const std::vector<int> &tiedIndices);
	void ScheduleChange(const VoteOption &winner, int delaySecs);
	// Gives the change back when the map's name cannot go into a console command.
	void ChangeMap(const MapEntry &entry);
	void ArmChangeFailureTimer(const MapEntry &entry, float timeout);

	// host_workshop_map on an addon that isn't on disk drops the server onto the "error" map,
	// so an absent winner is downloaded first and only then loaded.
	void BeginMapChange(const MapEntry &entry);
	void WaitForWorkshopMap(const MapEntry &entry);
	// Hands the map back to the players rather than leaving a change half-scheduled.
	void GiveBackChange(const MapEntry &failed);

	int m_downloadTimerId = INVALID_TIMER;
	bool m_downloadReady = false;
	mmu::workshop::PendingDownload m_pendingDownload;

	// Total tries, so one retry before the map goes back to the players.
	static constexpr int kMaxChangeAttempts = 2;
	int m_changeAttempts = 0;

	// Choose random maps (excluding currentMap, off-list lookups and already-chosen ones)
	std::vector<const MapEntry *> PickRandomMaps(int count, const std::vector<std::string> &exclude) const;
	// Prefers maps on disk: a download would outlast the engine's change.
	const MapEntry *PickMatchEndMap() const;
};

extern MapVoteManager g_MapVoteManager;

#endif // _INCLUDE_RTV_MAP_VOTE_H_
