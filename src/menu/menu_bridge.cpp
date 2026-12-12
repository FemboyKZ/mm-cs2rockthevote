#include "menu_bridge.h"
#include "utils/log.h"
#include "src/common.h"
#include "src/config/config.h"
#include "src/utils/print_utils.h"

#include <vector>

RTVMenuBridge g_RTVMenus;

void RTVMenuBridge::Init()
{
	Refresh();
	if (!m_menus)
	{
		MMU_LOG_WARN("mm-cs2menus not found - votes and map menus are unavailable.\n");
	}
}

void RTVMenuBridge::Refresh()
{
	switch (m_menus.Refresh())
	{
		case mmu::BridgeChange::Unloaded:
			MMU_LOG_WARN("mm-cs2menus unloaded - votes and map menus are unavailable.\n");
			break;
		case mmu::BridgeChange::Loaded:
			MMU_LOG_INFO("mm-cs2menus found - menus enabled.\n");
			break;
		case mmu::BridgeChange::Unchanged:
			break;
	}
}

void RTVMenuBridge::Shutdown()
{
	m_menus.Shutdown();
}

bool RTVMenuBridge::Available() const
{
	return m_menus.Available();
}

void RTVMenuBridge::ShowMenu(int slot, const RTVMenuDef &def)
{
	if (!mmu::ValidSlot(slot))
	{
		return;
	}
	if (!m_menus)
	{
		RTV_PrintToChatT(slot, "Menus need the mm-cs2menus plugin.");
		return;
	}

	// The select callback gets the index into the items, the order they were added in.
	std::vector<MenuItemCallback> callbacks;
	callbacks.reserve(def.items.size());
	MenuSpec spec;
	spec.title = def.title;
	size_t section = 0;
	std::string sectionName;
	for (size_t i = 0; i < def.items.size(); i++)
	{
		const RTVMenuItem &item = def.items[i];
		callbacks.push_back(item.callback);
		if (section < def.sections.size() && def.sections[section].second == i)
		{
			sectionName = def.sections[section++].first;
		}
		MenuItem out;
		out.text = item.text;
		out.tone = item.tone;
		out.disabled = item.disabled;
		out.section = sectionName;
		out.cells = item.cells;
		out.details = item.details;
		spec.items.push_back(std::move(out));
	}
	spec.onSelect = [callbacks](MenuHandle, int s, int item, const std::string &)
	{
		if (item >= 0 && item < static_cast<int>(callbacks.size()) && callbacks[item])
		{
			callbacks[item](s);
		}
	};
	for (const RTVMenuChip &chip : def.chips)
	{
		MenuChip out;
		out.label = chip.label;
		out.options = chip.options;
		out.selected = chip.selected;
		spec.chips.push_back(std::move(out));
	}
	if (def.onChip)
	{
		spec.onChip = [onChip = def.onChip](MenuHandle, int s, int chip, int selected) { onChip(s, chip, selected); };
	}
	spec.emptyTitle = def.emptyText;
	for (const RTVMenuColumn &column : def.columns)
	{
		spec.columns.push_back({column.label, column.cells, column.sort});
	}
	if (def.onColumn)
	{
		spec.onColumn = [onColumn = def.onColumn](MenuHandle, int s, int column) { onColumn(s, column); };
	}
	spec.closeButton = def.exitButton;
	spec.keepOpen = !def.closeOnSelect;
	spec.indexDelimiter = def.mapList ? '_' : 0;
	spec.duration = def.duration;
	spec.onEnd = [onExit = def.onExit](MenuHandle, int s, MenuEndReason reason)
	{
		if (reason == MenuEndReason::Exit && onExit)
		{
			onExit(s);
		}
	};

	// A refusal tells nobody: another plugin's menus are on screen, or mm-cs2menus tells the player the server lacks the addon.
	m_menus.Show(slot, std::move(spec), def.show);
}

void RTVMenuBridge::CloseMenu(int slot)
{
	if (!m_menus)
	{
		return;
	}
	// CancelMenu closes whatever is on screen.
	if (m_menus.Owns(slot, m_menus->GetActiveMenu(slot)))
	{
		m_menus->CancelMenu(slot);
	}
}

bool RTVMenuBridge::HasMenu(int slot)
{
	return m_menus && m_menus->GetActiveMenu(slot) != kInvalidMenuHandle;
}

bool RTVMenuBridge::ShowNotice(int slot, const std::string &title, const std::string &text, const std::string &hint, float seconds,
							   MenuItemCallback onMouse1)
{
	if (!m_menus)
	{
		return false;
	}
	return m_menus.ShowNotice(slot, title.c_str(), text.c_str(), hint.c_str(), seconds, std::move(onMouse1));
}

void RTVMenuBridge::HideNotice(int slot)
{
	if (m_menus)
	{
		m_menus.HideNotice(slot);
	}
}
