#ifndef _INCLUDE_RTV_PRINT_UTILS_H_
#define _INCLUDE_RTV_PRINT_UTILS_H_

// Translate `phrase` into the target player's language,
// then format the result with the trailing args and send it to that player's chat.
void RTV_PrintToChatT(int slot, const char *phrase, ...);

// Broadcast `phrase` to all connected human players,
// translated and formatted per recipient so each sees it in their own language.
void RTV_ChatToAllT(const char *phrase, ...);

// Send a console message to a single player's console.
void RTV_PrintToClient(int slot, const char *fmt, ...);

#endif // _INCLUDE_RTV_PRINT_UTILS_H_
