#include "map_change.h"
#include "map_vote.h"
#include "src/common.h"
#include "src/config/config.h"
#include "src/timers/timer_system.h"
#include "src/utils/print_utils.h"
#include "utils/log.h"

#include <filesystem/ifilesystem.h>

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <utility>

MapChanger g_MapChanger;

// The id in ".../workshop/content/730/<id>/...", "" for any other path.
static std::string WorkshopIdInPath(std::string path)
{
	static const char kRoot[] = "/workshop/content/730/";
	std::replace(path.begin(), path.end(), '\\', '/');
	size_t at = path.find(kRoot);
	if (at == std::string::npos)
	{
		return "";
	}
	at += sizeof(kRoot) - 1;
	return path.substr(at, path.find_first_not_of("0123456789", at) - at);
}

// From where the map is mounted, as cs2kz-metamod does. Leaves id alone when the file is not found.
static void ReadMountedWorkshopId(const char *mapName, std::string &id)
{
	char file[512];
	g_SMAPI->PathFormat(file, sizeof(file), "maps/%s.vpk", mapName);
	CUtlVector<CUtlString> paths;
	g_pFullFileSystem->FindFileAbsoluteList(paths, file, "GAME");
	if (paths.Count() > 0)
	{
		id = WorkshopIdInPath(paths[0].Get());
	}
}

// The name goes into a console command, so it must not be able to carry another one.
static bool CommandSafe(const std::string &s)
{
	return !s.empty()
		   && std::all_of(s.begin(), s.end(), [](unsigned char c) { return std::isalnum(c) || c == '_' || c == '-' || c == '.' || c == '/'; });
}

// False when the map cannot be named in a command. `workshopId` gets the id, "" for a stock map.
static bool DoMapChange(const MapEntry &entry, std::string &workshopId)
{
	workshopId.clear();
	if (entry.isWorkshop && !entry.workshopId.empty())
	{
		if (!CommandSafe(entry.workshopId))
		{
			return false;
		}
		workshopId = entry.workshopId;
		mmu::ChangeToWorkshopMap(entry.workshopId);
		return true;
	}
	if (!CommandSafe(entry.mapName))
	{
		return false;
	}
	char cmd[256];
	snprintf(cmd, sizeof(cmd), "changelevel %s\n", entry.mapName.c_str());
	g_pEngine->ServerCommand(cmd);
	return true;
}

static CConVarRef<CUtlString> &NextLevelRef()
{
	static CConVarRef<CUtlString> ref("nextlevel");
	return ref;
}

static bool NextLevelUsable()
{
	return NextLevelRef().IsValidRef() && NextLevelRef().IsConVarDataAvailable();
}

// Backstop for a map ending on its own before our changelevel lands.
// A workshop map works only once the engine has hosted it, under the name it read from the addon.
// Returns the name set, "" for none.
static std::string SetNextLevel(const MapEntry &entry)
{
	if (!NextLevelUsable())
	{
		return "";
	}
	std::string name = entry.isWorkshop ? mmu::workshop::LoadedMapName(entry.FileId()) : entry.mapName;
	if (!name.empty())
	{
		NextLevelRef().Set(name.c_str());
	}
	return name;
}

// Drops the backstop once it can only do harm:
// the map we just landed on, since we change maps ourselves and the engine never consumes it, or a map the server has stopped going to.
static void ClearNextLevelIfNamed(const char *mapName)
{
	if (!mapName || !mapName[0] || !NextLevelUsable())
	{
		return;
	}
	const char *pending = NextLevelRef().Get().Get();
	if (pending && V_stricmp(pending, mapName) == 0)
	{
		NextLevelRef().Set("");
	}
}

void MapChanger::OnMapStart(const char *currentMap)
{
	Reset();
	m_failedMaps.clear();
	const std::string previous = std::exchange(m_currentMap, currentMap ? currentMap : "");
	if (!previous.empty() && previous != m_currentMap)
	{
		m_recentMaps.push_back({previous, m_currentWorkshopId});
		const size_t keep = static_cast<size_t>(std::max(g_RTVConfig.mapvote.excludeRecentMaps, 0));
		if (m_recentMaps.size() > keep)
		{
			m_recentMaps.erase(m_recentMaps.begin(), m_recentMaps.end() - keep);
		}
	}
	m_currentWorkshopId = std::exchange(m_changingToWorkshopId, std::string());
	m_workshopIdRead = false;
	ClearNextLevelIfNamed(m_currentMap.c_str());
}

