#include "map_tiers.h"
#include "src/config/config.h"
#include "utils/chat_colors.h"
#include "utils/str.h"

#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <iterator>

// CS2KZ nub_tier names, tier 1 first.
static const char *const kTierNames[] = {"very-easy", "easy",    "medium", "advanced",   "hard",
										 "very-hard", "extreme", "death",  "unfeasible", "impossible"};
static constexpr int kTierCount = static_cast<int>(std::size(kTierNames));

int RTV_TierFromName(const std::string &name)
{
	for (int i = 0; i < kTierCount; i++)
	{
		if (name == kTierNames[i])
		{
			return i + 1;
		}
	}
	return 0;
}

// Render a tier per KzTierFormat: "text" -> tier name, otherwise the number.
static std::string FormatTier(int tier)
{
	if (g_RTVConfig.general.kzTierFormat == "text" && tier >= 1 && tier <= kTierCount)
	{
		return kTierNames[tier - 1];
	}
	return std::to_string(tier);
}

// Closest in-game chat color to the CS2KZ website tier palette (cs2kz-website src/utils/index.ts tierColorMap).
static const char *TierColorCode(int tier)
{
	switch (tier)
	{
		case 1:
			return CHAT_COLOR_LIME; // very-easy  #6bc96f
		case 2:
			return CHAT_COLOR_GREEN; // easy       #33bd3a
		case 3:
			return CHAT_COLOR_OLIVE; // medium     #d8e302
		case 4:
			return CHAT_COLOR_YELLOW; // advanced   #ffc107
		case 5:
			return CHAT_COLOR_GOLD; // hard       #e37910
		case 6:
			return CHAT_COLOR_LIGHTRED; // very-hard  #e34202
		case 7:
			return CHAT_COLOR_RED; // extreme    #e31c02
		case 8:
			return CHAT_COLOR_PURPLE; // death      #bb02db
		case 9:
			return CHAT_COLOR_ORCHID; // unfeasible #e800e1
		case 10:
			return CHAT_COLOR_GREY; // impossible #d1d1d1
		default:
			return CHAT_COLOR_DEFAULT;
	}
}

// The 1-10 number after `label` in a lowercased annotation ("t3", "ckz: 3", "vnl 4"), 0 without one.
static int AnnotationTier(const std::string &annotation, const std::string &label)
{
	for (size_t pos = annotation.find(label); pos != std::string::npos; pos = annotation.find(label, pos + 1))
	{
		if (pos > 0 && std::isalnum(static_cast<unsigned char>(annotation[pos - 1])))
		{
			continue;
		}
		size_t start = pos + label.size();
		while (start < annotation.size() && (annotation[start] == ' ' || annotation[start] == ':'))
		{
			start++;
		}
		size_t end = start;
		while (end < annotation.size() && std::isdigit(static_cast<unsigned char>(annotation[end])))
		{
			end++;
		}
		int tier = end > start && end - start <= 2 ? std::atoi(annotation.substr(start, end - start).c_str()) : 0;
		if (tier >= 1 && tier <= 10)
		{
			return tier;
		}
	}
	return 0;
}

void RTV_ReadTierAnnotation(MapEntry &e)
{
	std::string annotation = str::ToLower(e.displayName.substr(e.mapName.size()));
	int both = AnnotationTier(annotation, "t");
	int classic = AnnotationTier(annotation, "ckz");
	int vanilla = AnnotationTier(annotation, "vnl");
	if (classic || both)
	{
		e.classicTiers = {classic ? classic : both};
	}
	if (vanilla || both)
	{
		e.vanillaTiers = {vanilla ? vanilla : both};
	}
}

std::string RTV_BareMapName(const MapEntry &e)
{
	const std::string &name = e.Name();
	return name.substr(0, name.find(" ("));
}

bool RTV_TiersShown()
{
	const std::string &mode = g_RTVConfig.general.displayKzTiers;
	return !(mode.empty() || mode == "off" || mode == "none" || mode == "0");
}

void RTV_TierModes(bool &classic, bool &vanilla)
{
	classic = vanilla = false;
	if (!RTV_TiersShown())
	{
		return;
	}
	const std::string &mode = g_RTVConfig.general.displayKzTiers;
	classic = (mode == "both" || mode == "classic" || mode == "ckz");
	vanilla = (mode == "both" || mode == "vanilla" || mode == "vnl");
	if (!classic && !vanilla)
	{
		// Unrecognized value - default to showing both.
		classic = vanilla = true;
	}
}

// Courses a row lists per mode.
static constexpr size_t kMaxCourses = 5;

