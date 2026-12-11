#ifndef MARKNOTE_WEBVIEW_H
#define MARKNOTE_WEBVIEW_H

#include <windows.h>

/* posted by the render host when the page asks for app-level UI */
#define WV_WM_CONTEXT_MENU (WM_APP + 0x51)
#define WV_WM_JUMP_TO      (WM_APP + 0x52)
/* posted when PrintToPdf finishes: wParam=1 success, lParam=HRESULT */
#define WV_WM_EXPORT_DONE  (WM_APP + 0x53)
/* posted when the rendered page scrolls: lParam = ratio * 10000 */
#define WV_WM_SCROLL       (WM_APP + 0x54)

#ifdef __cplusplus
extern "C" {
#endif

/* Returns 1 when the WebView2 runtime + loader can be loaded. */
int   wv_available(void);

/* Creates a WebView2 hosted inside `parent`, loading <webDir>\preview.html.
   Returns an opaque handle, or NULL when WebView2 is unavailable. */
void *wv_create(HWND parent, const wchar_t *webDir, const wchar_t *userDataDir);

/* Pushes markdown + a base URL (for relative images) into the page. */
void  wv_render(void *wv, const char *markdownUtf8, const wchar_t *baseUrl);

/* Same, but restores the page to a 0..1 vertical scroll ratio after rendering.
   Split view uses this so the preview opens where the source is. */
void  wv_render_at(void *wv, const char *markdownUtf8, const wchar_t *baseUrl,
                   double scrollRatio);

/* Same, with a rendering mode: "markdown", "text", "code" or "html".
   Unknown modes fall back to Markdown in the page. */
void  wv_render_at_mode(void *wv, const char *textUtf8, const wchar_t *baseUrl,
                        double scrollRatio, const char *mode);

/* Scrolls the rendered page to a 0..1 vertical ratio (used by split sync). */
void  wv_scroll_to(void *wv, double ratio);

void  wv_resize(void *wv, int width, int height);

/* Renders the current note to a PDF file with WebView2's PrintToPdf.
   Returns 1 when the print job was accepted (completion arrives as
   WV_WM_EXPORT_DONE), 0 when unavailable. */
int   wv_export_pdf(void *wv, const wchar_t *path);

void  wv_destroy(void *wv);

#ifdef __cplusplus
}
#endif

#endif