void MapChanger::OnMapEnd()
{
	// A change made by someone else never told us the id.
	if (!m_currentMap.empty())
	{
		CurrentWorkshopId();
	}
	Reset();
}

void MapChanger::OnUnload()
{
	if (m_scheduled)
	{
		ClearNextLevelIfNamed(m_scheduledMap.c_str());
	}
	m_pendingDownload.Clear();
	ReleaseIntermission();
}

void MapChanger::Reset()
{
	ReleaseIntermission();
	m_scheduled = false;
	m_scheduledMap.clear();
	m_attempts = 0;
	g_Timers.KillTimer(m_changeTimerId);
	m_changeTimerId = INVALID_TIMER;
	g_Timers.KillTimer(m_failureTimerId);
	m_failureTimerId = INVALID_TIMER;
	g_Timers.KillTimer(m_downloadTimerId);
	m_downloadTimerId = INVALID_TIMER;
	m_pendingDownload.Clear();
}

void MapChanger::Cancel()
{
	if (m_scheduled)
	{
		ClearNextLevelIfNamed(m_scheduledMap.c_str());
	}
	Reset();
	// Else the next map change, whoever makes it, would be taken for this workshop map.
	m_changingToWorkshopId.clear();
}

void MapChanger::ChangeNow()
{
	g_Timers.FireNow(m_changeTimerId);
	HoldIntermission();
}

static CConVarRef<int> &RestartDelayRef()
{
	static CConVarRef<int> ref("mp_match_restart_delay");
	return ref;
}

void MapChanger::HoldIntermission()
{
	CConVarRef<int> &delay = RestartDelayRef();
	if (!g_MapVoteManager.IsMatchEnded() || !m_pendingDownload.Active() || !delay.IsValidRef() || !delay.IsConVarDataAvailable())
	{
		return;
	}
	const int needed = g_RTVConfig.mapvote.workshopDownloadTimeout + kMaxChangeAttempts * kChangeTimeout;
	if (m_savedRestartDelay < 0 && delay.Get() < needed)
	{
		m_savedRestartDelay = delay.Get();
		delay.Set(needed);
	}
}

void MapChanger::ReleaseIntermission()
{
	if (m_savedRestartDelay >= 0)
	{
		RestartDelayRef().Set(std::exchange(m_savedRestartDelay, -1));
	}
}

bool MapChanger::IsRecent(const MapEntry &entry) const
{
	const size_t keep = static_cast<size_t>(std::max(g_RTVConfig.mapvote.excludeRecentMaps, 0));
	return std::any_of(
		m_recentMaps.end() - std::min(keep, m_recentMaps.size()), m_recentMaps.end(), [&entry](const RecentMap &r)
		{ return V_stricmp(r.name.c_str(), entry.mapName.c_str()) == 0 || (!entry.workshopId.empty() && r.workshopId == entry.workshopId); });
}

bool MapChanger::IsCurrentMap(const MapEntry &entry) const
{
	if (V_stricmp(entry.mapName.c_str(), m_currentMap.c_str()) == 0)
	{
		return true;
	}
	return !entry.workshopId.empty() && entry.workshopId == CurrentWorkshopId();
}

const std::string &MapChanger::CurrentWorkshopId() const
{
	if (!m_workshopIdRead)
	{
		m_workshopIdRead = true;
		ReadMountedWorkshopId(m_currentMap.c_str(), m_currentWorkshopId);
	}
	return m_currentWorkshopId;
}

void MapChanger::Schedule(const MapEntry &entry, int delaySecs)
{
	m_scheduled = true;
	m_attempts = 0;

	// Covers the map ending on its own before the changelevel below lands,
	// and stops cs2kz-metamod filling nextlevel with the launch map instead of the winner.
	const std::string nextLevel = SetNextLevel(entry);
	m_scheduledMap = nextLevel.empty() ? entry.mapName : nextLevel;

	m_downloadReady = false;
	m_changeTimerId = g_Timers.CreateTimer(static_cast<float>(delaySecs), [this, entry]() { BeginMapChange(entry); });

	uint64_t fileId = entry.FileId();
	if (fileId != 0 && !mmu::workshop::IsReady(fileId))
	{
		WaitForWorkshopMap(entry);
	}
}