// Returns the name, `tiers` gets "CKZ: x | VNL: x" or nothing.
static std::string NameAndTiers(const MapEntry &e, bool colorize, std::string &tiers)
{
	tiers.clear();
	bool wantClassic = false;
	bool wantVanilla = false;
	RTV_TierModes(wantClassic, wantVanilla);
	if (!wantClassic && !wantVanilla)
	{
		return e.Name();
	}

	// Collect the mode parts to show.
	struct TierPart
	{
		const char *labelColor;
		const char *label;
		const std::vector<int> *tiers;
	};

	std::vector<TierPart> parts;
	if (wantClassic && !e.classicTiers.empty())
	{
		parts.push_back({CHAT_COLOR_RED, "CKZ", &e.classicTiers});
	}
	if (wantVanilla && !e.vanillaTiers.empty())
	{
		parts.push_back({CHAT_COLOR_GREEN, "VNL", &e.vanillaTiers});
	}
	if (parts.empty())
	{
		// No API tiers to stand in for a hand-written annotation.
		return e.Name();
	}

	const char *def = colorize ? CHAT_COLOR_DEFAULT : "";

	// Render a mode's tier value. Single course -> one tier (honoring KzTierFormat).
	// Multiple courses -> each course's tier as a number joined by "/" (e.g. "1/2/2/3");
	// capped at kMaxCourses with a trailing "..." when there are more.
	// Each number is colored by its own tier; the "/" stays default.
	auto renderValue = [&](const std::vector<int> &tiers) -> std::string
	{
		if (tiers.size() == 1)
		{
			if (colorize)
			{
				return std::string(TierColorCode(tiers[0])) + FormatTier(tiers[0]);
			}
			return FormatTier(tiers[0]);
		}

		size_t shown = (tiers.size() < kMaxCourses) ? tiers.size() : kMaxCourses;
		std::string s;
		for (size_t i = 0; i < shown; i++)
		{
			if (i > 0)
			{
				s += def;
				s += "/";
			}
			if (colorize)
			{
				s += TierColorCode(tiers[i]);
			}
			s += std::to_string(tiers[i]);
		}
		if (tiers.size() > kMaxCourses)
		{
			s += def;
			s += "...";
		}
		return s;
	};

	// Color codes (0x01-0x10) only render in chat/menus, not the console.
	for (size_t i = 0; i < parts.size(); i++)
	{
		if (i > 0)
		{
			tiers += def;
			tiers += " | ";
		}
		tiers += colorize ? parts[i].labelColor : "";
		tiers += parts[i].label;
		tiers += def;
		tiers += ": ";
		tiers += renderValue(*parts[i].tiers);
	}
	return RTV_BareMapName(e);
}

int RTV_TierCells(const std::vector<MapEntry> &maps)
{
	bool classic = false;
	bool vanilla = false;
	RTV_TierModes(classic, vanilla);
	size_t most = 0;
	for (const MapEntry &map : maps)
	{
		most = std::max({most, classic ? map.classicTiers.size() : 0, vanilla ? map.vanillaTiers.size() : 0});
	}
	// Two at least, which a mode's heading takes.
	return static_cast<int>(std::max(std::min(most, kMaxCourses), size_t(2)));
}

std::string RTV_MapNameAndCells(const MapEntry &e, int columns, std::vector<MenuCell> &cells)
{
	cells.clear();
	bool classic = false;
	bool vanilla = false;
	RTV_TierModes(classic, vanilla);
	// As NameAndTiers: the bare name only beside tiers.
	if (!(classic && !e.classicTiers.empty()) && !(vanilla && !e.vanillaTiers.empty()))
	{
		return e.Name();
	}

	auto mode = [&](const std::vector<int> &modeTiers)
	{
		for (size_t i = 0; i < static_cast<size_t>(columns); i++)
		{
			// Always 1-10: RTV_TierFromName and AnnotationTier return nothing else.
			if (i < modeTiers.size())
			{
				cells.push_back({std::to_string(modeTiers[i]), static_cast<MenuTone>(static_cast<int>(MenuTone::Tier1) + modeTiers[i] - 1)});
			}
			else
			{
				cells.push_back({std::string(), MenuTone::Default});
			}
		}
	};
	if (classic)
	{
		mode(e.classicTiers);
	}
	if (vanilla)
	{
		mode(e.vanillaTiers);
	}
	return RTV_BareMapName(e);
}

std::vector<std::string> RTV_TierDetails(const MapEntry &e)
{
	bool classic = false;
	bool vanilla = false;
	RTV_TierModes(classic, vanilla);
	const size_t courses = std::max(classic ? e.classicTiers.size() : 0, vanilla ? e.vanillaTiers.size() : 0);
	std::vector<std::string> lines;
	// The row's cells already show them all.
	if (courses <= kMaxCourses)
	{
		return lines;
	}
	for (size_t i = 0; i < courses; i++)
	{
		std::string line = "#" + std::to_string(i + 1);
		auto mode = [&](const char *label, const std::vector<int> &tiers)
		{ line += std::string("   ") + label + " " + (i < tiers.size() ? std::to_string(tiers[i]) : "-"); };
		if (classic)
		{
			mode("CKZ", e.classicTiers);
		}
		if (vanilla)
		{
			mode("VNL", e.vanillaTiers);
		}
		lines.push_back(std::move(line));
	}
	return lines;
}

std::string RTV_MapLabel(const MapEntry &e, bool colorize)
{
	std::string tiers;
	std::string name = NameAndTiers(e, colorize, tiers);
	if (tiers.empty())
	{
		return name;
	}

	// Format: " [CKZ: x | VNL: x]".
	const char *def = colorize ? CHAT_COLOR_DEFAULT : "";
	// Trailing def: text after the label stays default.
	return name + " " + def + "[" + tiers + def + "]" + def;
}
