/* Markdown -> RichEdit rendering (display layer only, never mutates the file) */
#include <windows.h>
#include <richedit.h>
#include <string.h>
#include <wchar.h>
#include "md.h"

/* styles */
enum {
    ST_NORMAL = 0, ST_H1, ST_H2, ST_H3, ST_H4, ST_H5,
    ST_BOLD, ST_ITALIC, ST_BOLDITALIC, ST_CODE, ST_QUOTE, ST_QUOTEBAR,
    ST_BULLET, ST_LINK, ST_STRIKE, ST_CODEBLOCK, ST_HR
};

typedef struct {
    wchar_t *buf;
    unsigned char *sty;
    int len, cap;
    int inCode;
} MdCtx;

static HMODULE g_rich;
static const wchar_t *g_class = L"RICHEDIT50W";

void md_init(void)
{
    if (!g_rich) g_rich = LoadLibraryW(L"Msftedit.dll");
    if (g_rich) {
        g_class = L"RICHEDIT50W";
        return;
    }
    g_rich = LoadLibraryW(L"riched20.dll");
    g_class = L"RichEdit20W";
}

const wchar_t *md_class_name(void)
{
    return g_class;
}

void md_shutdown(void)
{
    if (g_rich) { FreeLibrary(g_rich); g_rich = NULL; }
}

int md_is_fence_start(const wchar_t *line)
{
    return line && line[0] == L'`' && line[1] == L'`' && line[2] == L'`';
}

static void md_grow(MdCtx *c, int need)
{
    if (c->len + need + 8 <= c->cap) return;
    while (c->len + need + 8 > c->cap) c->cap = c->cap ? c->cap * 2 : 8192;
    c->buf = (wchar_t *)realloc(c->buf, sizeof(wchar_t) * c->cap);
    c->sty = (unsigned char *)realloc(c->sty, c->cap);
}

static void md_putc(MdCtx *c, wchar_t ch, unsigned char st)
{
    md_grow(c, 1);
    c->buf[c->len] = ch;
    c->sty[c->len] = st;
    c->len++;
}


static void md_nl(MdCtx *c)
{
    /* RichEdit stores a single CR per paragraph: no LF, or every run after a
       line break would be shifted by one character. */
    md_putc(c, L'\r', ST_NORMAL);
}

static void md_inline(MdCtx *c, const wchar_t *s, int n, unsigned char base)
{
    int i = 0, bold = 0, ital = 0, strike = 0;
    while (i < n) {
        wchar_t ch = s[i];
        if (ch == L'\\' && i + 1 < n) { md_putc(c, s[i + 1], base); i += 2; continue; }
        if (ch == L'`') {
            int j = i + 1;
            while (j < n && s[j] != L'`') j++;
            if (j < n) {
                int k;
                for (k = i + 1; k < j; k++) md_putc(c, s[k], ST_CODE);
                i = j + 1;
                continue;
            }
        }
        if (ch == L'*' && i + 1 < n && s[i + 1] == L'*') { bold = !bold; i += 2; continue; }
        if (ch == L'_' && i + 1 < n && s[i + 1] == L'_') { bold = !bold; i += 2; continue; }
        if (ch == L'~' && i + 1 < n && s[i + 1] == L'~') { strike = !strike; i += 2; continue; }
        if (ch == L'*') { ital = !ital; i++; continue; }
        if (ch == L'_') { ital = !ital; i++; continue; }
        if (ch == L'[') {
            int j = i + 1;
            while (j < n && !(s[j] == L']' && j + 1 < n && s[j + 1] == L'(')) j++;
            if (j < n) {
                int k = j + 2;
                while (k < n && s[k] != L')') k++;
                if (k < n) {
                    int m;
                    for (m = i + 1; m < j; m++) md_putc(c, s[m], base ? base : ST_LINK);
                    i = k + 1;
                    continue;
                }
            }
        }
        {
            unsigned char st = base;
            if (!base) {
                if (bold && ital) st = ST_BOLDITALIC;
                else if (bold) st = ST_BOLD;
                else if (ital) st = ST_ITALIC;
                else if (strike) st = ST_STRIKE;
            }
            md_putc(c, ch, st);
        }
        i++;
    }
}

