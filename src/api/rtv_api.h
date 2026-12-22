#ifndef _INCLUDE_RTV_API_H_
#define _INCLUDE_RTV_API_H_

#include "interfaces/cs2rockthevote/ics2rtv.h"

ICS2RTV *RTV_API();

// Drops the callbacks undestroyed: their code unloaded with the owner.
void RTV_API_DropMapMenus(PluginId owner);

#endif // _INCLUDE_RTV_API_H_
