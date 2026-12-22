#include "timelimit.h"
#include "utils/log.h"
#include "src/common.h"
#include "src/config/config.h"
#include "sdk/entity/cgamerules.h"
#include "src/utils/print_utils.h"
#include "src/vote/end_of_map.h"
#include "src/vote/map_change.h"
#include "src/vote/map_vote.h"
#include "utils/command_args.h"

#include <tier0/convar.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <string>
#include <vector>

RTVTimeLimit g_RTVTimeLimit;

// Vanilla mp_roundtime max. Above it, a plugin is running the map as one round.
static constexpr float kVanillaRoundTimeCap = 60.0f;

// Function-local so the refs bind whenever the game registers the convar.
static CConVarRef<float> &TimeLimitRef()
{
	static CConVarRef<float> ref("mp_timelimit");
	return ref;
}

static CConVarRef<float> &RoundTimeRef()
{
	static CConVarRef<float> ref("mp_roundtime");
	return ref;
}

static CConVarRef<float> &RoundTimeDefuseRef()
{
	static CConVarRef<float> ref("mp_roundtime_defuse");
	return ref;
}

static CConVarRef<float> &RoundTimeHostageRef()
{
	static CConVarRef<float> ref("mp_roundtime_hostage");
	return ref;
}

static bool Usable(const CConVarRef<float> &ref)
{
	return ref.IsValidRef() && ref.IsConVarDataAvailable();
}

static bool ReadCap(const CConVarRef<float> &ref, float &cap)
{
	if (!Usable(ref) || !ref.HasMax())
	{
		return false;
	}
	cap = ref.GetMax();
	return true;
}

using RoundTimeRefFn = CConVarRef<float> &(*)();
static const RoundTimeRefFn kRoundTimeRefs[] = {RoundTimeRef, RoundTimeDefuseRef, RoundTimeHostageRef};
static constexpr int kRoundTimeRefCount = static_cast<int>(sizeof(kRoundTimeRefs) / sizeof(kRoundTimeRefs[0]));

// Leaked on purpose, and allocated through memoverride so it lives in tier0's heap rather than ours.
// cs2kz-metamod saves whatever max it finds installed and restores it on its own unload,
// so this pointer has to stay readable after we are gone.
static CVValue_t *s_capValue = nullptr;
static CVValue_t *s_savedMax[kRoundTimeRefCount] = {};
static bool s_capInstalled[kRoundTimeRefCount] = {};

static bool OwnsRoundTimeCap()
{
	CConVarRef<float> &ref = RoundTimeRef();
	return s_capValue && Usable(ref) && ref.GetConVarData()->MaxValue() == s_capValue;
}

// Only an external cap raise implies a plugin pinning the round start,
// which is what makes the round clock readable here. Ours implies nothing.
static bool RoundStartIsPinned()
{
	float cap = 0.0f;
	return !OwnsRoundTimeCap() && ReadCap(RoundTimeRef(), cap) && cap > kVanillaRoundTimeCap;
}

static LimitSource ResolveSource()
{
	const std::string &mode = g_RTVConfig.extend.mode;

	// 0 is no limit: extending it would set one, maybe already over.
	if (mode == "roundtime")
	{
		return Usable(RoundTimeRef()) && RoundTimeRef().Get() > 0.0f ? LimitSource::RoundTime : LimitSource::None;
	}
	if (mode == "timelimit")
	{
		return Usable(TimeLimitRef()) && TimeLimitRef().Get() > 0.0f ? LimitSource::TimeLimit : LimitSource::None;
	}

	if (RoundStartIsPinned() && RoundTimeRef().Get() > 0.0f)
	{
		return LimitSource::RoundTime;
	}
	if (Usable(TimeLimitRef()) && TimeLimitRef().Get() > 0.0f)
	{
		return LimitSource::TimeLimit;
	}
	// A server wanting the round to bound the map without cs2kz says so with Mode "roundtime".
	return LimitSource::None;
}

