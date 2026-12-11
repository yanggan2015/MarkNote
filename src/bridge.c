/* MarkNote - self-contained implementation of the win32-ai-ui-bridge protocol 1.1
 * HTTP on 127.0.0.1 only, actions executed on the UI thread via PostMessage.
 * No third-party dependency (no mongoose / cJSON): small hand-rolled HTTP + JSON.
 */
#include <winsock2.h>
#include <windows.h>
#include <commctrl.h>
#include <stdio.h>
#include <stdarg.h>
#include <string.h>
#include <stdlib.h>
#include <time.h>
#include "bridge.h"

#ifdef UI_BRIDGE_ENABLE

#define UB_MAX_CTRL   160
#define UB_REQ_MAX    (512 * 1024)
#define UB_RESP_MAX   (1536 * 1024)
#define UB_PROTO      "1.1"

typedef struct {
    HWND h;
    char id[56];
} UbCtrl;

typedef struct {
    DWORD ms;
    char text[192];
} UbLog;

static UbCtrl   g_ctrl[UB_MAX_CTRL];
static int      g_ctrlN;
static HWND     g_main;
static int      g_port;
static char     g_token[80];
static char     g_title[160];
static UbStateFn g_stateFn;

static UbLog    g_log[128];
static int      g_logSeq;      /* next seq number */
static int      g_logHead;
static int      g_logCount;

static volatile LONG g_busy;
static HANDLE   g_evt;
static char     g_reqBody[UB_REQ_MAX];
static char     g_resp[UB_RESP_MAX];
static int      g_respLen;
static int      g_respCode = 200;
static int      g_actionCount;
static char     g_lastAction[96];
static DWORD    g_lastActionMs;

static SOCKET   g_listen = INVALID_SOCKET;
static HANDLE   g_thread;
static volatile LONG g_stop;

/* ------------------------------------------------------------------ utils */

static void ub_logv(const char *fmt, va_list ap)
{
    int i;
    UbLog *e;
    if (g_logCount == 0) g_logHead = 0;
    i = (g_logHead + g_logCount) % 128;
    if (g_logCount < 128) g_logCount++;
    else g_logHead = (g_logHead + 1) % 128;
    e = &g_log[i];
    e->ms = GetTickCount();
    vsnprintf(e->text, sizeof(e->text), fmt, ap);
    g_logSeq++;
}

void ui_bridge_log(const char *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    ub_logv(fmt, ap);
    va_end(ap);
}

static void ub_wide_to_utf8(const wchar_t *w, char *out, int cap)
{
    int n;
    if (!out || cap <= 0) return;
    out[0] = 0;
    if (!w) return;
    n = WideCharToMultiByte(CP_UTF8, 0, w, -1, out, cap - 1, NULL, NULL);
    if (n <= 0) out[0] = 0;
}

static void ub_utf8_to_wide(const char *s, wchar_t *out, int cch)
{
    if (!out || cch <= 0) return;
    out[0] = 0;
    if (!s) return;
    MultiByteToWideChar(CP_UTF8, 0, s, -1, out, cch - 1);
    out[cch - 1] = 0;
}

static void ub_esc(const char *in, char *out, int cap)
{
    int o = 0;
    const unsigned char *p = (const unsigned char *)in;
    if (!out || cap < 2) return;
    while (p && *p && o < cap - 8) {
        unsigned char c = *p++;
        switch (c) {
        case '"':  out[o++] = '\\'; out[o++] = '"';  break;
        case '\\': out[o++] = '\\'; out[o++] = '\\'; break;
        case '\n': out[o++] = '\\'; out[o++] = 'n';  break;
        case '\r': out[o++] = '\\'; out[o++] = 'r';  break;
        case '\t': out[o++] = '\\'; out[o++] = 't';  break;
        default:
            if (c < 0x20) { out[o++] = ' '; }
            else out[o++] = (char)c;
        }
    }
    out[o] = 0;
}

static void ub_get_text(HWND h, wchar_t *buf, int cch)
{
    buf[0] = 0;
    GetWindowTextW(h, buf, cch);
}

static void ub_register(HWND h, const char *id)
{
    if (g_ctrlN >= UB_MAX_CTRL || !h) return;
    g_ctrl[g_ctrlN].h = h;
    snprintf(g_ctrl[g_ctrlN].id, sizeof(g_ctrl[g_ctrlN].id), "%s", id);
    g_ctrlN++;
}

static UbCtrl *ub_find(const char *id)
{
    int i;
    for (i = 0; i < g_ctrlN; i++)
        if (strcmp(g_ctrl[i].id, id) == 0) return &g_ctrl[i];
    return NULL;
}

/* ------------------------------------------------------------- roles */

