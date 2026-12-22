#ifndef _INCLUDE_RTV_END_OF_MAP_H_
#define _INCLUDE_RTV_END_OF_MAP_H_

// Opens the next-map vote near the end of the map, with no !rtv behind it.
class EndOfMapVote
{
public:
	void OnMapStart();
	void OnGameFrame();

	void Rearm();

	// Re-arm the end-of-map vote after an extension.
	// Stays latched when the extension was shorter than EndOfMapVote.TriggerTime, which would re-fire at once.
	void OnMapExtended();

	// Undoes our mp_endmatch_votenextmap 0.
	void RestoreBuiltinVote();

	void PrintStatus() const;

private:
	bool m_triggered = false;
	// Retries go unannounced.
	bool m_refused = false;
	bool m_builtinVoteOff = false;
	float m_nextCheckTime = 0.0f;
};

extern EndOfMapVote g_EndOfMapVote;

#endif // _INCLUDE_RTV_END_OF_MAP_H_