static CConVarRef<float> &SourceRef(LimitSource src)
{
	return src == LimitSource::RoundTime ? RoundTimeRef() : TimeLimitRef();
}

// Minutes. The running round goes by m_iRoundTime, which a convar change alone does not reach.
static float CurrentLimit(LimitSource src)
{
	CCSGameRules *rules = src == LimitSource::RoundTime ? mmu::FindGameRules() : nullptr;
	if (rules && !rules->m_bWarmupPeriod() && rules->m_iRoundTime() > 0)
	{
		return rules->m_iRoundTime() / 60.0f;
	}
	return SourceRef(src).Get();
}

// Convars already at `minutes` are skipped, so with cs2kz loaded the first write mirrors the rest for us.
static void WriteLimit(LimitSource src, float minutes)
{
	auto assign = [minutes](CConVarRef<float> &ref)
	{
		if (Usable(ref) && std::fabs(ref.Get() - minutes) > 0.001f)
		{
			ref.Set(minutes);
		}
	};

	if (src == LimitSource::RoundTime)
	{
		assign(RoundTimeRef());
		assign(RoundTimeDefuseRef());
		assign(RoundTimeHostageRef());

		const int seconds = static_cast<int>(RoundTimeRef().Get() * 60.0f);
		CCSGameRules *rules = mmu::FindGameRules();
		if (rules && !rules->m_bWarmupPeriod() && rules->m_iRoundTime() != seconds)
		{
			rules->SetRoundTime(seconds);
		}

		// Without a mirroring plugin the map would still expire on the old mp_timelimit.
		CConVarRef<float> &tl = TimeLimitRef();
		if (Usable(tl) && tl.Get() > 0.0f && tl.Get() < minutes)
		{
			tl.Set(minutes);
		}
		return;
	}

	assign(TimeLimitRef());
}

void RTVTimeLimit::OnMapStart()
{
	m_mapStartTime = RTV_CurTime();
	m_extendsUsed = 0;
	ApplyRoundTimeCap();
	LogCompetingEndConditions();
}

void RTVTimeLimit::ApplyRoundTimeCap()
{
	int minutes = g_RTVConfig.extend.roundTimeCap;

	if (OwnsRoundTimeCap())
	{
		// Installed already, so a config reload only changes the value we point at.
		// Below the vanilla cap the install path would not have raised anything, so give the engine's max back instead.
		if (minutes > kVanillaRoundTimeCap)
		{
			s_capValue->m_fl32Value = static_cast<float>(minutes);
		}
		else
		{
			RestoreRoundTimeCap();
		}
		return;
	}

	if (minutes <= kVanillaRoundTimeCap)
	{
		return;
	}

	float existing = 0.0f;
	if (ReadCap(RoundTimeRef(), existing) && existing > kVanillaRoundTimeCap)
	{
		return;
	}

	if (!s_capValue)
	{
		s_capValue = new CVValue_t(static_cast<float>(minutes));
	}
	s_capValue->m_fl32Value = static_cast<float>(minutes);

	for (int i = 0; i < kRoundTimeRefCount; i++)
	{
		CConVarRef<float> &ref = kRoundTimeRefs[i]();
		if (!Usable(ref))
		{
			continue;
		}
		ConVarData *data = ref.GetConVarData();
		s_savedMax[i] = data->HasMaxValue() ? data->MaxValue() : nullptr;
		data->SetMaxValue(s_capValue);
		s_capInstalled[i] = true;
	}

	if (s_capInstalled[0])
	{
		MMU_LOG_INFO("Raised the mp_roundtime maximum to %d minutes.\n", minutes);
	}
}

