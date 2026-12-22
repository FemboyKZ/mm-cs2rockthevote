#ifndef _INCLUDE_RTV_MAP_CHANGE_H_
#define _INCLUDE_RTV_MAP_CHANGE_H_

// The current map, and the change to a vote's winner: download, delay, retry and giving it back when it fails.

#include "game/workshop.h"
#include "src/maplist/map_entry.h"
#include "src/timers/timer_system.h"

#include <string>
#include <unordered_set>
#include <vector>

class MapChanger
{
public:
	void OnMapStart(const char *currentMap);

	// Level shutdown: reads the workshop id while the map is mounted, then resets.
	void OnMapEnd();

	void OnUnload();

	void Schedule(const MapEntry &entry, int delaySecs);

	// Skips what is left of the delay. A download still running is waited for.
	void ChangeNow();

	void Cancel();

	bool IsScheduled() const
	{
		return m_scheduled;
	}

	bool IsDownloading() const
	{
		return m_pendingDownload.Active();
	}

	// Clean name of the map currently running.
	const char *GetCurrentMap() const
	{
		return m_currentMap.c_str();
	}

	// Also by workshop id: an entry looked up on Steam is named by its page title.
	bool IsCurrentMap(const MapEntry &entry) const;

	bool IsRecent(const MapEntry &entry) const;

	bool HasFailed(const MapEntry &entry) const
	{
		return m_failedMaps.count(entry.mapName) > 0;
	}

	void PrintStatus() const;

private:
	bool m_scheduled = false;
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

	std::unordered_set<std::string> m_failedMaps;
	// Newest last.
	std::vector<RecentMap> m_recentMaps;
	// The name the change put in nextlevel (else the winner's clean name), so a cancel can take the backstop back down.
	std::string m_scheduledMap;

	int m_changeTimerId = INVALID_TIMER;
	int m_failureTimerId = INVALID_TIMER; // detects if map change never fires
	int m_downloadTimerId = INVALID_TIMER;
	bool m_downloadReady = false;
	mmu::workshop::PendingDownload m_pendingDownload;

	// Total tries, so one retry before the map goes back to the players.
	static constexpr int kMaxChangeAttempts = 2;
	static constexpr int kChangeTimeout = 30; // seconds a try gets
	int m_attempts = 0;

	// mp_match_restart_delay from before HoldIntermission, -1 when it is untouched.
	int m_savedRestartDelay = -1;
	// The engine changes map itself once the delay is over, which a download can outlast.
	void HoldIntermission();
	void ReleaseIntermission();

	void Reset();
	// host_workshop_map on an addon that isn't on disk drops the server onto the "error" map,
	// so an absent winner is downloaded first and only then loaded.
	void BeginMapChange(const MapEntry &entry);
	void WaitForWorkshopMap(const MapEntry &entry);
	// Gives the change back when the map's name cannot go into a console command.
	void ChangeMap(const MapEntry &entry);
	void ArmChangeFailureTimer(const MapEntry &entry);
	// Hands the map back to the players rather than leaving a change half-scheduled.
	void GiveBackChange(const MapEntry &failed);
};

extern MapChanger g_MapChanger;

#endif // _INCLUDE_RTV_MAP_CHANGE_H_