static const char *ub_role(HWND h, wchar_t *cls, int cch)
{
    DWORD style;
    GetClassNameW(h, cls, cch);
    if (!wcscmp(cls, L"Button")) {
        style = GetWindowLongW(h, GWL_STYLE) & 0xF;
        if (style == BS_CHECKBOX || style == BS_AUTOCHECKBOX ||
            style == BS_3STATE || style == BS_AUTO3STATE) return "checkbox";
        if (style == BS_RADIOBUTTON || style == BS_AUTORADIOBUTTON) return "radio";
        return "button";
    }
    if (!wcscmp(cls, L"Edit") || !wcscmp(cls, L"RICHEDIT50W") ||
        !wcscmp(cls, L"RichEdit20W")) return "textbox";
    if (!wcscmp(cls, L"Static")) return "label";
    if (!wcscmp(cls, L"ComboBox")) return "combobox";
    if (!wcscmp(cls, L"ListBox")) return "listbox";
    if (!wcscmp(cls, L"SysListView32")) return "list";
    if (!wcscmp(cls, L"SysTreeView32")) return "tree";
    if (!wcscmp(cls, L"msctls_trackbar32")) return "slider";
    if (!wcscmp(cls, L"msctls_progress32")) return "progress";
    if (!wcscmp(cls, L"msctls_updown32")) return "spinner";
    if (!wcscmp(cls, L"SysTabControl32")) return "tabview";
    return "unknown";
}

static void ub_actions(const char *role, char *out, int cap)
{
    if (!strcmp(role, "checkbox") || !strcmp(role, "radio"))
        snprintf(out, cap, "[\"click\",\"check\",\"uncheck\",\"toggle\",\"focus\"]");
    else if (!strcmp(role, "button"))
        snprintf(out, cap, "[\"click\",\"focus\"]");
    else if (!strcmp(role, "textbox"))
        snprintf(out, cap, "[\"set_text\",\"get_text\",\"clear\",\"focus\"]");
    else if (!strcmp(role, "tree"))
        snprintf(out, cap, "[\"select\",\"get_text\",\"focus\",\"expand\",\"collapse\"]");
    else if (!strcmp(role, "label"))
        snprintf(out, cap, "[\"get_text\",\"set_text\",\"focus\"]");
    else
        snprintf(out, cap, "[\"click\",\"focus\",\"get_text\"]");
}

/* ------------------------------------------------------- tree helpers */

typedef struct { HTREEITEM h; char label[512]; int expanded; } UbTreeNode;

static int ub_collect_tree(HWND tv, HTREEITEM item, UbTreeNode *arr, int max, int n)
{
    while (item) {
        TVITEMW it;
        wchar_t buf[400];
        if (n < max) {
            it.mask = TVIF_HANDLE | TVIF_TEXT | TVIF_STATE;
            it.hItem = item;
            it.pszText = buf;
            it.cchTextMax = 400;
            it.stateMask = TVIS_EXPANDED;
            it.state = 0;
            buf[0] = 0;
            SendMessageW(tv, TVM_GETITEMW, 0, (LPARAM)&it);
            arr[n].h = item;
            arr[n].expanded = (it.state & TVIS_EXPANDED) ? 1 : 0;
            ub_wide_to_utf8(buf, arr[n].label, sizeof(arr[n].label));
            n++;
        }
        {
            HTREEITEM child = (HTREEITEM)SendMessageW(tv, TVM_GETNEXTITEM, TVGN_CHILD, (LPARAM)item);
            if (child) n = ub_collect_tree(tv, child, arr, max, n);
        }
        item = (HTREEITEM)SendMessageW(tv, TVM_GETNEXTITEM, TVGN_NEXT, (LPARAM)item);
    }
    return n;
}

static void ub_tree_items_json(HWND tv, char *out, int cap, char *expOut, int expCap,
                               int maxItems, int *selOut, int *countOut, int *truncOut)
{
    static UbTreeNode arr[400];
    int n, i, o = 0, e = 0, sel = -1, trunc = 0;
    HWND parent;
    HTREEITEM cur;
    n = ub_collect_tree(tv, (HTREEITEM)SendMessageW(tv, TVM_GETNEXTITEM, TVGN_ROOT, 0), arr, 200, 0);
    (void)parent;
    cur = (HTREEITEM)SendMessageW(tv, TVM_GETNEXTITEM, TVGN_CARET, 0);
    for (i = 0; i < n; i++) if (arr[i].h == cur) sel = i;
    if (n > maxItems) trunc = 1;
    o += snprintf(out + o, cap - o, "[");
    if (expOut) e += snprintf(expOut + e, expCap - e, "[");
    for (i = 0; i < n && i < maxItems && o < cap - 600; i++) {
        char esc[1100];
        ub_esc(arr[i].label, esc, sizeof(esc));
        o += snprintf(out + o, cap - o, "%s\"%s\"", i ? "," : "", esc);
        if (expOut) e += snprintf(expOut + e, expCap - e, "%s%d", i ? "," : "", arr[i].expanded);
    }
    o += snprintf(out + o, cap - o, "]");
    if (expOut) e += snprintf(expOut + e, expCap - e, "]");
    if (selOut) *selOut = sel;
    if (countOut) *countOut = n;
    if (truncOut) *truncOut = trunc;
}

/* ----------------------------------------------------- control JSON */

