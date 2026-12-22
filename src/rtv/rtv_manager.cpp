#include "rtv_manager.h"
#include "src/common.h"
#include "src/config/config.h"
#include "src/player/player_manager.h"
#include "src/timers/timer_system.h"
#include "src/utils/print_utils.h"
#include "src/vote/map_change.h"
#include "src/vote/map_vote.h"
#include "src/whitelist/whitelist_bridge.h"
#include "utils/log.h"

#include <algorithm>
#include <cmath>

RTVManager g_RTVManager;

static bool VoteUnderWay()
{
	return g_MapVoteManager.IsVoteActive() || g_MapChanger.IsScheduled();
}

void RTVManager::OnMapStart()
{
	m_votes.clear();
	m_cooldownExpireTime = 0.0f;
	m_nextRecheckTime = 0.0f;
	StopReminderTimer();

	m_mapStartTime = RTV_CurTime();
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

int RTVManager::GetVoteCount() const
{
	return static_cast<int>(std::count_if(m_votes.begin(), m_votes.end(), [](int slot) { return g_RTVPlayerManager.IsEligible(slot); }));
}

int RTVManager::GetVotesNeeded() const
{
	const int eligible = std::max(g_RTVPlayerManager.GetEligiblePlayerCount(), 1);
	// Integer ceil: the double product rounded e.g. 25 at 28% up to 8.
	return (eligible * g_RTVConfig.rtv.votePercentage + 99) / 100;
}

bool RTVManager::IsThresholdReached() const
{
	return GetVoteCount() >= GetVotesNeeded();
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
	if (!g_RTVWhitelist.IsPlayerAllowed(slot))
	{
		RTV_PrintToChatT(slot, "You must be whitelisted to use RTV.");
		return;
	}

	if (g_MapChanger.IsScheduled())
	{
		RTV_PrintToChatT(slot, "A map change is already scheduled.");
		return;
	}

	if (g_MapVoteManager.IsVoteActive())
	{
		g_MapVoteManager.ShowVoteMenuToPlayer(slot);
		return;
	}

	if (!g_RTVConfig.mapvote.enabled)
	{
		RTV_PrintToChatT(slot, "Map voting is currently disabled.");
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
		int secs = static_cast<int>(std::ceil(cfg.mapStartDelay - (curtime - m_mapStartTime)));
		RTV_PrintToChatT(slot, "RTV is not available yet. Wait %d more second(s).", secs);
		return;
	}

	if (m_cooldownExpireTime > 0.0f && curtime < m_cooldownExpireTime)
	{
		int secs = static_cast<int>(std::ceil(m_cooldownExpireTime - curtime));
		RTV_PrintToChatT(slot, "RTV is on cooldown. Wait %d more second(s).", secs);
		return;
	}

	int required = GetVotesNeeded();

	if (HasVoted(slot))
	{
		int count = GetVoteCount();
		RTV_PrintToChatT(slot, "You already voted. (%d/%d needed)", count, required);

		if (IsThresholdReached())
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

	if (IsThresholdReached())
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

	if (!IsThresholdReached())
	{
		return;
	}

	RTV_ChatToAllT("RTV threshold reached! Starting vote...");
	StartRtvVote();
}

void RTVManager::OnGameFrame()
{
	const float curtime = RTV_CurTime();
	if (!g_RTVConfig.general.includeSpectator && curtime >= m_nextRecheckTime)
	{
		m_nextRecheckTime = curtime + 1.0f;
		RecheckThreshold();
	}
}

void RTVManager::PrintStatus() const
{
	float curtime = RTV_CurTime();
	MMU_LOG_INFO("RTV: enabled %d, votes %d/%d, map age %.0f s, cooldown %.0f s, reminder timer %d.\n", g_RTVConfig.rtv.enabled, GetVoteCount(),
				 GetVotesNeeded(), curtime - m_mapStartTime, std::max(m_cooldownExpireTime - curtime, 0.0f), m_reminderTimerId);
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
			if (!g_RTVConfig.rtv.enabled || m_votes.empty() || VoteUnderWay())
			{
				StopReminderTimer();
				return;
			}
			int need = std::max(GetVotesNeeded() - GetVoteCount(), 0);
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
