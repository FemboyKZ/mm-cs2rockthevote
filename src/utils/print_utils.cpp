#include "print_utils.h"
#include "src/common.h"
#include "src/config/config.h"
#include "src/lang/translations.h"
#include "src/player/player_manager.h"

#include "game/print.h"

#include <cstdarg>

static bool SlotIsHuman(int slot)
{
	PlayerInfo *p = g_RTVPlayerManager.Get(slot);
	return p && !p->fakePlayer;
}

static mmu::ChatPrinter &Printer()
{
	static mmu::ChatPrinter printer = []
	{
		mmu::ChatPrinter p;
		mmu::ChatPrinter::Setup s;
		s.translations = &g_RTVTranslations;
		s.chatPrefix = &g_RTVConfig.general.chatPrefix;
		s.resetColorAfterPrefix = true;
		s.conTag = "RTV";
		s.slotIsHuman = &SlotIsHuman;
		p.Configure(s);
		return p;
	}();
	return printer;
}

MMU_PRINT_SLOT_FN(RTV_PrintToChatT, Printer().ChatToSlotTV(slot, fmt, args))
MMU_PRINT_GLOBAL_FN(RTV_ChatToAllT, Printer().ChatToAllTV(fmt, args))
MMU_PRINT_SLOT_FN(RTV_PrintToClient, Printer().ClientConsoleV(slot, fmt, args))