static int ub_control_json(HWND h, const char *id, int order, char *out, int cap, int fullItems)
{
    wchar_t cls[64], wtext[512];
    char clsU[64], textU[1100], role[24], acts[200];
    RECT r;
    int o = 0;
    const char *rname;
    DWORD style;

    if (!IsWindow(h)) return 0;
    GetClassNameW(h, cls, 64);
    ub_wide_to_utf8(cls, clsU, sizeof(clsU));
    rname = ub_role(h, cls, 64);
    snprintf(role, sizeof(role), "%s", rname);
    ub_get_text(h, wtext, 512);
    if (!strcmp(role, "textbox") && wcslen(wtext) > 100) {
        wtext[99] = L'…';
        wtext[100] = 0;
    }
    {
        char raw[1100];
        ub_wide_to_utf8(wtext, raw, sizeof(raw));
        ub_esc(raw, textU, sizeof(textU));
    }
    ub_actions(role, acts, sizeof(acts));
    GetWindowRect(h, &r);

    o += snprintf(out + o, cap - o,
        "{\"id\":\"%s\",\"role\":\"%s\",\"class\":\"%s\",\"text\":\"%s\","
        "\"rect\":[%ld,%ld,%ld,%ld],\"enabled\":%s,\"visible\":%s,\"focused\":%s,"
        "\"order\":%d,\"parent\":\"root\",\"actions\":%s",
        id, role, clsU, textU,
        (long)r.left, (long)r.top, (long)r.right, (long)r.bottom,
        IsWindowEnabled(h) ? "true" : "false",
        IsWindowVisible(h) ? "true" : "false",
        GetFocus() == h ? "true" : "false",
        order, acts);

    if (!strcmp(role, "checkbox") || !strcmp(role, "radio"))
        o += snprintf(out + o, cap - o, ",\"checked\":%s",
                      SendMessageW(h, BM_GETCHECK, 0, 0) == BST_CHECKED ? "true" : "false");
    if (!strcmp(role, "textbox")) {
        style = GetWindowLongW(h, GWL_STYLE);
        o += snprintf(out + o, cap - o, ",\"readonly\":%s",
                      (style & ES_READONLY) ? "true" : "false");
    }
    if (!strcmp(role, "tree")) {
        int sel = -1, cnt = 0, trunc = 0;
        char items[6000], expanded[3000];
        ub_tree_items_json(h, items, sizeof(items), expanded, sizeof(expanded),
                           fullItems ? 200 : 50, &sel, &cnt, &trunc);
        o += snprintf(out + o, cap - o,
                      ",\"selected\":%d,\"item_count\":%d,\"items_truncated\":%s,"
                      "\"items\":%s,\"items_expanded\":%s",
                      sel, cnt, trunc ? "true" : "false", items, expanded);
    }
    o += snprintf(out + o, cap - o, "}");
    return o;
}

/* --------------------------------------------------------- JSON parse */

static int ub_hexval(char c)
{
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return 0;
}

static int ub_jget_str(const char *json, const char *key, char *out, int cap)
{
    char pat[80];
    const char *p, *q;
    int o = 0;
    snprintf(pat, sizeof(pat), "\"%s\"", key);
    p = strstr(json, pat);
    if (!p) return 0;
    p = strchr(p + strlen(pat), ':');
    if (!p) return 0;
    p++;
    while (*p == ' ' || *p == '\t' || *p == '\r' || *p == '\n') p++;
    if (*p != '"') return 0;
    p++;
    q = p;
    out[0] = 0;
    while (*q && *q != '"' && o < cap - 1) {
        if (*q == '\\' && q[1]) {
            q++;
            switch (*q) {
            case 'n': out[o++] = '\n'; break;
            case 'r': out[o++] = '\r'; break;
            case 't': out[o++] = '\t'; break;
            case 'b': out[o++] = '\b'; break;
            case 'f': out[o++] = '\f'; break;
            case '/': out[o++] = '/'; break;
            case '"': out[o++] = '"'; break;
            case '\\': out[o++] = '\\'; break;
            case 'u':
                if (q[1] && q[2] && q[3] && q[4]) {
                    int cp = (ub_hexval(q[1]) << 12) | (ub_hexval(q[2]) << 8) |
                             (ub_hexval(q[3]) << 4) | ub_hexval(q[4]);
                    if (cp < 0x80) out[o++] = (char)cp;
                    else if (cp < 0x800) {
                        out[o++] = (char)(0xC0 | (cp >> 6));
                        out[o++] = (char)(0x80 | (cp & 0x3F));
                    } else {
                        out[o++] = (char)(0xE0 | (cp >> 12));
                        out[o++] = (char)(0x80 | ((cp >> 6) & 0x3F));
                        out[o++] = (char)(0x80 | (cp & 0x3F));
                    }
                    q += 4;
                }
                break;
            default: out[o++] = *q;
            }
            q++;
        } else {
            out[o++] = *q++;
        }
    }
    out[o] = 0;
    return 1;
}

static int ub_jget_num(const char *json, const char *key, double *out)
{
    char pat[80];
    const char *p;
    snprintf(pat, sizeof(pat), "\"%s\"", key);
    p = strstr(json, pat);
    if (!p) return 0;
    p = strchr(p + strlen(pat), ':');
    if (!p) return 0;
    *out = atof(p + 1);
    return 1;
}