void MapChanger::BeginMapChange(const MapEntry &entry)
{
	m_changeTimerId = INVALID_TIMER;

	// The download changes map once it lands.
	if (m_pendingDownload.Active())
	{
		return;
	}

	uint64_t fileId = entry.FileId();

	if (fileId == 0 || m_downloadReady || mmu::workshop::IsReady(fileId))
	{
		ChangeMap(entry);
		return;
	}

	WaitForWorkshopMap(entry);
}

void MapChanger::ChangeMap(const MapEntry &entry)
{
	if (!DoMapChange(entry, m_changingToWorkshopId))
	{
		MMU_LOG_WARN("Not changing to '%s' (%s): the name cannot go into a console command.\n", entry.mapName.c_str(), entry.workshopId.c_str());
		RTV_ChatToAllT("%s could not be loaded. Staying on the current map.", entry.Name().c_str());
		GiveBackChange(entry);
		return;
	}
	ArmChangeFailureTimer(entry);
}

void MapChanger::WaitForWorkshopMap(const MapEntry &entry)
{
	uint64_t fileId = entry.FileId();

	// The wait is deliberate, so the failure timer must not call it a failed change.
	g_Timers.KillTimer(m_failureTimerId);
	m_failureTimerId = INVALID_TIMER;

	if (g_RTVConfig.mapvote.workshopDownloadTimeout <= 0)
	{
		MMU_LOG_WARN("Workshop map '%s' (%s) is not installed and waiting is disabled, abandoning the change.\n", entry.mapName.c_str(),
					 entry.workshopId.c_str());
		RTV_ChatToAllT("%s could not be downloaded. Staying on the current map.", entry.Name().c_str());
		GiveBackChange(entry);
		return;
	}

	// The download itself starts from the poll below, once Steam has confirmed the id is a CS2 map.
	if (!m_pendingDownload.Begin(fileId, static_cast<float>(g_RTVConfig.mapvote.workshopDownloadTimeout)))
	{
		MMU_LOG_WARN("Workshop map '%s' (%s) is not installed and no download could be started.\n", entry.mapName.c_str(), entry.workshopId.c_str());
		RTV_ChatToAllT("%s could not be downloaded. Staying on the current map.", entry.Name().c_str());
		GiveBackChange(entry);
		return;
	}

	HoldIntermission();

	MapEntry captured = entry;
	g_Timers.KillTimer(m_downloadTimerId);
	m_downloadTimerId = g_Timers.CreateTimer(
		1.0f,
		[this, captured, fileId]()
		{
			int percent = 0;

			switch (m_pendingDownload.Poll())
			{
				case mmu::workshop::PendingDownload::Status::Started:
					MMU_LOG_INFO("Downloading workshop map '%s' (%s) before changing.\n", captured.mapName.c_str(), captured.workshopId.c_str());
					RTV_ChatToAllT("Downloading %s, the map will change once it finishes.", captured.Name().c_str());
					break;
				case mmu::workshop::PendingDownload::Status::Rejected:
				case mmu::workshop::PendingDownload::Status::StartFailed:
				case mmu::workshop::PendingDownload::Status::DownloadFailed:
					g_Timers.KillTimer(m_downloadTimerId);
					m_downloadTimerId = INVALID_TIMER;
					MMU_LOG_WARN("Workshop map '%s' (%llu) is not a CS2 map Steam knows, or its download could not start or failed.\n",
								 captured.mapName.c_str(), static_cast<unsigned long long>(fileId));
					RTV_ChatToAllT("%s could not be downloaded. Staying on the current map.", captured.Name().c_str());
					GiveBackChange(captured);
					break;
				case mmu::workshop::PendingDownload::Status::Settled:
					g_Timers.KillTimer(m_downloadTimerId);
					m_downloadTimerId = INVALID_TIMER;
					// The delay timer changes map.
					if (m_changeTimerId != INVALID_TIMER)
					{
						m_downloadReady = true;
						break;
					}
					ChangeMap(captured);
					break;
				case mmu::workshop::PendingDownload::Status::TimedOut:
					g_Timers.KillTimer(m_downloadTimerId);
					m_downloadTimerId = INVALID_TIMER;
					MMU_LOG_WARN("Workshop map '%s' (%llu) did not download in time, staying on the current map.\n", captured.mapName.c_str(),
								 static_cast<unsigned long long>(fileId));
					RTV_ChatToAllT("%s could not be downloaded in time. Staying on the current map.", captured.Name().c_str());
					GiveBackChange(captured);
					break;
				case mmu::workshop::PendingDownload::Status::SteamWaiting:
					MMU_LOG_WARN("Workshop map '%s' (%llu) waits for the server to reach Steam again.\n", captured.mapName.c_str(),
								 static_cast<unsigned long long>(fileId));
					RTV_ChatToAllT("The server lost its connection to Steam, %s will download once it is back.", captured.Name().c_str());
					break;
				case mmu::workshop::PendingDownload::Status::SteamUnavailable:
					g_Timers.KillTimer(m_downloadTimerId);
					m_downloadTimerId = INVALID_TIMER;
					MMU_LOG_WARN("Workshop map '%s' (%llu) could not be downloaded, the server could not reach Steam.\n", captured.mapName.c_str(),
								 static_cast<unsigned long long>(fileId));
					RTV_ChatToAllT("%s could not be downloaded, the server has no connection to Steam. Staying on the current map.",
								   captured.Name().c_str());
					GiveBackChange(captured);
					break;
				case mmu::workshop::PendingDownload::Status::Announce:
					if (m_pendingDownload.Percent(percent))
					{
						RTV_ChatToAllT("Downloading %s... %d%%", captured.Name().c_str(), percent);
					}
					break;
				case mmu::workshop::PendingDownload::Status::Waiting:
				case mmu::workshop::PendingDownload::Status::Idle:
				case mmu::workshop::PendingDownload::Status::ChangeFailed:
					break;
			}
		},
		1.0f);
}

