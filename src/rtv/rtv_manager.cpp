#include "rtv_manager.h"
#include "src/config/config.h"
#include "src/maplist/map_lister.h"
#include "src/player/player_manager.h"
#include "src/timelimit/timelimit.h"
#include "src/timers/timer_system.h"
#include "src/utils/print_utils.h"
#include "src/vote/map_vote.h"
#include "src/whitelist/whitelist_bridge.h"
#include "utils/log.h"

#include <tier0/convar.h>

#include <algorithm>

RTVManager g_RTVManager;

static bool VoteUnderWay()
{
	return g_MapVoteManager.IsVoteActive() || g_MapVoteManager.IsChangeScheduled();
}

int RTVManager::RequiredVotes(int eligibleCount) const
{
	// Integer ceil: the double product rounded e.g. 25 at 28% up to 8.
	return (eligibleCount * g_RTVConfig.rtv.votePercentage + 99) / 100;
}

void RTVManager::OnMapStart()
{
	m_votes.clear();
	m_cooldownExpireTime = 0.0f;
	m_endOfMapVoteTriggered = false;
	m_endOfMapVoteRefused = false;
	m_nextEomCheckTime = 0.0f;
	m_nextRecheckTime = 0.0f;
	StopReminderTimer();

	m_mapStartTime = RTV_CurTime();

	g_RTVTimeLimit.OnMapStart(m_mapStartTime);
}

void RTVManager::OnPlayerDisconnect(int slot)
{
	m_votes.erase(slot);
}

void RTVManager::OnVoteEndedNoVotes()
{
	m_votes.clear();
	m_cooldownExpireTime = RTV_CurTime() + static_cast<float>(g_RTVConfig.rtv.cooldown);
}

void RTVManager::OnVoteCancelled()
{
	OnVoteEndedNoVotes();
	m_endOfMapVoteTriggered = false;
	m_endOfMapVoteRefused = false;
	m_nextEomCheckTime = 0.0f;
}

void RTVManager::OnMapExtended()
{
	float timeLeft = 0.0f;
	if (g_RTVTimeLimit.GetTimeLeftSeconds(timeLeft) && timeLeft > static_cast<float>(g_RTVConfig.endOfMapVote.triggerTime))
	{
		m_endOfMapVoteTriggered = false;
		m_endOfMapVoteRefused = false;
	}
	m_nextEomCheckTime = 0.0f;
}

int RTVManager::GetVoteCount() const
{
	return static_cast<int>(std::count_if(m_votes.begin(), m_votes.end(), [](int slot) { return g_RTVPlayerManager.IsEligible(slot); }));
}

bool RTVManager::IsThresholdReached(int eligibleCount) const
{
	return GetVoteCount() >= RequiredVotes(eligibleCount);
}

int RTVManager::GetVotesNeeded() const
{
	int eligible = std::max(g_RTVPlayerManager.GetEligiblePlayerCount(), 1);
	return RequiredVotes(eligible);
}

void RTVManager::StartRtvVote()
{
	StopReminderTimer();
	g_MapVoteManager.StartVote(true);
}

