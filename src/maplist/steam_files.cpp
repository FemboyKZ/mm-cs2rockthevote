#include "steam_files.h"
#include "src/config/config.h"
#include "utils/http_client.h"
#include "utils/json_doc.h"
#include "utils/str.h"

#include <algorithm>
#include <utility>

// Control characters would let a title inject chat colours.
static std::string CleanTitle(std::string title)
{
	std::erase_if(title, [](unsigned char c) { return c < ' '; });
	return str::Trim(title);
}

void RTV_GetSteamFiles(const std::vector<std::string> &ids, std::function<void(bool ok, std::vector<SteamFile> files)> onReply)
{
	// In the body with the key, since URLs end up in logs.
	std::string body = "itemcount=" + std::to_string(ids.size());
	for (size_t i = 0; i < ids.size(); i++)
	{
		body += "&publishedfileids[" + std::to_string(i) + "]=" + ids[i];
	}
	if (!g_RTVConfig.general.steamApiKey.empty())
	{
		body += "&key=" + g_RTVConfig.general.steamApiKey;
	}

	mmu::http::PostForm("https://api.steampowered.com/ISteamRemoteStorage/GetPublishedFileDetails/v1/", body,
						[onReply = std::move(onReply)](bool ok, std::string reply)
						{
							// {"response":{"publishedfiledetails":[{"publishedfileid":"...","title":"...","result":1}]}}
							const nlohmann::json doc = nlohmann::json::parse(ok ? reply : std::string(), nullptr, false);
							const nlohmann::json *response = mmu::json::Field(doc, "response");
							const nlohmann::json *list = response ? mmu::json::Field(*response, "publishedfiledetails") : nullptr;
							if (!list || !list->is_array())
							{
								onReply(false, {});
								return;
							}
							std::vector<SteamFile> files;
							for (const nlohmann::json &file : *list)
							{
								files.push_back({mmu::json::ScalarField(file, "publishedfileid"), mmu::json::ScalarField(file, "result"),
												 mmu::json::ScalarField(file, "consumer_app_id"), CleanTitle(mmu::json::StringField(file, "title")),
												 mmu::json::IntField(file, "banned", 0) != 0});
							}
							onReply(true, std::move(files));
						});
}

static std::string DecodeHtml(std::string text)
{
	// &amp; last, or "&amp;lt;" would decode twice.
	static constexpr std::pair<const char *, const char *> kEntities[] = {{"&quot;", "\""}, {"&#039;", "'"}, {"&#39;", "'"},
																		  {"&lt;", "<"},    {"&gt;", ">"},   {"&amp;", "&"}};
	for (const auto &[entity, plain] : kEntities)
	{
		const size_t length = std::char_traits<char>::length(entity);
		for (size_t at = 0; (at = text.find(entity, at)) != std::string::npos; at++)
		{
			text.replace(at, length, plain);
		}
	}
	return text;
}

void RTV_GetWorkshopPageTitle(const std::string &id, std::function<void(std::string title)> onReply)
{
	mmu::http::Get("https://steamcommunity.com/sharedfiles/filedetails?id=" + id,
				   [onReply = std::move(onReply)](bool ok, std::string page)
				   {
					   // <title>Steam Workshop::MAP NAME</title>
					   static const std::string prefix = "Steam Workshop::";
					   const size_t at = page.find(prefix);
					   if (!ok || at == std::string::npos || page.find("data-appid=\"730\"") == std::string::npos)
					   {
						   onReply("");
						   return;
					   }
					   const size_t start = at + prefix.size();
					   onReply(CleanTitle(DecodeHtml(page.substr(start, page.find('<', start) - start))));
				   });
}
