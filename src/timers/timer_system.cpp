#include "timer_system.h"

#include <algorithm>

RTVTimerSystem g_Timers;

int RTVTimerSystem::CreateTimer(float delay, TimerCallback callback, float interval)
{
	TimerEntry entry;
	entry.id = m_nextId++;
	entry.delay = std::max(delay, 0.0f);
	entry.interval = interval;
	entry.callback = std::move(callback);

	m_timers.push_back(std::move(entry));
	return m_timers.back().id;
}

void RTVTimerSystem::KillTimer(int id)
{
	if (id == INVALID_TIMER)
	{
		return;
	}
	for (auto &e : m_timers)
	{
		if (e.id == id)
		{
			e.killed = true;
			return;
		}
	}
}

void RTVTimerSystem::FireNow(int id)
{
	for (auto &e : m_timers)
	{
		if (e.id == id && !e.killed)
		{
			e.killed = true;
			// A copy: the callback may add timers, which moves the entry.
			TimerCallback callback = e.callback;
			callback();
			return;
		}
	}
}

void RTVTimerSystem::Process(float curtime)
{
	const int count = static_cast<int>(m_timers.size());
	for (int i = 0; i < count; i++)
	{
		TimerEntry &entry = m_timers[i];

		if (entry.killed)
		{
			continue;
		}

		// CreateTimer has no game time, so the first Process brings it.
		if (!entry.armed)
		{
			entry.armed = true;
			entry.executeTime = curtime + entry.delay;
			continue; // fire no earlier than one tick from now
		}

		if (curtime < entry.executeTime)
		{
			continue;
		}

		// Fire
		if (entry.callback)
		{
			entry.callback();
		}

		// Re-fetch: callback may have pushed new entries, invalidating a cached ref.
		TimerEntry &fired = m_timers[i];
		if (fired.interval > 0.0f)
		{
			fired.executeTime = curtime + fired.interval;
		}
		else
		{
			fired.killed = true;
		}
	}

	m_timers.erase(std::remove_if(m_timers.begin(), m_timers.end(), [](const TimerEntry &e) { return e.killed; }), m_timers.end());
}

// Marked, not cleared: a callback may call this mid-Process.
void RTVTimerSystem::KillAll()
{
	for (TimerEntry &e : m_timers)
	{
		e.killed = true;
	}
}