/* ------------------------------------------------------------ execute */

static void ub_notify(HWND h, UINT code)
{
    HWND parent = GetParent(h);
    if (!parent) return;
    SendMessageW(parent, WM_COMMAND,
                 MAKEWPARAM(GetDlgCtrlID(h), code), (LPARAM)h);
}

static void ub_notify_tree(HWND h)
{
    HWND parent = GetParent(h);
    NMTREEVIEWW tv;
    if (!parent) return;
    /* a full NMTREEVIEWW: the app reads itemNew.hItem, so sending a bare
       NMHDR here used to hand it a garbage handle */
    ZeroMemory(&tv, sizeof(tv));
    tv.hdr.hwndFrom = h;
    tv.hdr.idFrom = (UINT_PTR)GetDlgCtrlID(h);
    tv.hdr.code = TVN_SELCHANGEDW;
    tv.itemNew.hItem = (HTREEITEM)SendMessageW(h, TVM_GETNEXTITEM, TVGN_CARET, 0);
    SendMessageW(parent, WM_NOTIFY, tv.hdr.idFrom, (LPARAM)&tv);
}

static int ub_execute(const char *id, const char *action, const char *text,
                      double value, int hasValue, char *out, int cap,
                      char *result, int rcap)
{
    UbCtrl *c = ub_find(id);
    HWND h;
    wchar_t wcls[64];
    const char *role;

    if (!c || !IsWindow(c->h)) return 404;
    h = c->h;
    role = ub_role(h, wcls, 64);
    result[0] = 0;

    if (!strcmp(action, "get_text")) {
        wchar_t *buf = (wchar_t *)malloc(sizeof(wchar_t) * 200001);
        char *u = (char *)malloc(800001);
        char *esc = (char *)malloc(1700000);
        if (!buf || !u || !esc) { free(buf); free(u); free(esc); return 500; }
        ub_get_text(h, buf, 200001);
        ub_wide_to_utf8(buf, u, 800001);
        ub_esc(u, esc, 1700000);
        snprintf(result, rcap, ",\"result\":{\"text\":\"%s\"}", esc);
        free(buf); free(u); free(esc);
        return 200;
    }

    if (!strcmp(action, "click")) {
        if (!IsWindowEnabled(h)) return 409;
        if (!strcmp(role, "button") || !strcmp(role, "checkbox") || !strcmp(role, "radio")) {
            SendMessageW(h, BM_CLICK, 0, 0);
        } else {
            SetFocus(h);
            ub_notify(h, BN_CLICKED);
        }
        result[0] = 0;
        return 200;
    }

    if (!strcmp(action, "set_text")) {
        wchar_t *w = (wchar_t *)malloc(sizeof(wchar_t) * (strlen(text) * 2 + 8));
        if (!w) return 500;
        ub_utf8_to_wide(text, w, (int)(strlen(text) * 2 + 8));
        /* RichEdit stores paragraphs as CR: normalise bare LF so multi-line
           text coming over HTTP does not collapse into a single line. */
        {
            size_t L = wcslen(w), i, o = 0;
            wchar_t *nn = (wchar_t *)malloc(sizeof(wchar_t) * (L * 2 + 4));
            if (nn) {
                for (i = 0; i < L; i++) {
                    if (w[i] == L'\r' && i + 1 < L && w[i + 1] == L'\n') continue;
                    if (w[i] == L'\n') { nn[o++] = L'\r'; nn[o++] = L'\n'; }
                    else nn[o++] = w[i];
                }
                nn[o] = 0;
                free(w);
                w = nn;
            }
        }
        SendMessageW(h, WM_SETTEXT, 0, (LPARAM)w);
        free(w);
        if (!strcmp(role, "textbox")) ub_notify(h, EN_CHANGE);
        result[0] = 0;
        return 200;
    }

    if (!strcmp(action, "clear")) {
        SendMessageW(h, WM_SETTEXT, 0, (LPARAM)L"");
        if (!strcmp(role, "textbox")) ub_notify(h, EN_CHANGE);
        result[0] = 0;
        return 200;
    }

    if (!strcmp(action, "check") || !strcmp(action, "uncheck") ||
        !strcmp(action, "toggle")) {
        if (strcmp(role, "checkbox") && strcmp(role, "radio")) return 400;
        {
            LRESULT cur = SendMessageW(h, BM_GETCHECK, 0, 0);
            int want = !strcmp(action, "check") ? BST_CHECKED :
                       !strcmp(action, "uncheck") ? BST_UNCHECKED :
                       (cur == BST_CHECKED ? BST_UNCHECKED : BST_CHECKED);
            SendMessageW(h, BM_SETCHECK, want, 0);
            ub_notify(h, BN_CLICKED);
            snprintf(result, rcap, ",\"result\":{\"checked\":%s}",
                     want == BST_CHECKED ? "true" : "false");
        }
        return 200;
    }

    if (!strcmp(action, "select")) {
        if (strcmp(role, "tree")) return 400;
        {
            HTREEITEM root = (HTREEITEM)SendMessageW(h, TVM_GETNEXTITEM, TVGN_ROOT, 0);
            HTREEITEM target = NULL, it;
            if (hasValue) {
                int idx = (int)value, i = 0;
                it = root;
                while (it && i < idx) {
                    HTREEITEM nxt = (HTREEITEM)SendMessageW(h, TVM_GETNEXTITEM, TVGN_NEXT, (LPARAM)it);
                    if (!nxt) {
                        HTREEITEM ch = (HTREEITEM)SendMessageW(h, TVM_GETNEXTITEM, TVGN_CHILD, (LPARAM)it);
                        if (ch) { it = ch; i++; continue; }
                        break;
                    }
                    it = nxt; i++;
                }
                /* index refers to flattened order; rebuild precisely */
                {
                    static UbTreeNode arr[400];
                    int n = ub_collect_tree(h, root, arr, 200, 0);
                    if (idx < 0) idx = 0;
                    if (idx >= n) idx = n - 1;
                    if (n > 0) target = arr[idx].h;
                }
            } else if (text && text[0]) {
                static UbTreeNode arr[400];
                int n = ub_collect_tree(h, root, arr, 200, 0), i;
                char needle[256];
                int pass;
                snprintf(needle, sizeof(needle), "%s", text);
                /* exact label first: "笔记" must not land on a 最近打开 entry
                   whose label is "位置 / 笔记" */
                for (pass = 0; pass < 2 && !target; pass++) {
                    for (i = 0; i < n; i++) {
                        char low[512], nl[256];
                        int k;
                        for (k = 0; arr[i].label[k] && k < 511; k++) {
                            char ch = arr[i].label[k];
                            low[k] = (ch >= 'A' && ch <= 'Z') ? (char)(ch + 32) : ch;
                        }
                        low[k] = 0;
                        for (k = 0; needle[k] && k < 255; k++) {
                            char ch = needle[k];
                            nl[k] = (ch >= 'A' && ch <= 'Z') ? (char)(ch + 32) : ch;
                        }
                        nl[k] = 0;
                        if (pass == 0 ? !strcmp(low, nl) : (strstr(low, nl) != NULL)) {
                            target = arr[i].h;
                            break;
                        }
                    }
                }
            }
            if (!target) return 400;
            for (it = target; it;) {
                HTREEITEM par = (HTREEITEM)SendMessageW(h, TVM_GETNEXTITEM, TVGN_PARENT, (LPARAM)it);
                if (!par) break;
                SendMessageW(h, TVM_EXPAND, TVE_EXPAND, (LPARAM)par);
                it = par;
            }
            SendMessageW(h, TVM_SELECTITEM, TVGN_CARET, (LPARAM)target);
            SendMessageW(h, TVM_ENSUREVISIBLE, 0, (LPARAM)target);
            ub_notify_tree(h);
            result[0] = 0;
        }
        return 200;
    }

    if (!strcmp(role, "tree") &&
        (!strcmp(action, "expand") || !strcmp(action, "collapse"))) {
        HTREEITEM root = (HTREEITEM)SendMessageW(h, TVM_GETNEXTITEM, TVGN_ROOT, 0);
        HTREEITEM target = NULL;
        static UbTreeNode arr[400];
        int n = ub_collect_tree(h, root, arr, 200, 0), i;

        if (text && text[0]) {
            char needle[256];
            int k;
            for (k = 0; text[k] && k < 255; k++)
                needle[k] = (text[k] >= 'A' && text[k] <= 'Z') ? (char)(text[k] + 32) : text[k];
            needle[k] = 0;
            for (i = 0; i < n; i++) {
                char low[512];
                int j;
                for (j = 0; arr[i].label[j] && j < 511; j++) {
                    char ch = arr[i].label[j];
                    low[j] = (ch >= 'A' && ch <= 'Z') ? (char)(ch + 32) : ch;
                }
                low[j] = 0;
                if (!strcmp(low, needle)) { target = arr[i].h; break; }
            }
        } else if (hasValue && (int)value >= 0 && (int)value < n) {
            target = arr[(int)value].h;
        }
        if (!target) return 400;
        SendMessageW(h, TVM_EXPAND, action[0] == 'e' ? TVE_EXPAND : TVE_COLLAPSE,
                     (LPARAM)target);
        /* TVM_EXPAND sent from this thread does not always reach the app's
           TVN_ITEMEXPANDED handler, so fold-state persistence would miss it.
           Deliver the notification ourselves; a duplicate is harmless. */
        {
            NMTREEVIEWW tv;
            ZeroMemory(&tv, sizeof(tv));
            tv.hdr.hwndFrom = h;
            tv.hdr.idFrom = (UINT_PTR)GetDlgCtrlID(h);
            tv.hdr.code = TVN_ITEMEXPANDEDW;
            tv.action = (action[0] == 'e') ? TVE_EXPAND : TVE_COLLAPSE;
            tv.itemNew.hItem = target;
            SendMessageW(GetParent(h), WM_NOTIFY, tv.hdr.idFrom, (LPARAM)&tv);
        }
        snprintf(result, rcap, ",\"result\":{\"expanded\":%s}",
                 action[0] == 'e' ? "true" : "false");
        return 200;
    }

    if (!strcmp(action, "focus")) {
        SetFocus(h);
        result[0] = 0;
        return 200;
    }

    (void)out; (void)cap;
    return 400;
}

