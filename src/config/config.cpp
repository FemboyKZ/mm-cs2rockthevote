#include "config.h"
#include "utils/chat_colors.h"
#include "utils/log.h"
#include "utils/str.h"
#include "utils/kv_parser.h"

#include <algorithm>
#include <functional>
#include <initializer_list>
#include <string>
#include <unordered_set>
#include <utility>
#include <vector>

using mmu::config::ApplyBoolValue;
using mmu::config::ApplyIntValue;

RTVConfig g_RTVConfig;

struct ConfigLoad
{
	RTVConfig cfg;
	// Old names: applied last, only where the current name is absent.
	std::vector<std::pair<std::string, std::function<void(RTVConfig &)>>> legacy;
	std::unordered_set<std::string> given;
};

// `setting`: the current name as "section.key".
static void Legacy(ConfigLoad *load, const char *setting, std::function<void(RTVConfig &)> apply)
{
	load->legacy.emplace_back(setting, std::move(apply));
}

static void ConfigHandler(const std::string &section, const std::string &key, const std::string &value, void *userdata)
{
	ConfigLoad *load = static_cast<ConfigLoad *>(userdata);
	RTVConfig *cfg = &load->cfg;
	std::string sec = str::ToLower(section);
	std::string k = str::ToLower(key);
	bool known = true;
	load->given.insert(sec + "." + k);

	if (sec == "rtv")
	{
		if (k == "enabled")
		{
			ApplyBoolValue(key, value, cfg->rtv.enabled);
		}
		else if (k == "votepercentage")
		{
			ApplyIntValue(key, value, cfg->rtv.votePercentage);
		}
		else if (k == "reminderinterval")
		{
			ApplyIntValue(key, value, cfg->rtv.reminderInterval);
		}
		else if (k == "cooldown" || k == "cooldownduration")
		{
			ApplyIntValue(key, value, cfg->rtv.cooldown);
		}
		else if (k == "mapstartdelay")
		{
			ApplyIntValue(key, value, cfg->rtv.mapStartDelay);
		}
		// Legacy keys, kept so an existing core.cfg keeps working.
		else if (k == "mapchangedelay")
		{
			Legacy(load, "mapvote.mapchangedelay", [key, value](RTVConfig &c) { ApplyIntValue(key, value, c.mapvote.mapChangeDelay); });
		}
		else if (k == "endofmapvote")
		{
			Legacy(load, "endofmapvote.enabled", [key, value](RTVConfig &c) { ApplyBoolValue(key, value, c.endOfMapVote.enabled); });
		}
		else if (k == "endofmapvotetime")
		{
			Legacy(load, "endofmapvote.triggertime", [key, value](RTVConfig &c) { ApplyIntValue(key, value, c.endOfMapVote.triggerTime); });
		}
		else
		{
			known = false;
		}
	}
	else if (sec == "endofmapvote")
	{
		if (k == "enabled")
		{
			ApplyBoolValue(key, value, cfg->endOfMapVote.enabled);
		}
		else if (k == "triggertime")
		{
			ApplyIntValue(key, value, cfg->endOfMapVote.triggerTime);
		}
		else
		{
			known = false;
		}
	}
	else if (sec == "mapvote")
	{
		if (k == "enabled")
		{
			ApplyBoolValue(key, value, cfg->mapvote.enabled);
		}
		else if (k == "options" || k == "mapstoshow")
		{
			ApplyIntValue(key, value, cfg->mapvote.options);
		}
		else if (k == "excluderecentmaps")
		{
			ApplyIntValue(key, value, cfg->mapvote.excludeRecentMaps);
		}
		else if (k == "voteduration")
		{
			ApplyIntValue(key, value, cfg->mapvote.voteDuration);
		}
		else if (k == "minwinpercentage")
		{
			ApplyIntValue(key, value, cfg->mapvote.minWinPercentage);
		}
		else if (k == "runoffenabled")
		{
			ApplyBoolValue(key, value, cfg->mapvote.runoffEnabled);
		}
		else if (k == "countdowninterval")
		{
			ApplyIntValue(key, value, cfg->mapvote.countdownInterval);
		}
		else if (k == "chatchoicereminder")
		{
			ApplyBoolValue(key, value, cfg->mapvote.chatChoiceReminder);
		}
		else if (k == "chatchoiceinterval")
		{
			ApplyIntValue(key, value, cfg->mapvote.chatChoiceInterval);
		}
		else if (k == "revoteenabled" || k == "enablerevote")
		{
			ApplyBoolValue(key, value, cfg->mapvote.revoteEnabled);
		}
		else if (k == "votenotice")
		{
			ApplyBoolValue(key, value, cfg->mapvote.voteNotice);
		}
		else if (k == "mapchangedelay")
		{
			ApplyIntValue(key, value, cfg->mapvote.mapChangeDelay);
		}
		else if (k == "workshopdownloadtimeout")
		{
			ApplyIntValue(key, value, cfg->mapvote.workshopDownloadTimeout);
		}
		else
		{
			known = false;
		}
	}
	else if (sec == "extend")
	{
		if (k == "enabled")
		{
			ApplyBoolValue(key, value, cfg->extend.enabled);
		}
		else if (k == "minutes")
		{
			ApplyIntValue(key, value, cfg->extend.minutes);
		}
		else if (k == "max" || k == "maxextends")
		{
			ApplyIntValue(key, value, cfg->extend.max);
		}
		else if (k == "roundtimecap")
		{
			ApplyIntValue(key, value, cfg->extend.roundTimeCap);
		}
		else if (k == "mode")
		{
			cfg->extend.mode = str::ToLower(value);
		}
		else if (k == "permission")
		{
			Legacy(load, "permissions.extend", [value](RTVConfig &c) { c.permissions.extend = value; });
		}
		else
		{
			known = false;
		}
	}
	else if (sec == "nominate")
	{
		if (k == "enabled")
		{
			ApplyBoolValue(key, value, cfg->nominate.enabled);
		}
		else if (k == "max" || k == "nominatelimit")
		{
			ApplyIntValue(key, value, cfg->nominate.max);
		}
		else if (k == "permission")
		{
			Legacy(load, "permissions.nominate", [value](RTVConfig &c) { c.permissions.nominate = value; });
		}
		else if (k == "externalnominatepermission")
		{
			Legacy(load, "permissions.nominateexternal", [value](RTVConfig &c) { c.permissions.nominateExternal = value; });
		}
		else
		{
			known = false;
		}
	}
	else if (sec == "general")
	{
		if (k == "chatprefix")
		{
			cfg->general.chatPrefix = mmu::ResolveColorTags(value);
		}
		else if (k == "includespectator")
		{
			ApplyBoolValue(key, value, cfg->general.includeSpectator);
		}
		else if (k == "adminpermission")
		{
			Legacy(load, "permissions.admin", [value](RTVConfig &c) { c.permissions.admin = value; });
		}
		else if (k == "kzapimaplist")
		{
			ApplyIntValue(key, value, cfg->general.kzApiMaplist);
		}
		else if (k == "mapvalidationenabled" || k == "enablemapvalidation")
		{
			ApplyBoolValue(key, value, cfg->general.mapValidationEnabled);
		}
		else if (k == "steamapikey")
		{
			cfg->general.steamApiKey = value;
		}
		// Old name.
		else if (k == "discordwebhook")
		{
			Legacy(load, "discord.webhookurl", [value](RTVConfig &c) { c.discord.webhookUrl = value; });
		}
		else if (k == "displaykztiers")
		{
			cfg->general.displayKzTiers = str::ToLower(value);
		}
		else if (k == "kztierformat")
		{
			cfg->general.kzTierFormat = str::ToLower(value);
		}
		else if (mmu::config::ApplyGeneralKey(cfg->general, k, value) || mmu::config::ApplyLogKey(cfg->log, k, value))
		{
			// consumed
		}
		else
		{
			known = false;
		}
	}
	else if (sec == "discord")
	{
		if (k == "webhookurl")
		{
			cfg->discord.webhookUrl = value;
		}
		else
		{
			known = false;
		}
	}
	else if (sec == "permissions")
	{
		if (k == "extend")
		{
			cfg->permissions.extend = value;
		}
		else if (k == "nominate")
		{
			cfg->permissions.nominate = value;
		}
		else if (k == "nominateexternal")
		{
			cfg->permissions.nominateExternal = value;
		}
		else if (k == "admin")
		{
			cfg->permissions.admin = value;
		}
		else
		{
			known = false;
		}
	}
	else
	{
		known = false;
	}
	if (!known && !mmu::config::WarnRemovedMenuKey(section, key))
	{
		mmu::config::WarnUnknownKey(section, key);
	}
}

