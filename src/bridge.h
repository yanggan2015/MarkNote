/* MarkNote - minimal AI UI bridge (protocol 1.1) */
#ifndef MN_BRIDGE_H
#define MN_BRIDGE_H

#include <windows.h>

#ifdef __cplusplus
extern "C" {
#endif

#define UI_BRIDGE_WM_ACTION (WM_APP + 101)

typedef int (*UbStateFn)(char *buf, int cap);

#ifdef UI_BRIDGE_ENABLE

void ui_bridge_start(HWND main, int port, const char *token);
void ui_bridge_stop(void);
BOOL ui_bridge_handle_message(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp);
void ui_bridge_register(HWND h, const char *id);
void ui_bridge_set_state_provider(UbStateFn fn);
void ui_bridge_set_title(const char *title);
void ui_bridge_log(const char *fmt, ...);
int  ui_bridge_port(void);

#else /* slim build: no bridge, no symbols, no port */

#define ui_bridge_start(main, port, token) ((void)0)
#define ui_bridge_stop() ((void)0)
#define ui_bridge_handle_message(hwnd, msg, wp, lp) (FALSE)
#define ui_bridge_register(h, id) ((void)0)
#define ui_bridge_set_state_provider(fn) ((void)0)
#define ui_bridge_set_title(title) ((void)0)
#define ui_bridge_log(...) ((void)0)
#define ui_bridge_port() 0

#endif

#ifdef __cplusplus
}
#endif

#endif
