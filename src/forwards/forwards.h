#ifndef _INCLUDE_RTV_FORWARDS_IMPL_H_
#define _INCLUDE_RTV_FORWARDS_IMPL_H_

// The registry behind CS2RTV_FORWARDS_INTERFACE. Kept out of the interface header, which other plugins include.

#include "interfaces/cs2rockthevote/forwards.h"
#include "interfaces/forward_list.h"

class CS2RTVForwards : public ICS2RTVForwards
{
public:
	// Called from CS2RTVPlugin::Unload() to drop all registered callbacks.
	void Shutdown()
	{
		m_onMapVoteStart.Clear();
		m_onMapVoteEnd.Clear();
		m_onMapChangeScheduled.Clear();
	}

	void DropOwnedBy(PluginId owner)
	{
		m_onMapVoteStart.Drop(owner);
		m_onMapVoteEnd.Drop(owner);
		m_onMapChangeScheduled.Drop(owner);
	}

	RTVForwardHandle RegisterOnMapVoteStart(PluginId owner, OnMapVoteStartFn callback) override
	{
		return m_onMapVoteStart.Add(owner, std::move(callback));
	}

	RTVForwardHandle RegisterOnMapVoteEnd(PluginId owner, OnMapVoteEndFn callback) override
	{
		return m_onMapVoteEnd.Add(owner, std::move(callback));
	}

	RTVForwardHandle RegisterOnMapChangeScheduled(PluginId owner, OnMapChangeScheduledFn callback) override
	{
		return m_onMapChangeScheduled.Add(owner, std::move(callback));
	}

	void UnregisterOnMapVoteStart(RTVForwardHandle h) override
	{
		m_onMapVoteStart.Remove(h);
	}

	void UnregisterOnMapVoteEnd(RTVForwardHandle h) override
	{
		m_onMapVoteEnd.Remove(h);
	}

	void UnregisterOnMapChangeScheduled(RTVForwardHandle h) override
	{
		m_onMapChangeScheduled.Remove(h);
	}

	// Fire forwards.

	// Returns true if any callback blocked the vote.
	bool FireOnMapVoteStart(bool isRTV)
	{
		return m_onMapVoteStart.Fire(isRTV);
	}

	void FireOnMapVoteEnd(const char *winnerMap, bool isRTV)
	{
		m_onMapVoteEnd.Fire(winnerMap, isRTV);
	}

	void FireOnMapChangeScheduled(const char *mapName, int delaySecs)
	{
		m_onMapChangeScheduled.Fire(mapName, delaySecs);
	}

private:
	mmu::ForwardList<OnMapVoteStartFn> m_onMapVoteStart;
	mmu::ForwardList<OnMapVoteEndFn> m_onMapVoteEnd;
	mmu::ForwardList<OnMapChangeScheduledFn> m_onMapChangeScheduled;
};

extern CS2RTVForwards g_CS2RTVForwards;

#endif // _INCLUDE_RTV_FORWARDS_IMPL_H_