// `fallback` is only named in the warning.
static void CheckChoice(const char *key, const std::string &value, std::initializer_list<const char *> choices, const char *fallback)
{
	for (const char *choice : choices)
	{
		if (value == choice)
		{
			return;
		}
	}
	MMU_LOG_WARN("%s \"%s\" is not a known value, working as %s.\n", key, value.c_str(), fallback);
}

bool RTV_LoadConfig(const char *path, RTVConfig &config)
{
	// Fresh, so a removed key reverts to its default.
	ConfigLoad load;
	if (!kv::LoadFile(path, ConfigHandler, &load))
	{
		return false;
	}
	for (auto &[setting, apply] : load.legacy)
	{
		if (!load.given.count(setting))
		{
			apply(load.cfg);
		}
	}
	RTVConfig &fresh = load.cfg;

	fresh.mapvote.voteDuration = std::max(fresh.mapvote.voteDuration, 1);
	fresh.mapvote.mapChangeDelay = std::max(fresh.mapvote.mapChangeDelay, 0);
	fresh.mapvote.minWinPercentage = std::clamp(fresh.mapvote.minWinPercentage, 0, 100);
	fresh.rtv.votePercentage = std::clamp(fresh.rtv.votePercentage, 1, 100);
	if (fresh.general.kzApiMaplist < 0 || fresh.general.kzApiMaplist > 2)
	{
		MMU_LOG_WARN("General > KzApiMaplist %d is not a known value, working as 0.\n", fresh.general.kzApiMaplist);
		fresh.general.kzApiMaplist = 0;
	}

	CheckChoice("Extend > Mode", fresh.extend.mode, {"auto", "roundtime", "timelimit"}, "\"auto\"");
	CheckChoice("General > DisplayKzTiers", fresh.general.displayKzTiers, {"", "off", "none", "0", "both", "classic", "ckz", "vanilla", "vnl"},
				"\"both\"");
	CheckChoice("General > KzTierFormat", fresh.general.kzTierFormat, {"number", "text"}, "\"number\"");

	config = std::move(fresh);
	mmu::config::ApplyLogBlock(config.log);
	return true;
}