/* ------------------------------------------------------- UI thread work */

static const char *ub_focus_id(void)
{
    HWND f = GetFocus();
    int i;
    for (i = 0; i < g_ctrlN; i++) if (g_ctrl[i].h == f) return g_ctrl[i].id;
    return "";
}

BOOL ui_bridge_handle_message(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp)
{
    char id[64] = {0}, action[32] = {0}, *text;
    static char result[UB_RESP_MAX];
    double value = 0;
    int hasValue, code;
    char *body = g_reqBody;

    (void)hwnd; (void)wp; (void)lp;
    if (msg != UI_BRIDGE_WM_ACTION) return FALSE;

    text = (char *)malloc(UB_REQ_MAX);
    if (!text) { g_respLen = 0; if (g_evt) SetEvent(g_evt); return TRUE; }

    ub_jget_str(body, "id", id, sizeof(id));
    ub_jget_str(body, "action", action, sizeof(action));
    ub_jget_str(body, "text", text, UB_REQ_MAX);
    hasValue = ub_jget_num(body, "value", &value);

    code = ub_execute(id, action, text, value, hasValue, g_resp, UB_RESP_MAX, result, (int)sizeof(result));
    g_respCode = code;

    g_actionCount++;
    snprintf(g_lastAction, sizeof(g_lastAction), "%s:%s", action, id);
    g_lastActionMs = GetTickCount();
    ui_bridge_log("%s %s -> %d", action, id, code);

    if (code == 200) {
        g_respLen = snprintf(g_resp, UB_RESP_MAX,
            "{\"ok\":true,\"code\":200,\"id\":\"%s\",\"action\":\"%s\",\"message\":\"ok\"%s}",
            id, action, result);
    } else {
        const char *m = code == 404 ? "unknown id" :
                        code == 409 ? "control disabled" :
                        code == 400 ? "bad request or unsupported action" : "error";
        g_respLen = snprintf(g_resp, UB_RESP_MAX,
            "{\"ok\":false,\"code\":%d,\"id\":\"%s\",\"action\":\"%s\",\"message\":\"%s\"}",
            code, id, action, m);
    }
    g_resp[g_respLen] = 0;
    free(text);
    if (g_evt) SetEvent(g_evt);
    return TRUE;
}