void RTVManager::CommandHandler(int slot)
{
	if (!mmu::ValidSlot(slot))
	{
		return;
	}

	const RtvCfg &cfg = g_RTVConfig.rtv;

	if (!cfg.enabled)
	{
		RTV_PrintToChatT(slot, "RTV is currently disabled.");
		return;
	}

	// Whitelist gate: when mm-cs2whitelist is loaded, only whitelisted players
	// may trigger RTV.  This prevents non-whitelisted joiners from spamming
	// !rtv during the brief window before the whitelist kick fires.
	if (!RTV_WhitelistBridge_IsPlayerAllowed(slot))
	{
		RTV_PrintToChatT(slot, "You must be whitelisted to use RTV.");
		return;
	}

	if (g_MapVoteManager.IsChangeScheduled())
	{
		RTV_PrintToChatT(slot, "A map change is already scheduled.");
		return;
	}

	if (g_MapVoteManager.IsVoteActive())
	{
		g_MapVoteManager.ShowVoteMenuToPlayer(slot);
		return;
	}

	// Left out of the player count, so their vote must not count either.
	if (!g_RTVPlayerManager.IsEligible(slot))
	{
		RTV_PrintToChatT(slot, "Spectators can't rock the vote.");
		return;
	}

	float curtime = RTV_CurTime();

	if (cfg.mapStartDelay > 0 && (curtime - m_mapStartTime) < cfg.mapStartDelay)
	{
		int secs = static_cast<int>(cfg.mapStartDelay - (curtime - m_mapStartTime));
		RTV_PrintToChatT(slot, "RTV is not available yet. Wait %d more second(s).", secs);
		return;
	}

	if (m_cooldownExpireTime > 0.0f && curtime < m_cooldownExpireTime)
	{
		int secs = static_cast<int>(m_cooldownExpireTime - curtime);
		RTV_PrintToChatT(slot, "RTV is on cooldown. Wait %d more second(s).", secs);
		return;
	}

	int eligible = std::max(g_RTVPlayerManager.GetEligiblePlayerCount(), 1);
	int required = RequiredVotes(eligible);

	if (HasVoted(slot))
	{
		int count = GetVoteCount();
		RTV_PrintToChatT(slot, "You already voted. (%d/%d needed)", count, required);

		if (IsThresholdReached(eligible))
		{
			// Should have started already. re-trigger just in case
			StartRtvVote();
		}
		return;
	}

	m_votes.insert(slot);
	int count = GetVoteCount();

	const char *name = g_RTVPlayerManager.DisplayName(slot);

	RTV_ChatToAllT("%s wants to rock the vote. (%d/%d needed - type %crtv to vote)", name, count, required, g_RTVConfig.general.HintPrefix());

	if (IsThresholdReached(eligible))
	{
		RTV_ChatToAllT("RTV threshold reached! Starting vote...");
		StartRtvVote();
	}
	else
	{
		StartReminderTimer();
	}
}

void RTVManager::RecheckThreshold()
{
	// Votes only exist once the delay, cooldown and whitelist gates let them in, so those need no second look.
	if (!g_RTVConfig.rtv.enabled || m_votes.empty() || VoteUnderWay())
	{
		return;
	}

	int eligible = std::max(g_RTVPlayerManager.GetEligiblePlayerCount(), 1);
	if (!IsThresholdReached(eligible))
	{
		return;
	}

	RTV_ChatToAllT("RTV threshold reached! Starting vote...");
	StartRtvVote();
}

void RTVManager::OnGameFrame()
{
	// A pending pool would waste the once-per-map trigger.
	if (!g_MapLister.PoolPending())
	{
		CheckEndOfMapVote();
	}

	const float curtime = RTV_CurTime();
	if (!g_RTVConfig.general.includeSpectator && curtime >= m_nextRecheckTime)
	{
		m_nextRecheckTime = curtime + 1.0f;
		RecheckThreshold();
	}
}

static CConVarRef<bool> &BuiltinVoteRef()
{
	static CConVarRef<bool> ref("mp_endmatch_votenextmap");
	return ref;
}

