#ifndef _INCLUDE_RTV_API_H_
#define _INCLUDE_RTV_API_H_

// ICS2RTV, and the map reload !reloadmaps shares with it.

#include "interfaces/cs2rockthevote/ics2rtv.h"

ICS2RTV *RTV_API();

// Drops the callbacks undestroyed: their code unloaded with the owner.
void RTV_API_DropMapMenus(PluginId owner);

// slot -1 is the server console.
void RTV_ReloadMaps(int slot);

#endif // _INCLUDE_RTV_API_H_