/* ------------------------------------------------------------- HTTP */

static void ub_send(SOCKET s, int code, const char *body)
{
    char hdr[256];
    int n;
    const char *reason = code == 200 ? "OK" : code == 400 ? "Bad Request" :
                         code == 401 ? "Unauthorized" : code == 404 ? "Not Found" :
                         code == 405 ? "Method Not Allowed" : code == 409 ? "Conflict" :
                         code == 429 ? "Too Many Requests" : code == 500 ? "Internal Error" :
                         code == 504 ? "Gateway Timeout" : "Error";
    n = snprintf(hdr, sizeof(hdr),
        "HTTP/1.1 %d %s\r\nContent-Type: application/json; charset=utf-8\r\n"
        "Content-Length: %d\r\nConnection: close\r\n\r\n",
        code, reason, (int)strlen(body));
    send(s, hdr, n, 0);
    send(s, body, (int)strlen(body), 0);
}

static int ub_query(const char *path, const char *key, char *out, int cap)
{
    const char *q = strchr(path, '?');
    char pat[64];
    const char *p;
    int i = 0;
    snprintf(pat, sizeof(pat), "%s=", key);
    if (!q) return 0;
    p = q + 1;
    while (p && *p) {
        if (!strncmp(p, pat, strlen(pat))) {
            p += strlen(pat);
            while (*p && *p != '&' && i < cap - 1) out[i++] = *p++;
            out[i] = 0;
            return 1;
        }
        p = strchr(p, '&');
        if (p) p++;
    }
    return 0;
}

static void ub_capabilities(char *out, int cap)
{
    char titleEsc[400];
    ub_esc(g_title, titleEsc, sizeof(titleEsc));
    snprintf(out, cap,
        "{\"type\":\"capabilities\",\"protocol\":\"%s\",\"service\":\"win_ui_bridge\","
        "\"port\":%d,\"token_required\":%s,\"main_title\":\"%s\","
        "\"actions\":[\"click\",\"set_text\",\"get_text\",\"clear\","
        "\"check\",\"uncheck\",\"toggle\",\"select\",\"focus\"]}",
        UB_PROTO, g_port, g_token[0] ? "true" : "false", titleEsc);
}

