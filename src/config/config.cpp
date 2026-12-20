#include "config.h"
#include "utils/chat_colors.h"
#include "utils/log.h"
#include "utils/str.h"
#include "utils/kv_parser.h"

#include <algorithm>
#include <cstdlib>
#include <functional>
#include <initializer_list>
#include <string>
#include <unordered_set>
#include <utility>
#include <vector>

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
			cfg->rtv.enabled = (value != "0");
		}
		else if (k == "votepercentage")
		{
			cfg->rtv.votePercentage = std::atoi(value.c_str());
		}
		else if (k == "reminderinterval")
		{
			cfg->rtv.reminderInterval = std::atoi(value.c_str());
		}
		else if (k == "cooldown" || k == "cooldownduration")
		{
			cfg->rtv.cooldown = std::atoi(value.c_str());
		}
		else if (k == "mapstartdelay")
		{
			cfg->rtv.mapStartDelay = std::atoi(value.c_str());
		}
		// Legacy keys, kept so an existing core.cfg keeps working.
		else if (k == "mapchangedelay")
		{
			Legacy(load, "mapvote.mapchangedelay", [v = std::atoi(value.c_str())](RTVConfig &c) { c.mapvote.mapChangeDelay = v; });
		}
		else if (k == "endofmapvote")
		{
			Legacy(load, "endofmapvote.enabled", [v = value != "0"](RTVConfig &c) { c.endOfMapVote.enabled = v; });
		}
		else if (k == "endofmapvotetime")
		{
			Legacy(load, "endofmapvote.triggertime", [v = std::atoi(value.c_str())](RTVConfig &c) { c.endOfMapVote.triggerTime = v; });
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
			cfg->endOfMapVote.enabled = (value != "0");
		}
		else if (k == "triggertime")
		{
			cfg->endOfMapVote.triggerTime = std::atoi(value.c_str());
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
			cfg->mapvote.enabled = (value != "0");
		}
		else if (k == "options" || k == "mapstoshow")
		{
			cfg->mapvote.options = std::atoi(value.c_str());
		}
		else if (k == "excluderecentmaps")
		{
			cfg->mapvote.excludeRecentMaps = std::atoi(value.c_str());
		}
		else if (k == "voteduration")
		{
			cfg->mapvote.voteDuration = std::atoi(value.c_str());
		}
		else if (k == "minwinpercentage")
		{
			cfg->mapvote.minWinPercentage = std::atoi(value.c_str());
		}
		else if (k == "runoffenabled")
		{
			cfg->mapvote.runoffEnabled = (value != "0");
		}
		else if (k == "countdowninterval")
		{
			cfg->mapvote.countdownInterval = std::atoi(value.c_str());
		}
		else if (k == "chatchoicereminder")
		{
			cfg->mapvote.chatChoiceReminder = (value != "0");
		}
		else if (k == "chatchoiceinterval")
		{
			cfg->mapvote.chatChoiceInterval = std::atoi(value.c_str());
		}
		else if (k == "revoteenabled" || k == "enablerevote")
		{
			cfg->mapvote.revoteEnabled = (value != "0");
		}
		else if (k == "votenotice")
		{
			cfg->mapvote.voteNotice = (value != "0");
		}
		else if (k == "mapchangedelay")
		{
			cfg->mapvote.mapChangeDelay = std::atoi(value.c_str());
		}
		else if (k == "workshopdownloadtimeout")
		{
			cfg->mapvote.workshopDownloadTimeout = std::atoi(value.c_str());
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
			cfg->extend.enabled = (value != "0");
		}
		else if (k == "minutes")
		{
			cfg->extend.minutes = std::atoi(value.c_str());
		}
		else if (k == "max" || k == "maxextends")
		{
			cfg->extend.max = std::atoi(value.c_str());
		}
		else if (k == "roundtimecap")
		{
			cfg->extend.roundTimeCap = std::atoi(value.c_str());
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
			cfg->nominate.enabled = (value != "0");
		}
		else if (k == "max" || k == "nominatelimit")
		{
			cfg->nominate.max = std::atoi(value.c_str());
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
			cfg->general.includeSpectator = (value != "0");
		}
		else if (k == "adminpermission")
		{
			Legacy(load, "permissions.admin", [value](RTVConfig &c) { c.permissions.admin = value; });
		}
		else if (k == "kzapimaplist")
		{
			cfg->general.kzApiMaplist = value == "2" ? 2 : (value != "0" ? 1 : 0);
		}
		else if (k == "mapvalidationenabled" || k == "enablemapvalidation")
		{
			cfg->general.mapValidationEnabled = (value != "0");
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
	fresh.rtv.votePercentage = std::clamp(fresh.rtv.votePercentage, 0, 100);

	CheckChoice("Extend > Mode", fresh.extend.mode, {"auto", "roundtime", "timelimit"}, "\"auto\"");
	CheckChoice("General > DisplayKzTiers", fresh.general.displayKzTiers, {"", "off", "none", "0", "both", "classic", "ckz", "vanilla", "vnl"},
				"\"both\"");
	CheckChoice("General > KzTierFormat", fresh.general.kzTierFormat, {"number", "text"}, "\"number\"");

	config = std::move(fresh);
	mmu::config::ApplyLogBlock(config.log);
	return true;
}
