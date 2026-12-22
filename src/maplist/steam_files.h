#ifndef _INCLUDE_RTV_STEAM_FILES_H_
#define _INCLUDE_RTV_STEAM_FILES_H_

// Workshop items over Steam's web API, and the item's page where that has no title.
// Callbacks run on an HTTP worker.

#include <functional>
#include <string>
#include <vector>

struct SteamFile
{
	std::string id;
	std::string result; // an EResult, "1" for a live item
	std::string appId;
	std::string title;
	bool banned = false;
};

// Call on the game thread, up to 100 ids. `ok` is false when it did not answer with a list.
void RTV_GetSteamFiles(const std::vector<std::string> &ids, std::function<void(bool ok, std::vector<SteamFile> files)> onReply);

// "" when the page has none or is not a CS2 item's.
void RTV_GetWorkshopPageTitle(const std::string &id, std::function<void(std::string title)> onReply);

#endif // _INCLUDE_RTV_STEAM_FILES_H_