void RTVTimeLimit::RestoreRoundTimeCap()
{
	for (int i = 0; i < kRoundTimeRefCount; i++)
	{
		if (!s_capInstalled[i])
		{
			continue;
		}
		s_capInstalled[i] = false;

		CConVarRef<float> &ref = kRoundTimeRefs[i]();
		if (!Usable(ref))
		{
			continue;
		}

		// Reclaim only the pointer still ours.
		// Another plugin may have layered its own cap on top since, and taking that back would clobber theirs.
		ConVarData *data = ref.GetConVarData();
		if (data->MaxValue() != s_capValue)
		{
			continue;
		}

		if (s_savedMax[i])
		{
			data->SetMaxValue(s_savedMax[i]);
		}
		else
		{
			data->RemoveMaxValue();
		}
	}
}

bool RTVTimeLimit::GetTimeLeftSeconds(float &seconds) const
{
	CGlobalVars *globals = mmu::GetGameGlobals();
	if (!globals)
	{
		return false;
	}
	float curtime = globals->curtime;
	LimitSource src = ResolveSource();
	if (src == LimitSource::None)
	{
		return false;
	}

	float limit = CurrentLimit(src);
	if (limit <= 0.0f)
	{
		return false;
	}

	// The clock each limit actually counts from.
	float anchor = 0.0f;
	if (CCSGameRules *rules = mmu::FindGameRules())
	{
		// Neither limit runs in warmup, and both clocks start over when it ends.
		if (rules->m_bWarmupPeriod())
		{
			seconds = limit * 60.0f;
			return true;
		}
		bool ok = src == LimitSource::RoundTime ? rules->GetRoundStartTime(anchor) : rules->GetGameStartTime(anchor);
		if (ok)
		{
			seconds = anchor + limit * 60.0f - curtime;
			return true;
		}
	}

	// No gamerules or unresolved schema. cs2kz pins the round start to 0,
	// so the round clock still lands exactly, and the map clock falls back to an estimate.
	float elapsed = src == LimitSource::RoundTime && RoundStartIsPinned() ? curtime : curtime - m_mapStartTime;
	seconds = limit * 60.0f - elapsed;
	return true;
}

int RTVTimeLimit::GetHeadroomMinutes() const
{
	LimitSource src = ResolveSource();
	if (src == LimitSource::None)
	{
		return 0;
	}

	CConVarRef<float> &ref = SourceRef(src);
	float cap = 0.0f;
	if (!ReadCap(ref, cap))
	{
		return -1;
	}

	return std::max(0, static_cast<int>(std::floor(cap - CurrentLimit(src))));
}

bool RTVTimeLimit::ExtendLimitReached() const
{
	const ExtendCfg &cfg = g_RTVConfig.extend;
	return cfg.max > 0 && m_extendsUsed >= cfg.max;
}

bool RTVTimeLimit::IsExtendAvailable() const
{
	const ExtendCfg &cfg = g_RTVConfig.extend;
	if (!cfg.enabled || cfg.minutes <= 0 || ExtendLimitReached() || ResolveSource() == LimitSource::None)
	{
		return false;
	}
	return GetHeadroomMinutes() != 0;
}