static void md_line(MdCtx *c, const wchar_t *s, int n)
{
    int i = 0, k;

    while (i < n && (s[i] == L' ' || s[i] == L'\t')) i++;
    while (n > i && (s[n - 1] == L' ' || s[n - 1] == L'\t' || s[n - 1] == L'\r')) n--;

    if (n - i >= 3 && s[i] == L'`' && s[i + 1] == L'`' && s[i + 2] == L'`') {
        c->inCode = !c->inCode;
        md_nl(c);
        return;
    }
    if (c->inCode) {
        for (k = 0; k < i; k++) md_putc(c, L' ', ST_CODEBLOCK);
        for (k = i; k < n; k++) md_putc(c, s[k], ST_CODEBLOCK);
        md_nl(c);
        return;
    }
    if (i >= n) { md_nl(c); return; }

    /* horizontal rule */
    if (s[i] == L'-' || s[i] == L'*' || s[i] == L'_') {
        wchar_t f = s[i];
        int only = 1, cnt = 0;
        for (k = i; k < n; k++) {
            if (s[k] == f) cnt++;
            else if (s[k] != L' ') { only = 0; break; }
        }
        if (only && cnt >= 3) {
            for (k = 0; k < 44; k++) md_putc(c, L'─', ST_HR);
            md_nl(c);
            return;
        }
    }

    /* heading */
    if (s[i] == L'#') {
        int h = 0;
        while (i + h < n && s[i + h] == L'#') h++;
        if (h <= 6 && i + h < n && s[i + h] == L' ') {
            unsigned char st = h == 1 ? ST_H1 : h == 2 ? ST_H2 : h == 3 ? ST_H3 :
                               h == 4 ? ST_H4 : ST_H5;
            int start = i + h;
            while (start < n && s[start] == L' ') start++;
            md_inline(c, s + start, n - start, st);
            md_nl(c);
            return;
        }
    }

    /* quote */
    if (s[i] == L'>') {
        int start = i + 1;
        if (start < n && s[start] == L' ') start++;
        md_putc(c, L'│', ST_QUOTEBAR);
        md_putc(c, L' ', ST_QUOTEBAR);
        md_inline(c, s + start, n - start, ST_QUOTE);
        md_nl(c);
        return;
    }

    /* unordered list */
    if ((s[i] == L'-' || s[i] == L'+' || s[i] == L'*') && i + 1 < n && s[i + 1] == L' ') {
        int ind = i / 2;
        for (k = 0; k < ind; k++) { md_putc(c, L' ', ST_BULLET); md_putc(c, L' ', ST_BULLET); }
        md_putc(c, L'•', ST_BULLET); md_putc(c, L' ', ST_BULLET); md_putc(c, L' ', ST_BULLET);
        md_inline(c, s + i + 2, n - i - 2, 0);
        md_nl(c);
        return;
    }

    /* ordered list */
    {
        int d = 0;
        while (i + d < n && s[i + d] >= L'0' && s[i + d] <= L'9') d++;
        if (d > 0 && i + d < n && (s[i + d] == L'.' || s[i + d] == L')') &&
            i + d + 1 < n && s[i + d + 1] == L' ') {
            for (k = 0; k < i / 2; k++) { md_putc(c, L' ', ST_NORMAL); md_putc(c, L' ', ST_NORMAL); }
            for (k = i; k <= i + d; k++) md_putc(c, s[k], ST_NORMAL);
            md_putc(c, L' ', ST_NORMAL);
            md_inline(c, s + i + d + 2, n - i - d - 2, 0);
            md_nl(c);
            return;
        }
    }

    md_inline(c, s + i, n - i, 0);
    md_nl(c);
}

static int md_is_cjk_bmp(unsigned int c)
{
    /* CJK punctuation, kana, unified ideographs, compatibility ideographs,
       Hangul syllables, and full-width forms. */
    return (c >= 0x2E80 && c <= 0x9FFF) ||
           (c >= 0xAC00 && c <= 0xD7AF) ||
           (c >= 0xF900 && c <= 0xFAFF) ||
           (c >= 0xFE30 && c <= 0xFE4F) ||
           (c >= 0xFF00 && c <= 0xFFEF);
}

/* Returns the number of UTF-16 units in the CJK character at s[i], 1 for a
   BMP CJK character, 0 for non-CJK. Surrogate pairs are inspected as a
   codepoint so emoji do not get mistaken for CJK extension characters. */