static void ub_tree(char *out, int cap)
{
    static char body[UB_RESP_MAX];
    int i, o = 0, count = 0;
    RECT wr;

    body[0] = 0;
    GetWindowRect(g_main, &wr);
    for (i = 0; i < g_ctrlN; i++) {
        int n, prev = o;
        if (!IsWindow(g_ctrl[i].h)) continue;
        if (count) o += snprintf(body + o, sizeof(body) - o, ",");
        n = ub_control_json(g_ctrl[i].h, g_ctrl[i].id, i, body + o,
                            (int)sizeof(body) - o - 8, 0);
        if (n <= 0) { o = prev; continue; }
        o += n;
        count++;
    }
    snprintf(out, cap,
        "{\"type\":\"ui-tree\",\"ts\":%lu,\"main_rect\":[%ld,%ld,%ld,%ld],"
        "\"count\":%d,\"controls\":[%s]}",
        (unsigned long)GetTickCount(), (long)wr.left, (long)wr.top,
        (long)wr.right, (long)wr.bottom, count, body);
}

static void ub_state(char *out, int cap)
{
    char st[8192];
    int o;
    st[0] = 0;
    if (g_stateFn) g_stateFn(st, sizeof(st));
    if (!st[0]) snprintf(st, sizeof(st), "{}");
    o = snprintf(out, cap,
        "{\"type\":\"state\",\"ts\":%lu,\"action_count\":%d,\"last_action\":\"%s\","
        "\"focus_id\":\"%s\",\"state\":%s}",
        (unsigned long)GetTickCount(), g_actionCount, g_lastAction, ub_focus_id(), st);
    (void)o;
}

static void ub_logs(char *out, int cap, int since)
{
    int o, i;
    o = snprintf(out, cap, "{\"type\":\"logs\",\"next_since\":%d,\"entries\":[", g_logSeq + 1);
    for (i = 0; i < g_logCount; i++) {
        int idx = (g_logHead + i) % 128;
        int seq = g_logSeq - g_logCount + i + 1;
        char esc[420];
        if (seq < since) continue;
        ub_esc(g_log[idx].text, esc, sizeof(esc));
        o += snprintf(out + o, cap - o, "%s{\"seq\":%d,\"ms\":%lu,\"text\":\"%s\"}",
                      (o > 40 && out[o - 1] != '[') ? "," : "", seq,
                      (unsigned long)g_log[idx].ms, esc);
    }
    o += snprintf(out + o, cap - o, "]}");
}

static void ub_route(SOCKET s, const char *method, const char *path, const char *body)
{
    static char resp[UB_RESP_MAX];
    char id[80];

    if (!strcmp(method, "GET")) {
        if (!strncmp(path, "/ping", 5)) {
            snprintf(resp, sizeof(resp),
                     "{\"ok\":true,\"service\":\"win_ui_bridge\",\"protocol\":\"%s\"}", UB_PROTO);
            ub_send(s, 200, resp);
        } else if (!strncmp(path, "/capabilities", 13)) {
            ub_capabilities(resp, sizeof(resp));
            ub_send(s, 200, resp);
        } else if (!strncmp(path, "/ui-tree", 8)) {
            ub_tree(resp, sizeof(resp));
            ub_send(s, 200, resp);
        } else if (!strncmp(path, "/control", 8)) {
            UbCtrl *c;
            if (!ub_query(path, "id", id, sizeof(id))) { ub_send(s, 400, "{\"ok\":false,\"message\":\"id required\"}"); return; }
            c = ub_find(id);
            if (!c) { ub_send(s, 404, "{\"ok\":false,\"message\":\"unknown id\"}"); return; }
            snprintf(resp, sizeof(resp), "{\"type\":\"control\",\"control\":");
            ub_control_json(c->h, c->id, 0, resp + strlen(resp), sizeof(resp) - strlen(resp) - 8, 1);
            strcat(resp, "}");
            ub_send(s, 200, resp);
        } else if (!strncmp(path, "/state", 6)) {
            ub_state(resp, sizeof(resp));
            ub_send(s, 200, resp);
        } else if (!strncmp(path, "/logs", 5)) {
            char v[32];
            int since = 0;
            if (ub_query(path, "since", v, sizeof(v))) since = atoi(v);
            ub_logs(resp, sizeof(resp), since);
            ub_send(s, 200, resp);
        } else {
            ub_send(s, 404, "{\"ok\":false,\"message\":\"not found\"}");
        }
        return;
    }

    if (!strcmp(method, "POST") && !strncmp(path, "/action", 7)) {
        DWORD w;
        if (InterlockedCompareExchange(&g_busy, 1, 0) != 0) {
            ub_send(s, 429, "{\"ok\":false,\"message\":\"another action in flight\"}");
            return;
        }
        snprintf(g_reqBody, sizeof(g_reqBody), "%s", body ? body : "{}");
        g_respLen = 0;
        ResetEvent(g_evt);
        if (!PostMessageW(g_main, UI_BRIDGE_WM_ACTION, 0, 0)) {
            InterlockedExchange(&g_busy, 0);
            ub_send(s, 500, "{\"ok\":false,\"message\":\"PostMessage failed\"}");
            return;
        }
        w = WaitForSingleObject(g_evt, 8000);
        InterlockedExchange(&g_busy, 0);
        if (w != WAIT_OBJECT_0) {
            ub_send(s, 504, "{\"ok\":false,\"message\":\"UI thread timeout\"}");
            return;
        }
        g_resp[g_respLen] = 0;
        ub_send(s, g_respCode, g_resp);
        return;
    }

    ub_send(s, 405, "{\"ok\":false,\"message\":\"method not allowed\"}");
}

