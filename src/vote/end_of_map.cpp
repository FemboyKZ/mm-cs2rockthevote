#include "end_of_map.h"
#include "map_change.h"
#include "map_vote.h"
#include "src/common.h"
#include "src/config/config.h"
#include "src/maplist/map_lister.h"
#include "src/player/player_manager.h"
#include "src/timelimit/timelimit.h"
#include "utils/log.h"

#include <tier0/convar.h>

#include <algorithm>

EndOfMapVote g_EndOfMapVote;

void EndOfMapVote::OnMapStart()
{
	Rearm();
}

void EndOfMapVote::Rearm()
{
	m_triggered = false;
	m_refused = false;
	m_nextCheckTime = 0.0f;
}

void EndOfMapVote::OnMapExtended()
{
	float timeLeft = 0.0f;
	if (g_RTVTimeLimit.GetTimeLeftSeconds(timeLeft) && timeLeft > static_cast<float>(g_RTVConfig.endOfMapVote.triggerTime))
	{
		Rearm();
	}
	m_nextCheckTime = 0.0f;
}

static CConVarRef<bool> &BuiltinVoteRef()
{
	static CConVarRef<bool> ref("mp_endmatch_votenextmap");
	return ref;
}

void EndOfMapVote::OnGameFrame()
{
	// Deliberately not gated on RtvCfg::enabled, since no petition is involved.
	const EndOfMapVoteCfg &cfg = g_RTVConfig.endOfMapVote;

	if (!cfg.enabled || !g_RTVConfig.mapvote.enabled)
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

	// A pending pool would waste the once-per-map trigger.
	if (m_triggered || g_MapVoteManager.IsVoteActive() || g_MapChanger.IsScheduled() || g_MapVoteManager.IsMatchEnded() || g_MapLister.PoolPending())
	{
		return;
	}

	// On an empty server the vote would end with "Nobody voted" and never fire again this map.
	if (g_RTVPlayerManager.GetHumanPlayerCount() <= 0)
	{
		return;
	}

	float curtime = RTV_CurTime();

	// Throttle: reading the convar + math every frame is wasteful.
	// Once/sec is plenty for a threshold measured in minutes.
	if (curtime < m_nextCheckTime)
	{
		return;
	}
	m_nextCheckTime = curtime + 1.0f;

	float timeLeft = 0.0f;
	if (!g_RTVTimeLimit.GetTimeLeftSeconds(timeLeft))
	{
		return;
	}

	if (timeLeft <= static_cast<float>(cfg.triggerTime))
	{
		// Retries stay quiet, else chat gets it every 30 s.
		const bool announce = !m_refused;
		m_triggered = true;
		g_MapVoteManager.StartVote(false, announce);
		// Refused, e.g. mm-cs2menus missing. Retry rather than give up for the map.
		m_refused = !g_MapVoteManager.IsVoteActive();
		if (m_refused)
		{
			m_triggered = false;
			m_nextCheckTime = curtime + 30.0f;
		}
	}
}

void EndOfMapVote::RestoreBuiltinVote()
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

void EndOfMapVote::PrintStatus() const
{
	MMU_LOG_INFO("EndOfMapVote: enabled %d, trigger %d s, triggered %d, next check in %.0f s.\n", g_RTVConfig.endOfMapVote.enabled,
				 g_RTVConfig.endOfMapVote.triggerTime, m_triggered, std::max(m_nextCheckTime - RTV_CurTime(), 0.0f));
}
