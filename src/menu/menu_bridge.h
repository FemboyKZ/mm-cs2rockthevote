#ifndef _INCLUDE_RTV_MENU_BRIDGE_H_
#define _INCLUDE_RTV_MENU_BRIDGE_H_

// Shows RTV menus through the mm-cs2menus plugin (ICS2Menus). Without it there are no menus.

#include "interfaces/cs2menus/menus_client.h"

#include <functional>
#include <string>
#include <vector>

using MenuItemCallback = std::function<void(int slot)>;

struct RTVMenuItem
{
	std::string text;
	MenuItemCallback callback;
	bool disabled = false; // greyed out, not selectable
	MenuTone tone = MenuTone::Default;
	// Under the headings, and listed in a popup by a button at the row's end.
	std::vector<MenuCell> cells;
	std::vector<std::string> details;
};

struct RTVMenuDef
{
	std::string title;
	std::vector<RTVMenuItem> items;
	float duration = 0.0f; // 0 = no timeout
	bool exitButton = true;
	bool closeOnSelect = true;
	MenuItemCallback onExit; // closed by the player
	MenuShow show = MenuShow::Display;
	// mm-cs2menus' jump letters skip map prefixes like "kz_", matching SortMapsByName in map_lister.cpp.
	bool mapList = false;
	// Filters: a click lists the options, the selected one again clears it.
	std::vector<MenuChip> chips;
	std::function<void(int slot, int chip, int selected)> onChip;
	std::string emptyText; // in place of the items when there are none
	// The first heading is over the items' text, each one after it over `cells` of their cells.
	std::vector<MenuColumn> columns;
	std::function<void(int slot, int column)> onColumn;
	// A section's name and its first item.
	std::vector<std::pair<std::string, size_t>> sections;

	// Holds the items added after it.
	void AddSection(const std::string &name)
	{
		sections.push_back({name, items.size()});
	}

	void AddItem(const std::string &text, MenuItemCallback cb, bool disabled = false)
	{
		items.push_back({text, std::move(cb), disabled});
	}
};

class RTVMenuBridge
{
public:
	// Try to acquire the ICS2Menus interface. Call from AllPluginsLoaded().
	void Init();
	// Re-resolve the interface. Call from OnPluginLoad / OnPluginUnload.
	void Refresh();
	// Cancel any shown menus and drop the pointer. Call from Unload().
	void Shutdown();

	// True if the menu plugin is available.
	bool Available() const;

	// Tells the player when mm-cs2menus is missing.
	MenuHandle ShowMenu(int slot, const RTVMenuDef &def);
	// Only while it is the menu on screen.
	void CloseMenu(int slot, MenuHandle menu);
	bool HasMenu(int slot);

	bool ShowNotice(int slot, const std::string &title, const std::string &text, const std::string &hint, float seconds, MenuItemCallback onMouse1);
	void HideNotice(int slot);

private:
	CS2MenusClient m_menus;
};

extern RTVMenuBridge g_RTVMenus;

#endif // _INCLUDE_RTV_MENU_BRIDGE_H_