// Nominations stay, as after an admin cancel: the failed map is kept off the ballot by m_failedMaps.
void MapChanger::GiveBackChange(const MapEntry &failed)
{
	Cancel();
	m_failedMaps.insert(failed.mapName);
	g_MapVoteManager.OnChangeGivenBack();
}

// Fires when OnLevelInit hasn't arrived in time, meaning the change never took.
void MapChanger::ArmChangeFailureTimer(const MapEntry &entry)
{
	g_Timers.KillTimer(m_failureTimerId);
	m_failureTimerId = g_Timers.CreateTimer(
		static_cast<float>(kChangeTimeout),
		[this, entry]()
		{
			m_failureTimerId = INVALID_TIMER;
			if (!m_scheduled)
			{
				return;
			}

			// The engine is still fetching the map itself, which is not a failed change.
			if (entry.isWorkshop && mmu::workshop::IsRequestPending(entry.FileId()))
			{
				ArmChangeFailureTimer(entry);
				return;
			}

			// nextlevel misses workshop maps the engine has not hosted yet, so retry the command itself before giving the map back to the players.
			if (++m_attempts < kMaxChangeAttempts)
			{
				MMU_LOG_WARN("Map change to '%s' did not take, retrying (%d/%d).\n", entry.mapName.c_str(), m_attempts + 1, kMaxChangeAttempts);
				ChangeMap(entry);
				return;
			}

			MMU_LOG_WARN("Map change to '%s' failed %d time(s) - resetting vote state.\n", entry.mapName.c_str(), kMaxChangeAttempts);
			RTV_ChatToAllT("%s could not be loaded. Staying on the current map.", entry.Name().c_str());
			GiveBackChange(entry);
		});
}

void MapChanger::PrintStatus() const
{
	MMU_LOG_INFO("Map: %s, workshop id '%s' (mount read %d).\n", m_currentMap.c_str(), m_currentWorkshopId.c_str(), m_workshopIdRead);
	int percent = -1;
	m_pendingDownload.Percent(percent);
	MMU_LOG_INFO("Change: scheduled %d to '%s', attempt %d, timers change %d / failure %d / download %d, download busy %d (%d%%), ready %d.\n",
				 m_scheduled, m_scheduledMap.c_str(), m_attempts, m_changeTimerId, m_failureTimerId, m_downloadTimerId, m_pendingDownload.Busy(),
				 percent, m_downloadReady);
	std::string recent;
	for (const RecentMap &r : m_recentMaps)
	{
		recent += " " + r.name;
	}
	std::string failed;
	for (const std::string &f : m_failedMaps)
	{
		failed += " " + f;
	}
	MMU_LOG_INFO("Recent maps (oldest first):%s. Failed this map:%s.\n", recent.empty() ? " none" : recent.c_str(),
				 failed.empty() ? " none" : failed.c_str());
}
