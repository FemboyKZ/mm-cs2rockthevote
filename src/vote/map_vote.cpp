#include "map_vote.h"
#include "utils/log.h"
#include "src/config/config.h"
#include "src/lang/translations.h"
#include "src/menu/menu_bridge.h"
#include "src/nominate/nominate.h"
#include "src/player/player_manager.h"
#include "src/rtv/rtv_manager.h"
#include "src/timelimit/timelimit.h"
#include "src/timers/timer_system.h"
#include "src/forwards/forwards.h"
#include "src/utils/print_utils.h"
#include "src/whitelist/whitelist_bridge.h"

#include <filesystem/ifilesystem.h>

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <limits>
#include <random>
#include <utility>

MapVoteManager g_MapVoteManager;

static std::default_random_engine g_rng(std::random_device {}());

static std::string s_changingToWorkshopId;

static constexpr float kMinVoteSeconds = 15.0f;

static std::string OptionLabel(int slot, const VoteOption &opt);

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

// False when the map cannot be named in a command.
static bool DoMapChange(const MapEntry &entry)
{
	s_changingToWorkshopId.clear();
	if (entry.isWorkshop && !entry.workshopId.empty())
	{
		if (!CommandSafe(entry.workshopId))
		{
			return false;
		}
		s_changingToWorkshopId = entry.workshopId;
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
	std::string name = entry.isWorkshop ? mmu::workshop::LoadedMapName(std::strtoull(entry.workshopId.c_str(), nullptr, 10)) : entry.mapName;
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

void MapVoteManager::OnMapStart(const char *currentMap)
{
	Reset();
	m_matchEnded = false;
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
	m_currentWorkshopId = std::exchange(s_changingToWorkshopId, std::string());
	m_workshopIdRead = false;
	ClearNextLevelIfNamed(m_currentMap.c_str());
}

bool MapVoteManager::IsCurrentMap(const MapEntry &entry) const
{
	if (entry.mapName == m_currentMap)
	{
		return true;
	}
	if (entry.workshopId.empty())
	{
		return false;
	}
	if (!m_workshopIdRead)
	{
		m_workshopIdRead = true;
		ReadMountedWorkshopId(m_currentMap.c_str(), m_currentWorkshopId);
	}
	return entry.workshopId == m_currentWorkshopId;
}

void MapVoteManager::Reset()
{
	m_voteActive = false;
	m_isRTV = false;
	m_changeScheduled = false;
	m_runoffActive = false;
	m_scheduledMap.clear();
	m_options.clear();
	m_playerVotes.clear();
	m_dismissed.clear();
	m_voteEndTime = 0.0f;
	m_changeAttempts = 0;

	g_Timers.KillTimer(m_countdownTimerId);
	m_countdownTimerId = -1;
	g_Timers.KillTimer(m_changeTimerId);
	m_changeTimerId = -1;
	g_Timers.KillTimer(m_reminderTimerId);
	m_reminderTimerId = -1;
	g_Timers.KillTimer(m_verifyTimerId);
	m_verifyTimerId = -1;
	g_Timers.KillTimer(m_failureTimerId);
	m_failureTimerId = -1;
	g_Timers.KillTimer(m_downloadTimerId);
	m_downloadTimerId = -1;
	m_pendingDownload.Clear();

	for (int i = 0; i < MAXPLAYERS; i++)
	{
		g_RTVMenus.CloseMenu(i);
		g_RTVMenus.HideNotice(i);
	}
}

void MapVoteManager::OnUnload()
{
	if (m_changeScheduled)
	{
		ClearNextLevelIfNamed(m_scheduledMap.c_str());
	}
	m_pendingDownload.Clear();
}

void MapVoteManager::OnServerEmpty()
{
	if (m_voteActive)
	{
		CancelVote();
		return;
	}
	// The delay was only for players to read the result.
	g_Timers.FireNow(m_changeTimerId);
}

void MapVoteManager::CancelVote()
{
	if (m_changeScheduled)
	{
		ClearNextLevelIfNamed(m_scheduledMap.c_str());
	}
	Reset();
	g_RTVManager.OnVoteCancelled();
}

void MapVoteManager::OnMatchEnded()
{
	if (m_matchEnded)
	{
		return;
	}
	m_matchEnded = true;

	if (m_changeScheduled)
	{
		g_Timers.FireNow(m_changeTimerId);
		return;
	}

	if (m_voteActive)
	{
		// Keeping or extending the map can no longer win, CountVotes drops their ballots.
		m_isRTV = false;
		FinishVote();
		return;
	}

	if (!g_RTVConfig.endOfMapVote.enabled || g_CS2RTVForwards.FireOnMapVoteStart(false))
	{
		return;
	}
	const MapEntry *entry = PickMatchEndMap();
	if (!entry)
	{
		return;
	}
	VoteOption winner;
	winner.entry = *entry;
	winner.label = g_MapLister.GetDisplayLabel(*entry);
	RTV_ChatToAllT("The map has ended. Changing to %s.", winner.label.c_str());
	ScheduleChange(winner, 0);
	if (m_changeScheduled)
	{
		g_CS2RTVForwards.FireOnMapChangeScheduled(entry->mapName.c_str(), 0);
	}
}

void MapVoteManager::PrintStatus() const
{
	CGlobalVars *globals = mmu::GetGameGlobals();
	float curtime = globals ? globals->curtime : 0.0f;
	MMU_LOG_INFO("Map: %s, workshop id '%s' (mount read %d), match ended %d.\n", m_currentMap.c_str(), m_currentWorkshopId.c_str(), m_workshopIdRead,
				 m_matchEnded);
	MMU_LOG_INFO("Vote: active %d, rtv %d, runoff %d, %.0f s left, %d ballot(s), %d dismissed.\n", m_voteActive, m_isRTV, m_runoffActive,
				 m_voteActive ? m_voteEndTime - curtime : 0.0f, static_cast<int>(m_playerVotes.size()), static_cast<int>(m_dismissed.size()));
	int total = 0;
	const std::vector<int> votes = CountVotes(total);
	for (size_t i = 0; i < m_options.size(); i++)
	{
		MMU_LOG_INFO("  option %s: %d vote(s)\n", OptionLabel(-1, m_options[i]).c_str(), votes[i]);
	}
	int percent = -1;
	m_pendingDownload.Percent(percent);
	MMU_LOG_INFO("Change: scheduled %d to '%s', attempt %d, timers change %d / failure %d / download %d, download busy %d (%d%%), ready %d.\n",
				 m_changeScheduled, m_scheduledMap.c_str(), m_changeAttempts, m_changeTimerId, m_failureTimerId, m_downloadTimerId,
				 m_pendingDownload.Busy(), percent, m_downloadReady);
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

const MapEntry *MapVoteManager::PickMatchEndMap() const
{
	auto maps = PickRandomMaps(std::numeric_limits<int>::max(), {m_currentMap});
	for (const MapEntry *e : maps)
	{
		if (!e->isWorkshop || mmu::workshop::IsReady(std::strtoull(e->workshopId.c_str(), nullptr, 10)))
		{
			return e;
		}
	}
	return maps.empty() ? nullptr : maps[0];
}

void MapVoteManager::StartVote(bool isRTV)
{
	if (m_voteActive || m_changeScheduled)
	{
		return;
	}

	// A refused petition would otherwise stay over the threshold and ask again every second.
	// The end-of-map vote retries on its own and leaves the petition alone.
	auto refuse = [isRTV](const char *phrase)
	{
		RTV_ChatToAllT(phrase);
		if (isRTV)
		{
			g_RTVManager.OnVoteEndedNoVotes();
		}
	};

	if (!g_RTVConfig.mapvote.enabled)
	{
		refuse("Map voting is currently disabled.");
		return;
	}

	// Nobody could cast a vote.
	if (!g_RTVMenus.Available())
	{
		refuse("Map voting needs the mm-cs2menus plugin.");
		return;
	}

	if (g_MapLister.PoolPending())
	{
		refuse("The map pool has not loaded yet, try again shortly.");
		return;
	}

	BuildOptions(g_NominateManager.GetNominations(), isRTV);
	if (m_options.empty())
	{
		refuse("Vote ended with no options.");
		return;
	}

	if (g_CS2RTVForwards.FireOnMapVoteStart(isRTV))
	{
		refuse("The map vote was blocked by another plugin.");
		return;
	}

	m_isRTV = isRTV;
	m_voteActive = true;
	m_playerVotes.clear();
	m_dismissed.clear();
	m_runoffActive = false;

	ArmVoteTimers();

	SendVoteMenuToAll();
	// Per viewer, only chat menus take typed numbers.
	for (int i = 0; i < MAXPLAYERS; i++)
	{
		PlayerInfo *pi = g_RTVPlayerManager.Get(i);
		if (pi && !pi->fakePlayer)
		{
			RTV_PrintToChatT(i, g_RTVMenus.UsesChatInput(i) ? "Map vote started! Type a number in chat to vote." : "Map vote started!");
		}
	}
}

void MapVoteManager::ArmVoteTimers()
{
	const MapVoteCfg &cfg = g_RTVConfig.mapvote;
	CGlobalVars *globals = mmu::GetGameGlobals();
	float duration = static_cast<float>(cfg.voteDuration);
	// End before the map does.
	float timeLeft = 0.0f;
	if (g_RTVTimeLimit.GetTimeLeftSeconds(timeLeft))
	{
		duration = std::min(duration, std::max(timeLeft - static_cast<float>(cfg.mapChangeDelay), kMinVoteSeconds));
	}
	m_voteEndTime = (globals ? globals->curtime : 0.0f) + duration;

	if (cfg.countdownInterval > 0)
	{
		float iv = static_cast<float>(cfg.countdownInterval);
		m_countdownTimerId = g_Timers.CreateTimer(
			iv,
			[this]()
			{
				if (!m_voteActive)
				{
					return;
				}
				CGlobalVars *g = mmu::GetGameGlobals();
				float now = g ? g->curtime : 0.0f;
				int secsLeft = static_cast<int>(m_voteEndTime - now);
				if (secsLeft > 0)
				{
					SendCountdownReminder(secsLeft);
				}
			},
			iv);
	}

	if (cfg.chatChoiceReminder && cfg.chatChoiceInterval > 0)
	{
		float iv = static_cast<float>(cfg.chatChoiceInterval);
		m_reminderTimerId = g_Timers.CreateTimer(iv, [this]() { SendChoiceReminders(); }, iv);
	}

	m_verifyTimerId = g_Timers.CreateTimer(duration, [this]() { FinishVote(); });
}

void MapVoteManager::BuildOptions(const std::vector<std::string> &nominations, bool includeNoChange)
{
	m_options.clear();
	int total = std::max(g_RTVConfig.mapvote.options, 1);

	std::vector<std::string> usedNames;
	usedNames.push_back(m_currentMap);

	for (const auto &nom : nominations)
	{
		if (static_cast<int>(m_options.size()) >= total)
		{
			break;
		}
		const MapEntry *e = g_MapLister.FindExact(nom);
		if (!e || m_failedMaps.count(e->mapName))
		{
			continue;
		}

		VoteOption opt;
		opt.entry = *e;
		opt.label = g_MapLister.GetDisplayLabel(*e);
		m_options.push_back(opt);
		usedNames.push_back(e->mapName);
	}

	int remaining = total - static_cast<int>(m_options.size());
	if (remaining > 0)
	{
		auto randoms = PickRandomMaps(remaining, usedNames);
		for (auto *e : randoms)
		{
			VoteOption opt;
			opt.entry = *e;
			opt.label = g_MapLister.GetDisplayLabel(*e);
			m_options.push_back(opt);
		}
	}

	// Only RTV votes get "Don't Change Map".
	// On an end-of-map vote it would win and the map would still die at the limit, so extending is the real choice.
	if (includeNoChange)
	{
		VoteOption opt;
		opt.kind = VoteOptionKind::NoChange;
		opt.label = "Don't Change Map";
		m_options.push_back(opt);
	}

	if (g_RTVTimeLimit.IsExtendAvailable())
	{
		// The convar max can leave less headroom than the configured step.
		int minutes = g_RTVConfig.extend.minutes;
		int headroom = g_RTVTimeLimit.GetHeadroomMinutes();
		if (headroom >= 0)
		{
			minutes = std::min(minutes, headroom);
		}

		if (minutes > 0)
		{
			VoteOption opt;
			opt.kind = VoteOptionKind::Extend;
			opt.label = "Extend Map (+%d min)";
			opt.extendMinutes = minutes;
			m_options.push_back(opt);
		}
	}
}

std::vector<const MapEntry *> MapVoteManager::PickRandomMaps(int count, const std::vector<std::string> &exclude) const
{
	const auto &allMaps = g_MapLister.GetMaps();
	std::vector<const MapEntry *> pool;
	std::vector<const MapEntry *> recent;
	const size_t keep = static_cast<size_t>(std::max(g_RTVConfig.mapvote.excludeRecentMaps, 0));
	const auto recentFrom = m_recentMaps.end() - std::min(keep, m_recentMaps.size());
	auto isRecent = [&](const MapEntry &e)
	{
		return std::any_of(recentFrom, m_recentMaps.end(),
						   [&e](const RecentMap &r) { return r.name == e.mapName || (!e.workshopId.empty() && r.workshopId == e.workshopId); });
	};

	for (const auto &e : allMaps)
	{
		// An off-list lookup is a nominator's pick, never a random one.
		bool excluded = e.dynamic || IsCurrentMap(e) || m_failedMaps.count(e.mapName) > 0;
		for (const auto &ex : exclude)
		{
			if (e.mapName == ex || e.displayName == ex)
			{
				excluded = true;
				break;
			}
		}
		if (!excluded)
		{
			(isRecent(e) ? recent : pool).push_back(&e);
		}
	}

	std::shuffle(pool.begin(), pool.end(), g_rng);
	// Last, so they only fill a short ballot.
	std::shuffle(recent.begin(), recent.end(), g_rng);
	pool.insert(pool.end(), recent.begin(), recent.end());
	if (static_cast<int>(pool.size()) > count)
	{
		pool.resize(count);
	}

	return pool;
}

void MapVoteManager::SendVoteMenuToAll()
{
	for (int i = 0; i < MAXPLAYERS; i++)
	{
		if (CanVote(i))
		{
			PromptPlayer(i);
		}
	}
}

bool MapVoteManager::CanVote(int slot, bool tell) const
{
	// Left out of the player count, as for !rtv, so their ballot must not count either.
	if (!g_RTVPlayerManager.IsEligible(slot))
	{
		const PlayerInfo *pi = g_RTVPlayerManager.Get(slot);
		if (tell && pi && pi->inGame && !pi->fakePlayer)
		{
			RTV_PrintToChatT(slot, "Spectators can't vote.");
		}
		return false;
	}
	if (!RTV_WhitelistBridge_IsPlayerAllowed(slot))
	{
		if (tell)
		{
			RTV_PrintToChatT(slot, "You must be whitelisted to use RTV.");
		}
		return false;
	}
	return true;
}

std::vector<int> MapVoteManager::CountVotes(int &total) const
{
	std::vector<int> votes(m_options.size(), 0);
	total = 0;
	for (const auto &[slot, index] : m_playerVotes)
	{
		// Once the match has ended, keeping or extending the map can no longer win.
		if (!CanVote(slot) || (m_matchEnded && m_options[index].kind != VoteOptionKind::Map))
		{
			continue;
		}
		votes[index]++;
		total++;
	}
	return votes;
}

// The no-change and extend options carry a phrase key as their label, so translate them per viewer.
// Real map options use their language-neutral display name.
static std::string OptionLabel(int slot, const VoteOption &opt)
{
	if (opt.kind == VoteOptionKind::Map)
	{
		return opt.label;
	}
	std::string label = RTV_Translate(slot, opt.label.c_str());
	if (opt.kind == VoteOptionKind::Extend)
	{
		char extendLabel[128];
		snprintf(extendLabel, sizeof(extendLabel), label.c_str(), opt.extendMinutes);
		label = extendLabel;
	}
	return label;
}

void MapVoteManager::AnnounceBallot(const char *phrase, int voter, const VoteOption &opt) const
{
	const char *name = g_RTVPlayerManager.DisplayName(voter);
	// The console copy, in the server's language.
	RTV_PrintToChatT(-1, phrase, name, OptionLabel(-1, opt).c_str());
	for (int i = 0; i < MAXPLAYERS; i++)
	{
		const PlayerInfo *pi = g_RTVPlayerManager.Get(i);
		if (pi && !pi->fakePlayer)
		{
			RTV_PrintToChatT(i, phrase, name, OptionLabel(i, opt).c_str());
		}
	}
}

void MapVoteManager::PromptPlayer(int slot)
{
	if (!ShowVoteNotice(slot))
	{
		ShowVoteMenuToPlayer(slot, true);
	}
}

bool MapVoteManager::ShowVoteNotice(int slot)
{
	if (!g_RTVConfig.mapvote.voteNotice)
	{
		return false;
	}
	// An observer's client sends spec_next for Mouse1 instead of IN_ATTACK, so the notice's click would never arrive.
	if (!g_RTVPlayerManager.IsAlive(slot))
	{
		g_RTVMenus.HideNotice(slot);
		return false;
	}

	CGlobalVars *globals = mmu::GetGameGlobals();
	float curtime = globals ? globals->curtime : 0.0f;

	std::string text;
	auto hintT = [slot](const char *key)
	{
		char buf[160];
		snprintf(buf, sizeof(buf), RTV_Translate(slot, key).c_str(), g_RTVConfig.general.HintPrefix());
		return std::string(buf);
	};
	std::string hint = hintT("Type %cvote in chat, or hold TAB and click.");
	auto it = m_playerVotes.find(slot);
	if (it != m_playerVotes.end())
	{
		char vote[160];
		snprintf(vote, sizeof(vote), RTV_Translate(slot, "Your vote: %s").c_str(), OptionLabel(slot, m_options[it->second]).c_str());
		text = vote;
		hint = g_RTVConfig.mapvote.revoteEnabled ? hintT("Type %crevote in chat to change it.") : "";
	}
	// A notice without time left would never go away.
	return g_RTVMenus.ShowNotice(slot, RTV_Translate(slot, "Vote for next map"), text, hint, std::max(m_voteEndTime - curtime, 1.0f),
								 [this](int s) { ShowVoteMenuToPlayer(s); });
}

void MapVoteManager::ShowVoteMenuToPlayer(int slot, bool quiet)
{
	if (!m_voteActive || !CanVote(slot, !quiet))
	{
		return;
	}

	CGlobalVars *globals = mmu::GetGameGlobals();
	float curtime = globals ? globals->curtime : 0.0f;

	RTVMenuDef def;
	def.quiet = quiet;
	def.title = RTV_Translate(slot, "Vote for next map");
	def.duration = std::max(m_voteEndTime - curtime, 5.0f);
	def.exitButton = true;
	def.closeOnSelect = true;
	def.onExit = [this](int s) { m_dismissed.insert(s); };
	m_dismissed.erase(slot);

	// A panorama viewer gets the tiers in columns, as in the map list.
	def.table = g_RTVMenus.UsesPanorama(slot);
	const int tierCells = g_MapLister.TierCells();
	if (def.table)
	{
		bool classic = false;
		bool vanilla = false;
		MapLister::TierModes(classic, vanilla);
		def.columns.push_back({RTV_Translate(slot, "Map"), 0, 0});
		if (classic)
		{
			def.columns.push_back({"CKZ", tierCells, 0});
		}
		if (vanilla)
		{
			def.columns.push_back({"VNL", tierCells, 0});
		}
	}

	for (int i = 0; i < static_cast<int>(m_options.size()); i++)
	{
		const VoteOption &opt = m_options[i];
		bool alreadyVoted = false;
		auto it = m_playerVotes.find(slot);
		if (it != m_playerVotes.end() && it->second == i)
		{
			alreadyVoted = true;
		}

		std::vector<std::string> cells;
		const bool mapRow = def.table && opt.kind == VoteOptionKind::Map;
		std::string optLabel = mapRow ? g_MapLister.GetNameAndCells(opt.entry, tierCells, cells) : OptionLabel(slot, opt);

		std::string label = alreadyVoted ? "\x04" + optLabel + " \x01" + RTV_Translate(slot, "[your vote]") : optLabel;

		int capturedIndex = i;
		def.AddItem(label,
					[this, capturedIndex](int playerSlot)
					{
						// The team can change while the menu is open.
						if (!m_voteActive || !CanVote(playerSlot, true))
						{
							return;
						}

						auto vit = m_playerVotes.find(playerSlot);
						if (vit != m_playerVotes.end())
						{
							// Reopening the menu with !rtv would otherwise let a voter change their pick freely.
							if (!g_RTVConfig.mapvote.revoteEnabled)
							{
								RTV_PrintToChatT(playerSlot, "Revoting is not enabled.");
								return;
							}
							// Toggle: clicking the same option removes the vote
							if (vit->second == capturedIndex)
							{
								m_playerVotes.erase(vit);
								AnnounceBallot("%s removed their vote for %s", playerSlot, m_options[capturedIndex]);
								ShowVoteNotice(playerSlot);
								return;
							}
							vit->second = capturedIndex;
						}
						else
						{
							m_playerVotes[playerSlot] = capturedIndex;
						}

						AnnounceBallot("%s voted for %s", playerSlot, m_options[capturedIndex]);
						ShowVoteNotice(playerSlot);

						// Auto-shorten: if all eligible players voted and >5s remain, end in 5s
						int eligible = std::max(g_RTVPlayerManager.GetEligiblePlayerCount(), 1);
						int cast = 0;
						CountVotes(cast);
						if (cast >= eligible)
						{
							CGlobalVars *g = mmu::GetGameGlobals();
							float now = g ? g->curtime : 0.0f;
							float timeLeft = m_voteEndTime - now;

							if (timeLeft > 5.0f)
							{
								// Shorten to 5 seconds
								m_voteEndTime = now + 5.0f;
								g_Timers.KillTimer(m_verifyTimerId);
								m_verifyTimerId = g_Timers.CreateTimer(5.0f, [this]() { FinishVote(); });
								RTV_ChatToAllT("All players voted! Vote ending in 5 second(s).");
								// The notices count down to the old end.
								for (int s = 0; s < MAXPLAYERS; s++)
								{
									if (CanVote(s))
									{
										ShowVoteNotice(s);
									}
								}
							}
						}
					});
		if (mapRow)
		{
			def.items.back().cells = std::move(cells);
			def.items.back().details = g_MapLister.GetTierDetails(opt.entry);
		}
	}

	g_RTVMenus.ShowMenu(slot, def);
}

void MapVoteManager::CommandRevote(int slot)
{
	if (!m_voteActive)
	{
		RTV_PrintToChatT(slot, "There is no vote in progress.");
		return;
	}
	if (!CanVote(slot, true))
	{
		return;
	}
	// Only changing a vote is gated. Non-voters can always reopen the menu.
	if (!g_RTVConfig.mapvote.revoteEnabled && m_playerVotes.count(slot))
	{
		RTV_PrintToChatT(slot, "Revoting is not enabled.");
		return;
	}

	if (m_playerVotes.erase(slot) > 0)
	{
		ShowVoteNotice(slot);
	}

	ShowVoteMenuToPlayer(slot);
}

void MapVoteManager::CommandVote(int slot)
{
	if (!m_voteActive)
	{
		RTV_PrintToChatT(slot, "There is no vote in progress.");
		return;
	}
	ShowVoteMenuToPlayer(slot);
}

void MapVoteManager::OnPlayerDisconnect(int slot)
{
	m_dismissed.erase(slot);
	m_playerVotes.erase(slot);
}

void MapVoteManager::SendCountdownReminder(int secsLeft)
{
	RTV_ChatToAllT("Map vote ends in %d second(s). Vote now!", secsLeft);
}

void MapVoteManager::SendChoiceReminders()
{
	if (!m_voteActive)
	{
		return;
	}
	for (int i = 0; i < MAXPLAYERS; i++)
	{
		if (!CanVote(i) || m_playerVotes.count(i))
		{
			continue;
		}
		// Closed on purpose, so nudge instead of forcing the menu back open.
		if (m_dismissed.count(i))
		{
			RTV_PrintToChatT(i, "You haven't voted yet. Type %crevote or %crtv to vote.", g_RTVConfig.general.HintPrefix(),
							 g_RTVConfig.general.HintPrefix());
		}
		else if (!g_RTVMenus.HasMenu(i))
		{
			PromptPlayer(i);
		}
	}
}

void MapVoteManager::FinishVote()
{
	if (!m_voteActive)
	{
		return;
	}

	m_voteActive = false;

	g_Timers.KillTimer(m_countdownTimerId);
	m_countdownTimerId = -1;
	g_Timers.KillTimer(m_reminderTimerId);
	m_reminderTimerId = -1;
	g_Timers.KillTimer(m_verifyTimerId);
	m_verifyTimerId = -1;

	for (int i = 0; i < MAXPLAYERS; i++)
	{
		g_RTVMenus.CloseMenu(i);
		g_RTVMenus.HideNotice(i);
	}

	if (m_options.empty())
	{
		RTV_ChatToAllT("Vote ended with no options.");
		g_RTVManager.OnVoteEndedNoVotes();
		return;
	}

	int total = 0;
	std::vector<int> votes = CountVotes(total);
	int maxVotes = *std::max_element(votes.begin(), votes.end());

	if (maxVotes == 0)
	{
		// An end-of-map vote must leave a next map.
		std::vector<int> maps;
		for (int i = 0; !m_isRTV && i < static_cast<int>(m_options.size()); i++)
		{
			if (m_options[i].kind == VoteOptionKind::Map)
			{
				maps.push_back(i);
			}
		}
		if (maps.empty())
		{
			RTV_ChatToAllT("Nobody voted. Map will not change.");
			g_RTVManager.OnVoteEndedNoVotes();
			return;
		}
		RTV_ChatToAllT("Nobody voted. Picking a map at random.");
		// The only option with a vote, so it wins below.
		votes[maps[std::uniform_int_distribution<size_t>(0, maps.size() - 1)(g_rng)]] = 1;
		maxVotes = 1;
	}

	std::vector<int> topIndices;
	for (int i = 0; i < static_cast<int>(m_options.size()); i++)
	{
		if (votes[i] == maxVotes)
		{
			topIndices.push_back(i);
		}
	}

	int minPct = g_RTVConfig.mapvote.minWinPercentage;
	if (minPct > 0 && topIndices.size() == 1 && !m_runoffActive && !m_matchEnded)
	{
		if (total > 0)
		{
			int pct = (maxVotes * 100) / total;
			if (pct < minPct && g_RTVConfig.mapvote.runoffEnabled)
			{
				// The leader alone would make a one-option runoff, so the runner-up joins it.
				// Below 100% some other option has votes, so a runner-up always exists.
				int secondVotes = 0;
				for (int v : votes)
				{
					if (v < maxVotes)
					{
						secondVotes = std::max(secondVotes, v);
					}
				}
				std::vector<int> runoffIndices = topIndices;
				for (int i = 0; i < static_cast<int>(m_options.size()); i++)
				{
					if (secondVotes > 0 && votes[i] == secondVotes)
					{
						runoffIndices.push_back(i);
					}
				}
				RTV_ChatToAllT("No map reached %d%% - starting runoff vote.", minPct);
				StartRunoff(runoffIndices);
				return;
			}
		}
	}

	if (topIndices.size() > 1)
	{
		if (!m_runoffActive && !m_matchEnded && g_RTVConfig.mapvote.runoffEnabled)
		{
			RTV_ChatToAllT("Tie! Starting runoff vote with the tied maps.");
			StartRunoff(topIndices);
			return;
		}
		if (m_isRTV)
		{
			RTV_ChatToAllT("Tie! The map will NOT be changed.");
			g_RTVManager.OnVoteEndedNoVotes();
			return;
		}
		RTV_ChatToAllT("Tie! Picking one of the tied options at random.");
		topIndices = {topIndices[std::uniform_int_distribution<size_t>(0, topIndices.size() - 1)(g_rng)]};
	}

	int winnerIndex = topIndices[0];

	const VoteOption &winner = m_options[winnerIndex];

	if (winner.kind == VoteOptionKind::Extend)
	{
		ApplyExtendWin(winner.extendMinutes);
		return;
	}

	if (winner.kind == VoteOptionKind::NoChange || winner.entry.mapName.empty())
	{
		RTV_ChatToAllT("The map will NOT be changed.");
		g_RTVManager.OnVoteEndedNoVotes();
		return;
	}

	int delaySecs = m_matchEnded ? 0 : g_RTVConfig.mapvote.mapChangeDelay;
	RTV_ChatToAllT("%s won the vote! Map changing in %d second(s).", winner.label.c_str(), delaySecs);

	// Scheduled first, so a CancelVote from a forward takes effect. It clears m_options, hence the copies.
	const std::string winnerMap = winner.entry.mapName;
	const bool isRTV = m_isRTV;
	ScheduleChange(winner, delaySecs);

	g_CS2RTVForwards.FireOnMapVoteEnd(winnerMap.c_str(), isRTV);
	if (m_changeScheduled)
	{
		g_CS2RTVForwards.FireOnMapChangeScheduled(winnerMap.c_str(), delaySecs);
	}
}

// By value, not by option ref: the failure path restarts the vote, clearing m_options.
void MapVoteManager::ApplyExtendWin(int minutes)
{
	ExtendResult res = g_RTVTimeLimit.Extend(minutes);
	RTV_AnnounceExtend(res);

	g_RTVManager.OnVoteEndedNoVotes();

	if (res.applied)
	{
		g_RTVManager.OnMapExtended();
		return;
	}

	// The cap moved between building the option and the vote ending,
	// so the map still needs somewhere to go.
	RTV_ChatToAllT("Map is ending soon - starting the next-map vote...");
	StartVote(false);
}

void MapVoteManager::StartRunoff(const std::vector<int> &tiedIndices)
{
	std::vector<VoteOption> runoffOpts;
	for (int idx : tiedIndices)
	{
		runoffOpts.push_back(m_options[idx]);
	}
	m_options = std::move(runoffOpts);
	m_playerVotes.clear();
	m_dismissed.clear();
	m_runoffActive = true;
	m_voteActive = true;
	ArmVoteTimers();

	RTV_ChatToAllT("Runoff vote started!");
	SendVoteMenuToAll();
}

void MapVoteManager::ScheduleChange(const VoteOption &winner, int delaySecs)
{
	m_changeScheduled = true;
	m_changeAttempts = 0;

	MapEntry captured = winner.entry;

	// Covers the map ending on its own before the changelevel below lands,
	// and stops cs2kz-metamod filling nextlevel with the launch map instead of the winner.
	const std::string nextLevel = SetNextLevel(captured);
	m_scheduledMap = nextLevel.empty() ? captured.mapName : nextLevel;

	m_downloadReady = false;
	m_changeTimerId = g_Timers.CreateTimer(static_cast<float>(delaySecs), [this, captured]() { BeginMapChange(captured); });

	uint64_t fileId = captured.isWorkshop ? std::strtoull(captured.workshopId.c_str(), nullptr, 10) : 0;
	if (fileId != 0 && !mmu::workshop::IsReady(fileId))
	{
		WaitForWorkshopMap(captured);
	}
}

static const char *MapLabel(const MapEntry &entry)
{
	return entry.displayName.empty() ? entry.mapName.c_str() : entry.displayName.c_str();
}

void MapVoteManager::BeginMapChange(const MapEntry &entry)
{
	m_changeTimerId = -1;

	// The download changes map once it lands.
	if (m_pendingDownload.Active())
	{
		return;
	}

	uint64_t fileId = entry.isWorkshop ? std::strtoull(entry.workshopId.c_str(), nullptr, 10) : 0;

	if (fileId == 0 || m_downloadReady || mmu::workshop::IsReady(fileId))
	{
		ChangeMap(entry);
		return;
	}

	WaitForWorkshopMap(entry);
}

void MapVoteManager::ChangeMap(const MapEntry &entry)
{
	if (!DoMapChange(entry))
	{
		MMU_LOG_WARN("Not changing to '%s' (%s): the name cannot go into a console command.\n", entry.mapName.c_str(), entry.workshopId.c_str());
		RTV_ChatToAllT("%s could not be loaded. Staying on the current map.", MapLabel(entry));
		GiveBackChange(entry);
		return;
	}
	ArmChangeFailureTimer(entry, 30.0f);
}

bool MapVoteManager::WaitForWorkshopMap(const MapEntry &entry)
{
	uint64_t fileId = std::strtoull(entry.workshopId.c_str(), nullptr, 10);

	// The wait is deliberate, so the failure timer must not call it a failed change.
	g_Timers.KillTimer(m_failureTimerId);
	m_failureTimerId = -1;

	if (g_RTVConfig.mapvote.workshopDownloadTimeout <= 0)
	{
		MMU_LOG_WARN("Workshop map '%s' (%s) is not installed and waiting is disabled, abandoning the change.\n", entry.mapName.c_str(),
					 entry.workshopId.c_str());
		RTV_ChatToAllT("%s could not be downloaded. Staying on the current map.", MapLabel(entry));
		GiveBackChange(entry);
		return false;
	}

	// The download itself starts from the poll below, once Steam has confirmed the id is a CS2 map.
	if (!m_pendingDownload.Begin(fileId, static_cast<float>(g_RTVConfig.mapvote.workshopDownloadTimeout)))
	{
		MMU_LOG_WARN("Workshop map '%s' (%s) is not installed and no download could be started.\n", entry.mapName.c_str(), entry.workshopId.c_str());
		RTV_ChatToAllT("%s could not be downloaded. Staying on the current map.", MapLabel(entry));
		GiveBackChange(entry);
		return false;
	}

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
					RTV_ChatToAllT("Downloading %s, the map will change once it finishes.", MapLabel(captured));
					break;
				case mmu::workshop::PendingDownload::Status::Rejected:
				case mmu::workshop::PendingDownload::Status::StartFailed:
				case mmu::workshop::PendingDownload::Status::DownloadFailed:
					g_Timers.KillTimer(m_downloadTimerId);
					m_downloadTimerId = -1;
					MMU_LOG_WARN("Workshop map '%s' (%llu) is not a CS2 map Steam knows, or its download could not start or failed.\n",
								 captured.mapName.c_str(), static_cast<unsigned long long>(fileId));
					RTV_ChatToAllT("%s could not be downloaded. Staying on the current map.", MapLabel(captured));
					GiveBackChange(captured);
					break;
				case mmu::workshop::PendingDownload::Status::Settled:
					g_Timers.KillTimer(m_downloadTimerId);
					m_downloadTimerId = -1;
					// The delay timer changes map.
					if (m_changeTimerId != -1)
					{
						m_downloadReady = true;
						break;
					}
					ChangeMap(captured);
					break;
				case mmu::workshop::PendingDownload::Status::TimedOut:
					g_Timers.KillTimer(m_downloadTimerId);
					m_downloadTimerId = -1;
					MMU_LOG_WARN("Workshop map '%s' (%llu) did not download in time, staying on the current map.\n", captured.mapName.c_str(),
								 static_cast<unsigned long long>(fileId));
					RTV_ChatToAllT("%s could not be downloaded in time. Staying on the current map.", MapLabel(captured));
					GiveBackChange(captured);
					break;
				case mmu::workshop::PendingDownload::Status::SteamWaiting:
					MMU_LOG_WARN("Workshop map '%s' (%llu) waits for the server to reach Steam again.\n", captured.mapName.c_str(),
								 static_cast<unsigned long long>(fileId));
					RTV_ChatToAllT("The server lost its connection to Steam, %s will download once it is back.", MapLabel(captured));
					break;
				case mmu::workshop::PendingDownload::Status::SteamUnavailable:
					g_Timers.KillTimer(m_downloadTimerId);
					m_downloadTimerId = -1;
					MMU_LOG_WARN("Workshop map '%s' (%llu) could not be downloaded, the server could not reach Steam.\n", captured.mapName.c_str(),
								 static_cast<unsigned long long>(fileId));
					RTV_ChatToAllT("%s could not be downloaded, the server has no connection to Steam. Staying on the current map.",
								   MapLabel(captured));
					GiveBackChange(captured);
					break;
				case mmu::workshop::PendingDownload::Status::Announce:
					if (m_pendingDownload.Percent(percent))
					{
						RTV_ChatToAllT("Downloading %s... %d%%", MapLabel(captured), percent);
					}
					break;
				case mmu::workshop::PendingDownload::Status::Waiting:
				case mmu::workshop::PendingDownload::Status::Idle:
				case mmu::workshop::PendingDownload::Status::ChangeFailed:
					break;
			}
		},
		1.0f);
	return true;
}