ExtendResult RTVTimeLimit::Extend(int minutes)
{
	ExtendResult res;

	if (minutes <= 0)
	{
		return res;
	}

	if (ExtendLimitReached())
	{
		return res;
	}

	LimitSource src = ResolveSource();
	if (src == LimitSource::None)
	{
		return res;
	}

	float timeLeftBefore = 0.0f;
	GetTimeLeftSeconds(timeLeftBefore);

	CConVarRef<float> &ref = SourceRef(src);
	float before = CurrentLimit(src);
	float target = before + static_cast<float>(minutes);

	// An overdue map would swallow the extension, so rebase onto the time already spent.
	// Otherwise a 60 minute grant buys less than 60 minutes of play.
	if (timeLeftBefore < 0.0f)
	{
		target = before - timeLeftBefore / 60.0f + static_cast<float>(minutes);
	}

	float cap = 0.0f;
	if (ReadCap(ref, cap))
	{
		res.capMinutes = cap;
		if (before >= cap - 0.001f)
		{
			return res;
		}
		if (target > cap)
		{
			target = cap;
			res.partial = true;
		}
	}

	WriteLimit(src, target);

	// Read back rather than trusting the write.
	// The engine clamps on set, and a mirroring plugin may land on a different value than the one we asked for.
	float after = CurrentLimit(src);

	// Report the playable time gained from now, not the raw convar delta,
	// so the rebase above does not announce minutes that were already spent.
	float timeLeftAfter = 0.0f;
	GetTimeLeftSeconds(timeLeftAfter);
	float gained = timeLeftAfter - std::max(timeLeftBefore, 0.0f);

	res.granted = std::max(0, static_cast<int>(std::lround(gained / 60.0f)));
	res.applied = res.granted > 0;

	if (!res.applied)
	{
		res.partial = false;
		return res;
	}

	m_extendsUsed++;
	MMU_LOG_INFO("Map extended by %d minute(s), %s is now %.0f.\n", res.granted, ref.GetName(), after);
	return res;
}

void RTVTimeLimit::CommandExtend(int slot, const std::string &arg)
{
	const ExtendCfg &cfg = g_RTVConfig.extend;
	if (!cfg.enabled)
	{
		RTV_PrintToChatT(slot, "Map extending is disabled.");
		return;
	}

	// 0 or left out: the configured step.
	int minutes = 0;
	if (!arg.empty() && (!mmu::ParseInt(arg, minutes) || minutes < 0))
	{
		RTV_PrintToChatT(slot, "%s is not a number of minutes.", arg.c_str());
		return;
	}
	if (minutes == 0)
	{
		minutes = cfg.minutes;
	}
	// A configured step <= 0 switches extending off, as for the vote.
	if (minutes <= 0)
	{
		RTV_PrintToChatT(slot, "Map extending is disabled.");
		return;
	}

	if (g_MapChanger.IsScheduled())
	{
		RTV_PrintToChatT(slot, "A map change is already scheduled.");
		return;
	}

	// The ballot could still pick a map, making the extension moot.
	if (g_MapVoteManager.IsVoteActive())
	{
		RTV_PrintToChatT(slot, "A vote is already in progress.");
		return;
	}

	if (ExtendLimitReached())
	{
		RTV_PrintToChatT(slot, "The map has reached its extension limit.");
		return;
	}

	if (ResolveSource() == LimitSource::None)
	{
		RTV_PrintToChatT(slot, "This map has no time limit to extend.");
		return;
	}

	ExtendResult res = Extend(minutes);
	RTV_AnnounceExtend(res);

	if (res.applied)
	{
		g_EndOfMapVote.OnMapExtended();
	}
}

void RTVTimeLimit::LogCompetingEndConditions() const
{
	std::vector<std::string> warnings;
	char line[256];

	ConVarRefAbstract ignoreWin("mp_ignore_round_win_conditions");
	bool winConditionsLive = !ignoreWin.IsValidRef() || ignoreWin.GetInt() == 0;

	if (winConditionsLive)
	{
		static const char *const roundLimits[] = {"mp_maxrounds", "mp_winlimit", "mp_fraglimit"};

		for (const char *name : roundLimits)
		{
			ConVarRefAbstract ref(name);
			if (ref.IsValidRef() && ref.GetInt() > 0)
			{
				snprintf(line, sizeof(line),
						 "%s is %d - the map can end on rounds before its time limit, so extending will not always keep it running.\n", name,
						 ref.GetInt());
				warnings.push_back(line);
			}
		}
	}

	ConVarRefAbstract builtinVote("mp_endmatch_votenextmap");
	if (!g_RTVConfig.endOfMapVote.enabled && builtinVote.IsValidRef() && builtinVote.GetInt() != 0)
	{
		warnings.push_back("mp_endmatch_votenextmap is enabled - the game's own next-map vote will compete with RTV's. Set it to 0.\n");
	}

	// Runs every map start: log only changes.
	static std::vector<std::string> s_lastWarnings;
	if (warnings != s_lastWarnings)
	{
		for (const std::string &warning : warnings)
		{
			MMU_LOG_WARN("%s", warning.c_str());
		}
		s_lastWarnings = std::move(warnings);
	}
}

