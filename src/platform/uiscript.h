/* ReShadows -- headless UI test script (RS_UI_SCRIPT=<file>): "<frame> <event>" lines. */
#ifndef RS_UISCRIPT_H
#define RS_UISCRIPT_H
#include <SDL3/SDL.h>
int ui_script_load(const char *path);   /* 0 ok, -1 failure */
int ui_script_active(void);             /* 1 if loaded and entries remain */
/* Returns 1 and fills *ev if an event entry is due (entry.frame <= frame); 2 and copies the command text into cmd if a text command is due; 0 if nothing due. Consumes the entry. */
int ui_script_next(int frame, SDL_Event *ev, char *cmd, size_t cmdsz);
#endif
