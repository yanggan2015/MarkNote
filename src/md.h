#ifndef MN_MD_H
#define MN_MD_H
#include <windows.h>

void md_init(void);
const wchar_t *md_class_name(void);
void md_shutdown(void);
void md_render(HWND rich, const wchar_t *src);
/* Plain, preformatted rendering for non-Markdown text files. When `code` is
   nonzero ASCII uses a monospace face; CJK still uses a real Chinese face. */
void md_render_plain(HWND rich, const wchar_t *src, int code);
int  md_is_fence_start(const wchar_t *line); /* helper for tests */

#endif