static void ub_client(SOCKET s)
{
    static char buf[UB_REQ_MAX + 4096];
    int len = 0, hdrEnd = -1, contentLen = 0;
    char method[16] = {0}, path[512] = {0};
    char *p;
    DWORD tmo = 5000;

    setsockopt(s, SOL_SOCKET, SO_RCVTIMEO, (const char *)&tmo, sizeof(tmo));
    for (;;) {
        int n;
        if (len >= (int)sizeof(buf) - 1) break;
        n = recv(s, buf + len, (int)sizeof(buf) - len - 1, 0);
        if (n <= 0) break;
        len += n;
        buf[len] = 0;
        p = strstr(buf, "\r\n\r\n");
        if (p) { hdrEnd = (int)(p - buf) + 4; break; }
    }
    if (hdrEnd < 0) { ub_send(s, 400, "{\"ok\":false,\"message\":\"bad request\"}"); return; }

    p = strstr(buf, "Content-Length:");
    if (!p) p = strstr(buf, "content-length:");
    if (p) contentLen = atoi(p + 15);
    while (contentLen > 0 && len - hdrEnd < contentLen) {
        int n = recv(s, buf + len, (int)sizeof(buf) - len - 1, 0);
        if (n <= 0) break;
        len += n;
        buf[len] = 0;
    }

    sscanf(buf, "%15s %511s", method, path);
    if (g_token[0]) {
        char hdrTok[120];
        char pat[160];
        snprintf(pat, sizeof(pat), "X-Ui-Token: %s", g_token);
        snprintf(hdrTok, sizeof(hdrTok), "%s", g_token);
        if (!strstr(buf, pat) && !strstr(buf, hdrTok)) {
            ub_send(s, 401, "{\"ok\":false,\"message\":\"bad token\"}");
            return;
        }
    }
    ub_route(s, method, path, buf + hdrEnd);
}

static DWORD WINAPI ub_thread(LPVOID arg)
{
    (void)arg;
    while (!g_stop) {
        fd_set rd;
        struct timeval tv;
        SOCKET c;
        FD_ZERO(&rd);
        FD_SET(g_listen, &rd);
        tv.tv_sec = 0;
        tv.tv_usec = 200000;
        if (select(0, &rd, NULL, NULL, &tv) <= 0) continue;
        c = accept(g_listen, NULL, NULL);
        if (c == INVALID_SOCKET) continue;
        ub_client(c);
        closesocket(c);
    }
    return 0;
}

/* --------------------------------------------------------------- public */

int ui_bridge_port(void) { return g_port; }
void ui_bridge_register(HWND h, const char *id) { ub_register(h, id); }
void ui_bridge_set_state_provider(UbStateFn fn) { g_stateFn = fn; }

void ui_bridge_set_title(const char *title)
{
    snprintf(g_title, sizeof(g_title), "%s", title ? title : "");
}

void ui_bridge_start(HWND main, int port, const char *token)
{
    WSADATA wsa;
    struct sockaddr_in addr;
    BOOL yes = TRUE;

    g_main = main;
    if (token) snprintf(g_token, sizeof(g_token), "%s", token);
    g_evt = CreateEventW(NULL, FALSE, FALSE, NULL);
    ui_bridge_log("bridge starting on port %d", port);

    if (WSAStartup(MAKEWORD(2, 2), &wsa) != 0) {
        ui_bridge_log("WSAStartup failed");
        return;
    }
    g_listen = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    if (g_listen == INVALID_SOCKET) { ui_bridge_log("socket failed"); return; }
    setsockopt(g_listen, SOL_SOCKET, SO_REUSEADDR, (const char *)&yes, sizeof(yes));
    memset(&addr, 0, sizeof(addr));
    addr.sin_family = AF_INET;
    addr.sin_port = htons((u_short)port);
    addr.sin_addr.s_addr = inet_addr("127.0.0.1");
    if (bind(g_listen, (struct sockaddr *)&addr, sizeof(addr)) != 0) {
        ui_bridge_log("bind %d failed (port busy?)", port);
        closesocket(g_listen);
        g_listen = INVALID_SOCKET;
        return;
    }
    if (listen(g_listen, 8) != 0) {
        ui_bridge_log("listen failed");
        closesocket(g_listen);
        g_listen = INVALID_SOCKET;
        return;
    }
    g_port = port;
    g_thread = CreateThread(NULL, 0, ub_thread, NULL, 0, NULL);
    ui_bridge_log("bridge listening on 127.0.0.1:%d", port);
}

void ui_bridge_stop(void)
{
    InterlockedExchange(&g_stop, 1);
    if (g_thread) {
        WaitForSingleObject(g_thread, 1500);
        CloseHandle(g_thread);
        g_thread = NULL;
    }
    if (g_listen != INVALID_SOCKET) { closesocket(g_listen); g_listen = INVALID_SOCKET; }
    WSACleanup();
    g_port = 0;
}

#endif
