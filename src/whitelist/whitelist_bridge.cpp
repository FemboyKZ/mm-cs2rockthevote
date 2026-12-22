#include "whitelist_bridge.h"
#include "utils/log.h"

RTVWhitelistBridge g_RTVWhitelist;

void RTVWhitelistBridge::Init()
{
	// A whitelist loaded after us was already reported by OnPluginLoad's refresh.
	Refresh();
	if (!m_whitelist)
	{
		MMU_LOG_INFO("mm-cs2whitelist not found - RTV available to all players.\n");
	}
}

void RTVWhitelistBridge::Refresh()
{
	switch (m_whitelist.Refresh())
	{
		case mmu::BridgeChange::Loaded:
			MMU_LOG_INFO("mm-cs2whitelist loaded - RTV restricted to whitelisted players.\n");
			break;
		case mmu::BridgeChange::Unloaded:
			MMU_LOG_INFO("mm-cs2whitelist unloaded - RTV available to all players.\n");
			break;
		case mmu::BridgeChange::Unchanged:
			break;
	}
}

void RTVWhitelistBridge::Shutdown()
{
	m_whitelist.Shutdown();
}

bool RTVWhitelistBridge::Available() const
{
	return m_whitelist.Available();
}

bool RTVWhitelistBridge::IsPlayerAllowed(int slot) const
{
	// Console always passes.
	if (slot < 0)
	{
		return true;
	}

	// No whitelist plugin loaded -> permissive (RTV stays open to all players).
	if (!m_whitelist)
	{
		return true;
	}

	// Confirmed-allowed cache short-circuits the full check.
	if (m_whitelist->IsPlayerWhitelistCached(slot))
	{
		return true;
	}

	// Not the rejection cache: it stays set while the whitelist is switched off.
	return m_whitelist->IsPlayerWhitelisted(slot);
}