// Nominations stay, as after an admin cancel: the failed map is kept off the ballot by m_failedMaps.
void MapVoteManager::GiveBackChange(const MapEntry &failed)
{
	g_Timers.KillTimer(m_changeTimerId);
	m_changeTimerId = -1;
	g_Timers.KillTimer(m_downloadTimerId);
	m_downloadTimerId = -1;
	m_pendingDownload.Clear();
	g_Timers.KillTimer(m_failureTimerId);
	m_failureTimerId = -1;

	ClearNextLevelIfNamed(m_scheduledMap.c_str());
	m_scheduledMap.clear();
	// Else the next map change, whoever makes it, would be taken for this workshop map.
	s_changingToWorkshopId.clear();

	m_failedMaps.insert(failed.mapName);
	m_changeScheduled = false;
	m_voteActive = false;
	// Also re-arms the end-of-map vote.
	g_RTVManager.OnVoteCancelled();
}

// Fires when OnLevelInit hasn't arrived in time, meaning the change never took.
void MapVoteManager::ArmChangeFailureTimer(const MapEntry &entry, float timeout)
{
	g_Timers.KillTimer(m_failureTimerId);
	m_failureTimerId = g_Timers.CreateTimer(
		timeout,
		[this, entry]()
		{
			m_failureTimerId = -1;
			if (!m_changeScheduled)
			{
				return;
			}

			// The engine is still fetching the map itself, which is not a failed change.
			if (entry.isWorkshop && mmu::workshop::IsRequestPending(std::strtoull(entry.workshopId.c_str(), nullptr, 10)))
			{
				ArmChangeFailureTimer(entry, 30.0f);
				return;
			}

			// nextlevel misses workshop maps the engine has not hosted yet, so retry the command itself before giving the map back to the players.
			if (++m_changeAttempts < kMaxChangeAttempts)
			{
				MMU_LOG_WARN("Map change to '%s' did not take, retrying (%d/%d).\n", entry.mapName.c_str(), m_changeAttempts + 1, kMaxChangeAttempts);
				ChangeMap(entry);
				return;
			}

			MMU_LOG_WARN("Map change to '%s' failed %d time(s) - resetting vote state.\n", entry.mapName.c_str(), kMaxChangeAttempts);
			RTV_ChatToAllT("%s could not be loaded. Staying on the current map.", MapLabel(entry));
			GiveBackChange(entry);
		});
}