void RTVTimeLimit::PrintStatus() const
{
	static const char *const kSources[] = {"none", "mp_timelimit", "mp_roundtime"};
	CGlobalVars *globals = mmu::GetGameGlobals();
	float timeLeft = 0.0f;
	bool limited = GetTimeLeftSeconds(timeLeft);
	float cap = 0.0f;
	bool capped = ReadCap(RoundTimeRef(), cap);
	MMU_LOG_INFO("Limit: source %s (mode %s), %s %.0f s, curtime %.1f, map start %.1f, headroom %d min.\n",
				 kSources[static_cast<int>(ResolveSource())], g_RTVConfig.extend.mode.c_str(), limited ? "left" : "unread", timeLeft,
				 globals ? globals->curtime : -1.0f, m_mapStartTime, GetHeadroomMinutes());
	MMU_LOG_INFO("Round time cap: %.0f (set %d), ours %d, round start pinned %d. Extends %d/%d, available %d.\n", cap, capped, OwnsRoundTimeCap(),
				 RoundStartIsPinned(), m_extendsUsed, g_RTVConfig.extend.max, IsExtendAvailable());

	if (CCSGameRules *rules = mmu::FindGameRules())
	{
		float gameStart = -1.0f;
		float roundStart = -1.0f;
		rules->GetGameStartTime(gameStart);
		rules->GetRoundStartTime(roundStart);
		MMU_LOG_INFO("Gamerules: phase %d, warmup %d, game start %.1f, round start %.1f, round time %d s.\n", rules->m_gamePhase(),
					 rules->m_bWarmupPeriod(), gameStart, roundStart, rules->m_iRoundTime());
	}
	else
	{
		MMU_LOG_INFO("Gamerules: not found.\n");
	}

	static const char *const kConVars[] = {"mp_timelimit",
										   "mp_roundtime",
										   "mp_roundtime_defuse",
										   "mp_roundtime_hostage",
										   "mp_maxrounds",
										   "mp_winlimit",
										   "mp_fraglimit",
										   "mp_ignore_round_win_conditions",
										   "mp_endmatch_votenextmap",
										   "mp_match_end_changelevel",
										   "mp_match_end_restart",
										   "mp_match_restart_delay",
										   "nextlevel",
										   "sv_hibernate_when_empty"};
	std::string values;
	for (const char *name : kConVars)
	{
		ConVarRefAbstract ref(name);
		values += std::string(" ") + name + "=" + (ref.IsValidRef() ? ref.GetString().Get() : "?");
	}
	MMU_LOG_INFO("ConVars:%s\n", values.c_str());
}

void RTV_AnnounceExtend(const ExtendResult &res)
{
	if (!res.applied)
	{
		if (res.capMinutes > 0.0f)
		{
			RTV_ChatToAllT("The map cannot be extended - the server's %d minute time cap is already reached.", static_cast<int>(res.capMinutes));
		}
		else
		{
			RTV_ChatToAllT("The map cannot be extended.");
		}
		return;
	}

	if (res.partial)
	{
		RTV_ChatToAllT("Map extended by %d minute(s) - the server's %d minute time cap is now reached, so this is the last extension.", res.granted,
					   static_cast<int>(res.capMinutes));
		return;
	}

	float timeLeft = 0.0f;
	g_RTVTimeLimit.GetTimeLeftSeconds(timeLeft);
	RTV_ChatToAllT("Map extended by %d minute(s). About %d minute(s) left.", res.granted, std::max(0, static_cast<int>(timeLeft / 60.0f)));
}
