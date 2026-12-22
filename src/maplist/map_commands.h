#ifndef _INCLUDE_RTV_MAP_COMMANDS_H_
#define _INCLUDE_RTV_MAP_COMMANDS_H_

// slot -1 is the server console.

// !maps: the list goes to the player's console.
void RTV_PrintMaps(int slot);

// !reloadmaps, and ICS2RTV::ReloadMaps.
void RTV_ReloadMaps(int slot);

// Why there are no maps to show: the API pool may still be loading.
void RTV_PrintNoMaps(int slot);

#endif // _INCLUDE_RTV_MAP_COMMANDS_H_