static int md_cjk_span(const wchar_t *s, int i, int n)
{
    unsigned int c = (unsigned int)s[i];
    if (c >= 0xD800 && c <= 0xDBFF && i + 1 < n) {
        unsigned int lo = (unsigned int)s[i + 1];
        if (lo >= 0xDC00 && lo <= 0xDFFF) {
            unsigned int cp = 0x10000 + ((c - 0xD800) << 10) + (lo - 0xDC00);
            return (cp >= 0x20000 && cp <= 0x2FA1F) ? 2 : 0;
        }
    }
    return md_is_cjk_bmp(c) ? 1 : 0;
}

static void md_style_of(int st, CHARFORMAT2W *cf, int cjk)
{
    /* Latin/digits keep the UI or code face; CJK gets a face that actually
       carries Chinese glyphs. RichEdit does not reliably apply the GDI font
       fallback chain to a CHARFORMAT face, which used to leave Chinese as
       hollow boxes in the native preview on some systems. */
    const wchar_t *face = cjk ? L"Microsoft YaHei UI" :
        ((st == ST_CODE || st == ST_CODEBLOCK) ? L"Consolas" : L"Segoe UI");

    ZeroMemory(cf, sizeof(*cf));
    cf->cbSize = sizeof(*cf);
    cf->dwMask = CFM_SIZE | CFM_COLOR | CFM_BOLD | CFM_ITALIC | CFM_UNDERLINE |
                 CFM_STRIKEOUT | CFM_FACE | CFM_CHARSET | CFM_BACKCOLOR;
    cf->bCharSet = DEFAULT_CHARSET;
    cf->crBackColor = RGB(255, 255, 255);
    cf->crTextColor = RGB(32, 33, 36);
    cf->yHeight = 11 * 20;
    wcscpy(cf->szFaceName, face);
    switch (st) {
    case ST_H1: cf->yHeight = 24 * 20; cf->dwEffects = CFE_BOLD; cf->crTextColor = RGB(17, 20, 28); break;
    case ST_H2: cf->yHeight = 19 * 20; cf->dwEffects = CFE_BOLD; cf->crTextColor = RGB(17, 20, 28); break;
    case ST_H3: cf->yHeight = 15 * 20; cf->dwEffects = CFE_BOLD; break;
    case ST_H4: cf->yHeight = 13 * 20; cf->dwEffects = CFE_BOLD; break;
    case ST_H5: cf->yHeight = 12 * 20; cf->dwEffects = CFE_BOLD; break;
    case ST_BOLD: cf->dwEffects = CFE_BOLD; break;
    case ST_ITALIC: cf->dwEffects = CFE_ITALIC; break;
    case ST_BOLDITALIC: cf->dwEffects = CFE_BOLD | CFE_ITALIC; break;
    case ST_CODE:
        cf->dwEffects = 0;
        cf->yHeight = 10 * 20;
        cf->crTextColor = RGB(180, 40, 90);
        cf->crBackColor = RGB(243, 244, 246);
        break;
    case ST_CODEBLOCK:
        cf->yHeight = 10 * 20;
        cf->crTextColor = RGB(36, 41, 47);
        cf->crBackColor = RGB(246, 248, 250);
        break;
    case ST_QUOTE:
        cf->dwEffects = CFE_ITALIC;
        cf->crTextColor = RGB(95, 99, 104);
        break;
    case ST_QUOTEBAR:
        cf->crTextColor = RGB(95, 99, 104);
        break;
    case ST_LINK:
        cf->dwEffects = CFE_UNDERLINE;
        cf->crTextColor = RGB(26, 115, 232);
        break;
    case ST_STRIKE: cf->dwEffects = CFE_STRIKEOUT; break;
    case ST_HR: cf->crTextColor = RGB(208, 215, 222); break;
    default: break;
    }
}