void RTVManager::CheckEndOfMapVote()
{
	// Deliberately not gated on RtvCfg::enabled, since no petition is involved.
	const EndOfMapVoteCfg &cfg = g_RTVConfig.endOfMapVote;

	if (!cfg.enabled)
	{
		RestoreBuiltinVote();
		return;
	}

	// The engine's vote offers its mapgroup. Map configs can turn it back on.
	CConVarRef<bool> &builtinVote = BuiltinVoteRef();
	if (builtinVote.IsValidRef() && builtinVote.IsConVarDataAvailable() && builtinVote.Get())
	{
		builtinVote.Set(false);
		m_builtinVoteOff = true;
		MMU_LOG_INFO("Set mp_endmatch_votenextmap to 0, EndOfMapVote picks the next map.\n");
	}

	// Nothing to do if a vote already started, a change is queued, or we already
	// fired the end-of-map vote this map.
	if (m_endOfMapVoteTriggered || VoteUnderWay())
	{
		return;
	}

	// On an empty server the vote would end with "Nobody voted" and never fire again this map.
	if (g_RTVPlayerManager.GetHumanPlayerCount() <= 0)
	{
		return;
	}

	float curtime = RTV_CurTime();

	// Throttle: reading the convar + math every frame is wasteful. Once/sec is
	// plenty for a threshold measured in minutes.
	if (curtime < m_nextEomCheckTime)
	{
		return;
	}
	m_nextEomCheckTime = curtime + 1.0f;

	float timeLeft = 0.0f;
	if (!g_RTVTimeLimit.GetTimeLeftSeconds(timeLeft))
	{
		return;
	}

	if (timeLeft <= static_cast<float>(cfg.triggerTime))
	{
		// Retries stay quiet, else chat gets it every 30 s.
		const bool announce = !m_endOfMapVoteRefused;
		m_endOfMapVoteTriggered = true;
		if (announce)
		{
			RTV_ChatToAllT("Map is ending soon - starting the next-map vote...");
		}
		StopReminderTimer();
		g_MapVoteManager.StartVote(false, announce);
		// Refused, e.g. mm-cs2menus missing. Retry rather than give up for the map.
		m_endOfMapVoteRefused = !g_MapVoteManager.IsVoteActive();
		if (m_endOfMapVoteRefused)
		{
			m_endOfMapVoteTriggered = false;
			m_nextEomCheckTime = curtime + 30.0f;
		}
	}
}

void RTVManager::RestoreBuiltinVote()
{
	if (!m_builtinVoteOff)
	{
		return;
	}
	m_builtinVoteOff = false;
	CConVarRef<bool> &builtinVote = BuiltinVoteRef();
	if (builtinVote.IsValidRef() && builtinVote.IsConVarDataAvailable() && !builtinVote.Get())
	{
		builtinVote.Set(true);
		MMU_LOG_INFO("Set mp_endmatch_votenextmap back to 1.\n");
	}
}

void RTVManager::PrintStatus() const
{
	float curtime = RTV_CurTime();
	MMU_LOG_INFO("RTV: enabled %d, votes %d/%d, map age %.0f s, cooldown %.0f s, reminder timer %d.\n", g_RTVConfig.rtv.enabled, GetVoteCount(),
				 GetVotesNeeded(), curtime - m_mapStartTime, std::max(m_cooldownExpireTime - curtime, 0.0f), m_reminderTimerId);
	MMU_LOG_INFO("EndOfMapVote: enabled %d, trigger %d s, triggered %d, next check in %.0f s.\n", g_RTVConfig.endOfMapVote.enabled,
				 g_RTVConfig.endOfMapVote.triggerTime, m_endOfMapVoteTriggered, std::max(m_nextEomCheckTime - curtime, 0.0f));
}

void RTVManager::StartReminderTimer()
{
	StopReminderTimer();
	int interval = g_RTVConfig.rtv.reminderInterval;
	if (interval <= 0)
	{
		return;
	}

	m_reminderTimerId = g_Timers.CreateTimer(
		static_cast<float>(interval),
		[this]()
		{
			if (VoteUnderWay())
			{
				StopReminderTimer();
				return;
			}
			int eligible = std::max(g_RTVPlayerManager.GetEligiblePlayerCount(), 1);
			int required = RequiredVotes(eligible);
			int count = GetVoteCount();
			int need = std::max(required - count, 0);
			if (need > 0)
			{
				RTV_ChatToAllT("Type %crtv to vote for a map change. (%d more vote(s) needed)", g_RTVConfig.general.HintPrefix(), need);
			}
			else
			{
				StopReminderTimer();
			}
		},
		static_cast<float>(interval));
}

void RTVManager::StopReminderTimer()
{
	g_Timers.KillTimer(m_reminderTimerId);
	m_reminderTimerId = INVALID_TIMER;
}