void md_render(HWND rich, const wchar_t *src)
{
    MdCtx c;
    const wchar_t *p;
    int runStart, i;
    CHARFORMAT2W cf;

    if (!IsWindow(rich)) return;
    ZeroMemory(&c, sizeof(c));

    p = src ? src : L"";
    for (;;) {
        const wchar_t *nl = wcschr(p, L'\n');
        if (nl) {
            md_line(&c, p, (int)(nl - p));
            p = nl + 1;
        } else {
            md_line(&c, p, (int)wcslen(p));
            break;
        }
    }
    if (c.len == 0) { md_putc(&c, L' ', ST_NORMAL); }
    c.buf[c.len] = 0;   /* WM_SETTEXT needs a terminator */

    SendMessageW(rich, WM_SETTEXT, 0, (LPARAM)c.buf);

    md_style_of(ST_NORMAL, &cf, 0);
    SendMessageW(rich, EM_SETCHARFORMAT, SCF_ALL, (LPARAM)&cf);

    runStart = 0;
    for (i = 1; i <= c.len; i++) {
        if (i == c.len || c.sty[i] != c.sty[runStart]) {
            int s = runStart;
            while (s < i) {
                int len = md_cjk_span(c.buf, s, i);
                int cjk = len > 0;
                int e = s + (len > 0 ? len : 1);
                CHARRANGE cr;
                while (e < i) {
                    int next = md_cjk_span(c.buf, e, i);
                    if ((next > 0) != cjk) break;
                    e += next > 0 ? next : 1;
                }
                cr.cpMin = s;
                cr.cpMax = e;
                SendMessageW(rich, EM_EXSETSEL, 0, (LPARAM)&cr);
                md_style_of(c.sty[runStart], &cf, cjk);
                SendMessageW(rich, EM_SETCHARFORMAT, SCF_SELECTION, (LPARAM)&cf);
                s = e;
            }
            runStart = i;
        }
    }

    /* headings get breathing room above them */
    for (i = 0; i < c.len; i++) {
        if (c.sty[i] == ST_H1 || c.sty[i] == ST_H2 || c.sty[i] == ST_H3) {
            int s = i, e = i;
            CHARRANGE cr;
            PARAFORMAT2 pf;
            while (s > 0 && c.buf[s - 1] != L'\r') s--;
            while (e < c.len && c.buf[e] != L'\r') e++;
            cr.cpMin = s;
            cr.cpMax = e;
            SendMessageW(rich, EM_EXSETSEL, 0, (LPARAM)&cr);
            ZeroMemory(&pf, sizeof(pf));
            pf.cbSize = sizeof(pf);
            pf.dwMask = PFM_SPACEBEFORE | PFM_SPACEAFTER;
            pf.dySpaceBefore = 260;
            pf.dySpaceAfter = 90;
            SendMessageW(rich, EM_SETPARAFORMAT, 0, (LPARAM)&pf);
            i = e;
        }
    }

    SendMessageW(rich, EM_SETSEL, 0, 0);
    SendMessageW(rich, EM_SCROLLCARET, 0, 0);

    free(c.buf);
    free(c.sty);
}

static void md_plain_style(CHARFORMAT2W *cf, int cjk, int code)
{
    md_style_of(ST_NORMAL, cf, cjk);
    cf->yHeight = 11 * 20;
    cf->dwEffects = 0;
    cf->crTextColor = RGB(32, 33, 36);
    cf->crBackColor = RGB(255, 255, 255);
    if (!cjk && code) wcscpy(cf->szFaceName, L"Consolas");
}

void md_render_plain(HWND rich, const wchar_t *src, int code)
{
    const wchar_t *text = src ? src : L"";
    int len = (int)wcslen(text);
    int s;
    CHARFORMAT2W cf;

    if (!IsWindow(rich)) return;
    SendMessageW(rich, WM_SETTEXT, 0, (LPARAM)text);

    md_plain_style(&cf, 0, code);
    SendMessageW(rich, EM_SETCHARFORMAT, SCF_ALL, (LPARAM)&cf);

    s = 0;
    while (s < len) {
        int span = md_cjk_span(text, s, len);
        int cjk = span > 0;
        int e = s + (span > 0 ? span : 1);
        CHARRANGE cr;
        while (e < len) {
            int next = md_cjk_span(text, e, len);
            if ((next > 0) != cjk) break;
            e += next > 0 ? next : 1;
        }
        cr.cpMin = s;
        cr.cpMax = e;
        SendMessageW(rich, EM_EXSETSEL, 0, (LPARAM)&cr);
        md_plain_style(&cf, cjk, code);
        SendMessageW(rich, EM_SETCHARFORMAT, SCF_SELECTION, (LPARAM)&cf);
        s = e;
    }

    SendMessageW(rich, EM_SETSEL, 0, 0);
    SendMessageW(rich, EM_SCROLLCARET, 0, 0);
}
