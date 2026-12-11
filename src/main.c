/* MarkNote (墨记) - OneNote-like Markdown notebook for Windows.
 * Native Win32, single exe, plain .md files on disk.
 */
#include <windows.h>
#include <commctrl.h>
#include <richedit.h>
#include <shlwapi.h>
#include <shlobj.h>
#include <commdlg.h>
#include <shellapi.h>
#include <stdio.h>
#include <stdlib.h>
#include <wchar.h>
#include <string.h>
#include <time.h>
#include "bridge.h"
#include "md.h"
#include "webview.h"
#include <stdarg.h>

#ifndef EN_VSCROLL
#define EN_VSCROLL 0x0602
#endif

#define APP_NAME     L"MarkNote 墨记"
#define CLS_NAME     L"MarkNoteWnd"
#define MAX_REL      512
#define MAX_PATH_LEN 2048

/* control ids */
enum {
    IDC_TREE = 100, IDC_EDITOR, IDC_PREVIEW, IDC_SEARCH, IDC_BTN_SEARCH,
    IDC_TITLE, IDC_PATH, IDC_STATUS, IDC_TIP,
    IDC_NEWNOTE = 200, IDC_NEWFOLDER, IDC_SAVE, IDC_RENAME, IDC_DELETE, IDC_MODE,
    IDC_OPEN, IDC_SIDEBAR, IDC_FOCUS,
    IDC_CHK_AUTO, IDC_FMT_H1, IDC_FMT_H2, IDC_FMT_B, IDC_FMT_I,
    IDC_FMT_LIST, IDC_FMT_CODE, IDC_FMT_QUOTE, IDC_FMT_LINK, IDC_FOCUS_SEARCH,
    IDC_UNDELETE, IDC_ABOUT, IDC_REVEAL, IDC_VIEW_EDIT, IDC_VIEW_SPLIT, IDC_VIEW_PREVIEW,
    IDC_VIEW_RENDER,
    IDC_MENU_KEYS, IDC_QUIT, IDC_REFRESH, IDC_RENDER_TOGGLE, IDC_RENDERED, IDC_BTN_RENDER,
    IDC_INSERT_IMAGE, IDC_PASTE_IMAGE,
    IDC_INS_H1, IDC_INS_H2, IDC_INS_H3, IDC_INS_CODE, IDC_INS_MERMAID, IDC_INS_TABLE,
    IDC_INS_TASKS, IDC_INS_LIST, IDC_INS_QUOTE, IDC_INS_LINK, IDC_INS_HR, IDC_INS_DATETIME,
    IDC_OPENFILE, IDC_REMOVE_LIST, IDC_RESTORE_HIDDEN, IDC_OPEN_PARENT, IDC_RESTORE_PLACE,
    IDC_PLACE_UP, IDC_PLACE_DOWN, IDC_COLLAPSE_ALL, IDC_CLEAR_RECENT,
    IDC_EXPORT_HTML, IDC_EXPORT_PDF, IDC_NEW_WINDOW, IDC_FILE_ASSOC,
    IDC_MOVE_INTO, IDC_MOVEDEST, IDC_DUAL_TOGGLE, IDC_DUAL_OPEN, IDC_KEYS,
    IDC_ASSOC_SETTINGS, IDC_EDITOR2,
    IDC_IMG_MENU, IDC_MORE, IDC_SIDE_NARROW, IDC_SIDE_WIDE, IDC_SIDE_RESET,
    IDC_ZOOM_IN, IDC_ZOOM_OUT, IDC_PANE1, IDC_PANE2, IDC_SPLIT_HALF, IDC_SPLIT_EDIT,
    IDC_TITLE_COMMIT, IDC_HDRLINE, IDC_RELOAD_EXTERNAL, IDC_OVERWRITE_EXTERNAL,
    IDC_FMTGRP_MD, IDC_FMTGRP_TEXT, IDC_FMTGRP_DATA, IDC_FMTGRP_WEB,
    IDC_FMTGRP_CODE, IDC_FMTGRP_DOC, IDC_FMTGRP_ALL, IDC_FMTGRP_RESET
};

#define IDT_SAVE     1
#define IDT_PREVIEW  2
#define IDT_SEARCH   3
#define IDT_WATCH    4
#define IDT_EXPORT   5

/* posted to itself when the 最近打开 section gained an entry */
#define WM_MN_REFRESH (WM_APP + 0x60)

typedef struct { HTREEITEM h; wchar_t rel[MAX_REL]; int isDir; int isRoot; int isRecent; } TNode;
typedef struct { wchar_t name[260]; int isDir; } Entry;

/* A workspace is a list of "places": whole folders, or single .md files that
   live anywhere on disk. Notes are addressed by absolute path, so a file can
   belong to a folder root, to a file root, or to nothing at all. */
#define MAX_ROOTS  16
#define MAX_HIDDEN 64
#define MAX_RECENT 12
typedef struct { wchar_t path[MAX_PATH_LEN]; int isFile; } RootItem;

static HWND g_main, g_tree, g_editor, g_preview, g_search, g_btnSearch;
static HWND g_title, g_path, g_status, g_tip, g_btnMode, g_chkAuto, g_btnMore, g_btnImgMenu;
static HWND g_hdrLine;
static HWND g_btnNewNote, g_btnNewFolder, g_btnSave, g_btnRename, g_btnDelete;
static HWND g_btOpen, g_btSide, g_btnRender, g_rendered, g_btnImage, g_btnPaste;
static HWND g_viewBtn[4];
static ULONGLONG g_scrollGuardUntil;
static HWND g_fmt[8];
static HFONT g_fontTitle, g_fontUI, g_fontSmall, g_fontMono, g_fontBtn;
static HBRUSH g_brushBg, g_brushPane;
static HACCEL g_accel;
static int g_dpi = 96;

static wchar_t g_root[MAX_PATH_LEN];
static RootItem g_roots[MAX_ROOTS];
static int g_rootN;
static wchar_t g_hidden[MAX_HIDDEN][MAX_PATH_LEN];
static int g_hiddenN;
static wchar_t g_recent[MAX_RECENT][MAX_REL];
static int g_recentN;
/* Every folder in the tree keeps its own open/closed state, not just the
   places: a deep folder you opened should still be open tomorrow. */
#define MAX_FOLD_STATE 512
static wchar_t g_collapsed[MAX_FOLD_STATE][MAX_PATH_LEN];
static int g_collapsedN;
static wchar_t g_expanded[MAX_FOLD_STATE][MAX_PATH_LEN];
static int g_expandedN;
static int g_buildingTree;
static wchar_t g_curNote[MAX_REL];
static wchar_t g_curFolder[MAX_REL];
/* second document, shown side by side in the same window (Ctrl+\) */
static HWND g_editor2;
static wchar_t g_curNote2[MAX_PATH_LEN];
static int g_dual, g_dirty2, g_suppressChange2;
/* which editor had the caret last; clicking 保存 moves focus to the button, so
   GetFocus() at save time cannot tell us which document the user meant */
static int g_activePane;
static wchar_t g_filter[128];
static int g_hits, g_noteCount, g_folderCount, g_trashCount;
static int g_dirty, g_autosave = 1, g_viewMode = 0, g_suppressChange;
static int g_sideVisible = 1, g_focus = 0;
/* sidebar width is the user's, not a percentage guess: 240 default, dragged or
   picked from 视图 > 目录宽度, remembered per window slot */
static int g_sideW = 240, g_sideDrag;
static int g_splitPct = 60, g_splitDrag;
static HWND g_pane1, g_pane2;
static int g_fontPt = 11;
static int g_iconFolder = -1, g_iconNote = -1;
/* set by "collapse all": the tree must not re-expand a root just because the
   current note lives inside it */
static int g_noAutoExpand = 0;
static int g_rootFromArgs = 0;
static wchar_t g_argRoots[8][MAX_PATH_LEN];
static int g_argRootN;
static wchar_t g_openOnStart[MAX_PATH_LEN];
static wchar_t g_lastRemoved[MAX_PATH_LEN];
static int g_lastRemovedIsFile;
static int g_haveLastRemoved;
static time_t g_savedTs;
static FILETIME g_diskTime;
static int g_diskKnown = 0, g_extWarned = 0;
/* Which text formats the directory tree shows. A 64-bit bitmask keeps this
   cheap to persist and lets the menu flip whole format families at once. */
static unsigned long long g_fmtMask;

/* second/third window support: --new-instance picks a free slot so each window
   keeps its own settings file and its own single-instance mutex. */
static int g_slot = 1;
static int g_newInstance = 0;
static wchar_t g_exportPath[MAX_PATH_LEN];
static wchar_t g_undoFrom[MAX_PATH_LEN], g_undoTo[MAX_PATH_LEN], g_undoRel[MAX_REL];
static int g_canUndo = 0;
static HMENU g_menu;
static HANDLE g_instance;
static void *g_wv;
static int g_uiPort;

/* the page title is an editable control: the text is the .md file name */
static LRESULT CALLBACK title_proc(HWND, UINT, WPARAM, LPARAM, UINT_PTR, DWORD_PTR);
static void title_commit(void);
static void unique_name(const wchar_t *, const wchar_t *, const wchar_t *, wchar_t *, int);
static void refresh_primary_root(void);

static TNode g_nodes[4096];
static int g_nodeN;

/* ------------------------------------------------------------- helpers */

static int S(int v) { return MulDiv(v, g_dpi, 96); }

static void wjoin(wchar_t *out, int cap, const wchar_t *a, const wchar_t *b)
{
    if (!b || !b[0]) _snwprintf(out, cap, L"%s", a);
    else if (!a || !a[0]) _snwprintf(out, cap, L"%s", b);
    else _snwprintf(out, cap, L"%s\\%s", a, b);
    out[cap - 1] = 0;
}

static void rel_parent(const wchar_t *rel, wchar_t *out, int cap)
{
    const wchar_t *p = wcsrchr(rel, L'\\');
    if (!p) { out[0] = 0; return; }
    _snwprintf(out, cap, L"%.*s", (int)(p - rel), rel);
    out[cap - 1] = 0;
}

static const wchar_t *rel_leaf(const wchar_t *rel)
{
    const wchar_t *p = wcsrchr(rel, L'\\');
    return p ? p + 1 : rel;
}

/* -------------------------------------------------------- text formats
   MarkNote is still a Markdown notebook first, but a vault can legitimately
   contain plain text, JSON, YAML, source code and HTML. Formats are grouped
   so the menu can offer a short, understandable choice instead of 50 one-off
   checkboxes. Only extensions in this table are ever offered to the tree. */
enum {
    FMT_GROUP_MD = 0, FMT_GROUP_TEXT, FMT_GROUP_DATA,
    FMT_GROUP_WEB, FMT_GROUP_CODE, FMT_GROUP_DOC, FMT_GROUP_COUNT
};

typedef struct { const wchar_t *ext; const wchar_t *label; int group; } FmtDef;

static const FmtDef g_fmts[] = {
    { L".md",       L"Markdown", FMT_GROUP_MD },
    { L".markdown", L"Markdown", FMT_GROUP_MD },
    { L".mdown",    L"Markdown", FMT_GROUP_MD },
    { L".mkd",      L"Markdown", FMT_GROUP_MD },

    { L".txt",      L"纯文本",   FMT_GROUP_TEXT },
    { L".text",     L"纯文本",   FMT_GROUP_TEXT },
    { L".log",      L"日志",     FMT_GROUP_TEXT },

    { L".json",     L"JSON",     FMT_GROUP_DATA },
    { L".jsonc",    L"JSONC",    FMT_GROUP_DATA },
    { L".yaml",     L"YAML",     FMT_GROUP_DATA },
    { L".yml",      L"YAML",     FMT_GROUP_DATA },
    { L".toml",     L"TOML",     FMT_GROUP_DATA },
    { L".ini",      L"INI",      FMT_GROUP_DATA },
    { L".conf",     L"配置",     FMT_GROUP_DATA },
    { L".csv",      L"CSV",      FMT_GROUP_DATA },
    { L".tsv",      L"TSV",      FMT_GROUP_DATA },
    { L".xml",      L"XML",      FMT_GROUP_DATA },

    { L".html",     L"HTML",     FMT_GROUP_WEB },
    { L".htm",      L"HTML",     FMT_GROUP_WEB },
    { L".css",      L"CSS",      FMT_GROUP_WEB },
    { L".scss",     L"SCSS",     FMT_GROUP_WEB },
    { L".less",     L"LESS",     FMT_GROUP_WEB },

    { L".c",        L"C",        FMT_GROUP_CODE },
    { L".h",        L"C 头文件", FMT_GROUP_CODE },
    { L".cpp",      L"C++",      FMT_GROUP_CODE },
    { L".hpp",      L"C++ 头文件", FMT_GROUP_CODE },
    { L".cs",       L"C#",       FMT_GROUP_CODE },
    { L".java",     L"Java",     FMT_GROUP_CODE },
    { L".py",       L"Python",   FMT_GROUP_CODE },
    { L".js",       L"JavaScript", FMT_GROUP_CODE },
    { L".mjs",      L"JavaScript", FMT_GROUP_CODE },
    { L".cjs",      L"JavaScript", FMT_GROUP_CODE },
    { L".ts",       L"TypeScript", FMT_GROUP_CODE },
    { L".tsx",      L"TypeScript", FMT_GROUP_CODE },
    { L".jsx",      L"JavaScript", FMT_GROUP_CODE },
    { L".go",       L"Go",       FMT_GROUP_CODE },
    { L".rs",       L"Rust",     FMT_GROUP_CODE },
    { L".php",      L"PHP",      FMT_GROUP_CODE },
    { L".rb",       L"Ruby",     FMT_GROUP_CODE },
    { L".lua",      L"Lua",      FMT_GROUP_CODE },
    { L".sql",      L"SQL",      FMT_GROUP_CODE },
    { L".sh",       L"Shell",    FMT_GROUP_CODE },
    { L".ps1",      L"PowerShell", FMT_GROUP_CODE },
    { L".bat",      L"Batch",    FMT_GROUP_CODE },
    { L".cmd",      L"Batch",    FMT_GROUP_CODE },
    { L".vue",      L"Vue",      FMT_GROUP_CODE },
    { L".kt",       L"Kotlin",   FMT_GROUP_CODE },
    { L".swift",    L"Swift",    FMT_GROUP_CODE },
    { L".dart",     L"Dart",     FMT_GROUP_CODE },

    { L".rst",      L"reStructuredText", FMT_GROUP_DOC },
    { L".adoc",     L"AsciiDoc", FMT_GROUP_DOC },
    { L".org",      L"Org",      FMT_GROUP_DOC },
    { L".tex",      L"LaTeX",    FMT_GROUP_DOC },
    { L".textile",  L"Textile",  FMT_GROUP_DOC },
    { L".wiki",     L"Wiki",     FMT_GROUP_DOC }
};

#define FMT_COUNT ((int)(sizeof(g_fmts) / sizeof(g_fmts[0])))

static int fmt_index_of_name(const wchar_t *name)
{
    const wchar_t *dot;
    int i;
    if (!name) return -1;
    dot = wcsrchr(name, L'.');
    if (!dot || dot == name || !dot[1]) return -1;
    for (i = 0; i < FMT_COUNT; i++)
        if (!_wcsicmp(dot, g_fmts[i].ext)) return i;
    return -1;
}

static int fmt_index_of_path(const wchar_t *path)
{
    return fmt_index_of_name(rel_leaf(path ? path : L""));
}

static unsigned long long fmt_group_mask(int group)
{
    unsigned long long m = 0;
    int i;
    for (i = 0; i < FMT_COUNT; i++)
        if (g_fmts[i].group == group) m |= (1ULL << i);
    return m;
}

static int fmt_group_on(int group)
{
    unsigned long long m = fmt_group_mask(group);
    return m && (g_fmtMask & m) == m;
}

static void fmt_set_default(void)
{
    /* Markdown only. Plain text and the other families are one menu click
       away; a fresh vault stays clean even if it sits in a code folder. */
    g_fmtMask = fmt_group_mask(FMT_GROUP_MD);
}

static void fmt_set_all(void)
{
    g_fmtMask = (FMT_COUNT >= 64) ? ~0ULL : ((1ULL << FMT_COUNT) - 1);
}

static int fmt_path_enabled(const wchar_t *path)
{
    int i = fmt_index_of_path(path);
    return i >= 0 && (g_fmtMask & (1ULL << i)) != 0;
}

static int fmt_path_is_markdown(const wchar_t *path)
{
    int i = fmt_index_of_path(path);
    return i >= 0 && g_fmts[i].group == FMT_GROUP_MD;
}

static const wchar_t *fmt_ext_for_path(const wchar_t *path)
{
    int i = fmt_index_of_path(path);
    return i >= 0 ? g_fmts[i].ext : L".md";
}

static const wchar_t *fmt_name_for_path(const wchar_t *path)
{
    int i = fmt_index_of_path(path);
    return i >= 0 ? g_fmts[i].label : L"未选择";
}

static const char *fmt_render_mode(const wchar_t *path)
{
    int i = fmt_index_of_path(path);
    if (i < 0) return "text";
    if (g_fmts[i].group == FMT_GROUP_MD) return "markdown";
    if (!_wcsicmp(g_fmts[i].ext, L".html") || !_wcsicmp(g_fmts[i].ext, L".htm"))
        return "html";
    if (g_fmts[i].group == FMT_GROUP_TEXT) return "text";
    return "code";
}

/* Title / tree stem: Markdown hides .md like OneNote page names; other
   formats keep their extension so notes.json and notes.txt stay distinct. */
static void fmt_stem(const wchar_t *name, wchar_t *out, int cap)
{
    _snwprintf(out, (size_t)cap, L"%s", name ? name : L"");
    if (fmt_index_of_name(out) >= 0) {
        wchar_t *dot = wcsrchr(out, L'.');
        if (dot && dot != out) *dot = 0;
    }
    out[cap - 1] = 0;
}

static void fmt_note_label(const wchar_t *path, wchar_t *out, int cap)
{
    const wchar_t *leaf = rel_leaf(path ? path : L"");
    if (fmt_path_is_markdown(path)) fmt_stem(leaf, out, cap);
    else _snwprintf(out, (size_t)cap, L"%s", leaf);
    out[cap - 1] = 0;
}

static int fmt_skip_dir(const wchar_t *name)
{
    /* These are tool folders, not note folders. Skipping them keeps a code
       project from turning the tree into thousands of dependency files. */
    return !_wcsicmp(name, L"node_modules") ||
           !_wcsicmp(name, L"__pycache__") ||
           !_wcsicmp(name, L".venv") ||
           !_wcsicmp(name, L"venv") ||
           !_wcsicmp(name, L".git") ||
           !_wcsicmp(name, L".svn");
}

static int path_is_abs(const wchar_t *p)
{
    if (!p || !p[0]) return 0;
    if (((p[0] >= L'A' && p[0] <= L'Z') || (p[0] >= L'a' && p[0] <= L'z')) && p[1] == L':')
        return 1;
    if (p[0] == L'\\' && p[1] == L'\\') return 1;
    return 0;
}

static int path_eq(const wchar_t *a, const wchar_t *b)
{
    return a && b && a[0] && b[0] && _wcsicmp(a, b) == 0;
}

/* "is child inside dir (or dir itself)" */
static int path_under(const wchar_t *child, const wchar_t *dir)
{
    size_t n;
    if (!child || !dir || !child[0] || !dir[0]) return 0;
    n = wcslen(dir);
    if (_wcsnicmp(child, dir, n)) return 0;
    if (!child[n]) return 1;
    return child[n] == L'\\' || child[n] == L'/';
}

/* Notes are stored as absolute paths; anything relative (".trash") is still
   resolved against the primary root so older call sites keep working. */
static void rel_to_full(const wchar_t *rel, wchar_t *out, int cap)
{
    if (path_is_abs(rel)) {
        _snwprintf(out, (size_t)cap, L"%s", rel);
        out[cap - 1] = 0;
        return;
    }
    wjoin(out, cap, g_root, rel);
}

static int hidden_has(const wchar_t *full)
{
    int i;
    for (i = 0; i < g_hiddenN; i++)
        if (path_eq(full, g_hidden[i])) return 1;
    return 0;
}

static void hidden_add(const wchar_t *full)
{
    int i;
    if (!full || !full[0] || g_hiddenN >= MAX_HIDDEN) return;
    for (i = 0; i < g_hiddenN; i++)
        if (path_eq(full, g_hidden[i])) return;
    _snwprintf(g_hidden[g_hiddenN], MAX_PATH_LEN, L"%s", full);
    g_hiddenN++;
}

static int root_index_of(const wchar_t *path)
{
    int i;
    for (i = 0; i < g_rootN; i++)
        if (path_eq(g_roots[i].path, path)) return i;
    return -1;
}

/* which places the user folded away; survives restarts */
static int path_exists(const wchar_t *p);
static int collapsed_has(const wchar_t *path)
{
    int i;
    for (i = 0; i < g_collapsedN; i++)
        if (path_eq(g_collapsed[i], path)) return 1;
    return 0;
}

static void collapsed_set(const wchar_t *path, int collapse)
{
    int i, j;
    if (!path || !path[0]) return;
    if (collapse) {
        if (collapsed_has(path) || g_collapsedN >= MAX_FOLD_STATE) return;
        _snwprintf(g_collapsed[g_collapsedN], MAX_PATH_LEN, L"%s", path);
        g_collapsedN++;
    } else {
        for (i = 0; i < g_collapsedN; i++) {
            if (path_eq(g_collapsed[i], path)) {
                for (j = i; j < g_collapsedN - 1; j++)
                    _snwprintf(g_collapsed[j], MAX_PATH_LEN, L"%s", g_collapsed[j + 1]);
                g_collapsedN--;
                return;
            }
        }
    }
}

/* folders the user opened by hand; stored so the next launch can honour it */
static int expanded_has(const wchar_t *path)
{
    int i;
    for (i = 0; i < g_expandedN; i++)
        if (path_eq(g_expanded[i], path)) return 1;
    return 0;
}

static void expanded_set(const wchar_t *path, int expand)
{
    int i, j;
    if (!path || !path[0]) return;
    if (expand) {
        if (expanded_has(path) || g_expandedN >= MAX_FOLD_STATE) return;
        _snwprintf(g_expanded[g_expandedN], MAX_PATH_LEN, L"%s", path);
        g_expandedN++;
    } else {
        for (i = 0; i < g_expandedN; i++) {
            if (path_eq(g_expanded[i], path)) {
                for (j = i; j < g_expandedN - 1; j++)
                    _snwprintf(g_expanded[j], MAX_PATH_LEN, L"%s", g_expanded[j + 1]);
                g_expandedN--;
                return;
            }
        }
    }
}

/* after a move/rename a remembered path must follow the file */
static void state_repath(const wchar_t *oldPrefix, const wchar_t *newPrefix)
{
    int i;
    wchar_t tmp[MAX_PATH_LEN];
    for (i = 0; i < g_collapsedN; i++) {
        if (!path_under(g_collapsed[i], oldPrefix) && !path_eq(g_collapsed[i], oldPrefix)) continue;
        _snwprintf(tmp, MAX_PATH_LEN, L"%s%s", newPrefix,
                   g_collapsed[i] + wcslen(oldPrefix));
        _snwprintf(g_collapsed[i], MAX_PATH_LEN, L"%s", tmp);
    }
    for (i = 0; i < g_expandedN; i++) {
        if (!path_under(g_expanded[i], oldPrefix) && !path_eq(g_expanded[i], oldPrefix)) continue;
        _snwprintf(tmp, MAX_PATH_LEN, L"%s%s", newPrefix,
                   g_expanded[i] + wcslen(oldPrefix));
        _snwprintf(g_expanded[i], MAX_PATH_LEN, L"%s", tmp);
    }
}

/* returns 1 when the *set* changed (a new entry), 0 when it only moved to the
   top: the tree is rebuilt for the former, which keeps clicking around the
   tree from flickering it */
static int recent_add(const wchar_t *path)
{
    int i, j;
    if (!path || !path[0] || !path_exists(path)) return 0;
    for (i = 0; i < g_recentN; i++)
        if (path_eq(g_recent[i], path)) break;
    if (i < g_recentN) {
        wchar_t tmp[MAX_REL];
        _snwprintf(tmp, MAX_REL, L"%s", g_recent[i]);
        for (j = i; j > 0; j--)
            _snwprintf(g_recent[j], MAX_REL, L"%s", g_recent[j - 1]);
        _snwprintf(g_recent[0], MAX_REL, L"%s", tmp);
        return 0;
    }
    for (j = (g_recentN < MAX_RECENT ? g_recentN : MAX_RECENT - 1); j > 0; j--)
        _snwprintf(g_recent[j], MAX_REL, L"%s", g_recent[j - 1]);
    _snwprintf(g_recent[0], MAX_REL, L"%s", path);
    if (g_recentN < MAX_RECENT) g_recentN++;
    return 1;
}

static void recent_prune(void)
{
    int i, j = 0;
    for (i = 0; i < g_recentN; i++) {
        if (!path_exists(g_recent[i])) continue;
        if (j != i) _snwprintf(g_recent[j], MAX_REL, L"%s", g_recent[i]);
        j++;
    }
    g_recentN = j;
}

static void recent_remove(const wchar_t *path)
{
    int i, j;
    for (i = 0; i < g_recentN; i++) {
        if (!path_eq(g_recent[i], path)) continue;
        for (j = i; j < g_recentN - 1; j++)
            _snwprintf(g_recent[j], MAX_REL, L"%s", g_recent[j + 1]);
        g_recentN--;
        return;
    }
}

/* the folder root that owns a path (longest match), -1 when the path is a
   file root or lives outside every folder root */
static int root_owning(const wchar_t *path)
{
    int i, best = -1;
    size_t bestLen = 0;
    for (i = 0; i < g_rootN; i++) {
        size_t n;
        if (g_roots[i].isFile) continue;
        if (!path_under(path, g_roots[i].path)) continue;
        n = wcslen(g_roots[i].path);
        if (n >= bestLen) { bestLen = n; best = i; }
    }
    return best;
}

/* true when a saved current note still belongs to one of the roots we are
   about to show; used to avoid carrying a stale note across --root. */
static int path_in_roots(const wchar_t *path)
{
    int i;
    if (!path || !path[0]) return 0;
    for (i = 0; i < g_rootN; i++) {
        if (g_roots[i].isFile) {
            if (path_eq(path, g_roots[i].path)) return 1;
        } else if (path_under(path, g_roots[i].path)) {
            return 1;
        }
    }
    return 0;
}

/* human label for a path: "根名 / 子目录 / 文件.md" when inside a folder root */
static void display_label(const wchar_t *full, wchar_t *out, int cap)
{
    int r = root_owning(full);
    out[0] = 0;
    if (r >= 0) {
        const wchar_t *base = g_roots[r].path;
        size_t n = wcslen(base);
        const wchar_t *rest = full + n;
        wchar_t tail[MAX_REL];
        size_t i = 0;
        while (*rest == L'\\' || *rest == L'/') rest++;
        while (rest[i] && i < MAX_REL - 1) {
            tail[i] = (rest[i] == L'\\') ? L'/' : rest[i];
            i++;
        }
        tail[i] = 0;
        if (tail[0]) _snwprintf(out, (size_t)cap, L"%s / %s", rel_leaf(base), tail);
        else _snwprintf(out, (size_t)cap, L"%s", rel_leaf(base));
    } else {
        _snwprintf(out, (size_t)cap, L"%s", full);
    }
    out[cap - 1] = 0;
}

static void trash_dir_for(const wchar_t *full, wchar_t *out, int cap)
{
    int r = root_owning(full);
    wchar_t base[MAX_PATH_LEN];
    if (r >= 0) _snwprintf(base, MAX_PATH_LEN, L"%s", g_roots[r].path);
    else {
        rel_parent(full, base, MAX_PATH_LEN);
        if (!base[0]) _snwprintf(base, MAX_PATH_LEN, L"%s", g_root);
    }
    wjoin(out, cap, base, L".trash");
}

static int path_exists(const wchar_t *p)
{
    return GetFileAttributesW(p) != INVALID_FILE_ATTRIBUTES;
}

static int path_isdir(const wchar_t *p)
{
    DWORD a = GetFileAttributesW(p);
    return a != INVALID_FILE_ATTRIBUTES && (a & FILE_ATTRIBUTE_DIRECTORY);
}

static int read_text(const wchar_t *path, wchar_t **out)
{
    HANDLE h;
    DWORD size = 0, rd = 0;
    char *buf;
    wchar_t *w;
    int wlen, i, j, skip = 0;

    *out = NULL;
    h = CreateFileW(path, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, NULL,
                    OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);
    if (h == INVALID_HANDLE_VALUE) return 0;
    size = GetFileSize(h, NULL);
    buf = (char *)malloc(size + 4);
    if (!buf) { CloseHandle(h); return 0; }
    if (!ReadFile(h, buf, size, &rd, NULL)) rd = 0;
    CloseHandle(h);
    buf[rd] = 0;
    if ((unsigned char)buf[0] == 0xEF && (unsigned char)buf[1] == 0xBB &&
        (unsigned char)buf[2] == 0xBF) skip = 3;

    if (rd >= 2 && (unsigned char)buf[0] == 0xFF && (unsigned char)buf[1] == 0xFE) {
        /* UTF-16LE with BOM: old Windows editors still produce these */
        wlen = (int)((rd - 2) / 2);
        w = (wchar_t *)malloc(sizeof(wchar_t) * (size_t)(wlen + 2));
        if (!w) { free(buf); return 0; }
        memcpy(w, buf + 2, (size_t)wlen * sizeof(wchar_t));
        w[wlen] = 0;
    } else if (rd <= (DWORD)skip) {
        wlen = 0;
        w = (wchar_t *)malloc(sizeof(wchar_t) * 2);
        if (!w) { free(buf); return 0; }
        w[0] = 0;
    } else {
        wlen = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, buf + skip, (int)rd - skip, NULL, 0);
        if (wlen > 0) {
            w = (wchar_t *)malloc(sizeof(wchar_t) * (size_t)(wlen + 2));
            if (!w) { free(buf); return 0; }
            MultiByteToWideChar(CP_UTF8, 0, buf + skip, (int)rd - skip, w, wlen);
        } else {
            /* not valid UTF-8: fall back to the ANSI code page (GBK on zh-CN)
               so legacy notes open readable instead of turning into mojibake */
            wlen = MultiByteToWideChar(CP_ACP, 0, buf + skip, (int)rd - skip, NULL, 0);
            if (wlen <= 0) { free(buf); return 0; }
            w = (wchar_t *)malloc(sizeof(wchar_t) * (size_t)(wlen + 2));
            if (!w) { free(buf); return 0; }
            MultiByteToWideChar(CP_ACP, 0, buf + skip, (int)rd - skip, w, wlen);
        }
        w[wlen] = 0;
    }
    free(buf);

    /* LF -> CRLF for the EDIT control; leave existing CRLF alone */
    {
        wchar_t *n = (wchar_t *)malloc(sizeof(wchar_t) * (wlen * 2 + 4));
        if (!n) { *out = w; return 1; }
        j = 0;
        for (i = 0; i < wlen; i++) {
            if (w[i] == L'\r' && i + 1 < wlen && w[i + 1] == L'\n') continue;
            if (w[i] == L'\n') { n[j++] = L'\r'; n[j++] = L'\n'; }
            else n[j++] = w[i];
        }
        n[j] = 0;
        free(w);
        *out = n;
    }
    return 1;
}

static int write_text(const wchar_t *path, const wchar_t *text)
{
    HANDLE h;
    int n, i, j = 0, blen, ok = 0;
    char *buf;
    DWORD wr = 0;
    wchar_t *tmp;
    wchar_t tmpPath[MAX_PATH_LEN + 8];

    n = (int)wcslen(text);
    tmp = (wchar_t *)malloc(sizeof(wchar_t) * (n + 2));
    if (!tmp) return 0;
    for (i = 0; i < n; i++) {
        if (text[i] == L'\r') continue;
        tmp[j++] = text[i];
    }
    tmp[j] = 0;

    blen = WideCharToMultiByte(CP_UTF8, 0, tmp, j, NULL, 0, NULL, NULL);
    buf = (char *)malloc(blen + 2);
    if (!buf) { free(tmp); return 0; }
    WideCharToMultiByte(CP_UTF8, 0, tmp, j, buf, blen, NULL, NULL);
    free(tmp);

    /* Atomic save: write a sibling temp file, flush it, then swap it in.
       A crash or power loss can therefore never leave a half-written .md. */
    _snwprintf(tmpPath, MAX_PATH_LEN + 8, L"%s.~new", path);
    h = CreateFileW(tmpPath, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS,
                    FILE_ATTRIBUTE_NORMAL, NULL);
    if (h == INVALID_HANDLE_VALUE) { free(buf); return 0; }
    ok = WriteFile(h, buf, blen, &wr, NULL) && wr == (DWORD)blen && FlushFileBuffers(h);
    CloseHandle(h);
    free(buf);
    if (!ok) { DeleteFileW(tmpPath); return 0; }
    if (!MoveFileExW(tmpPath, path, MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
        DeleteFileW(tmpPath);
        return 0;
    }
    return 1;
}

static void ensure_dir(const wchar_t *p)
{
    if (!path_exists(p)) CreateDirectoryW(p, NULL);
}

static int cmp_entry(const void *a, const void *b)
{
    const Entry *x = (const Entry *)a, *y = (const Entry *)b;
    if (x->isDir != y->isDir) return y->isDir - x->isDir;
    return _wcsicmp(x->name, y->name);
}

static int list_entries(const wchar_t *dir, Entry *ents, int max)
{
    WIN32_FIND_DATAW fd;
    HANDLE h;
    wchar_t pat[MAX_PATH_LEN];
    int n = 0;

    wjoin(pat, MAX_PATH_LEN, dir, L"*");
    h = FindFirstFileW(pat, &fd);
    if (h == INVALID_HANDLE_VALUE) return 0;
    do {
        if (!wcscmp(fd.cFileName, L".") || !wcscmp(fd.cFileName, L"..")) continue;
        if (fd.dwFileAttributes & FILE_ATTRIBUTE_HIDDEN) continue;
        if (n >= max) break;
        if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) {
            if (!_wcsicmp(fd.cFileName, L".trash")) continue;
            if (fmt_skip_dir(fd.cFileName)) continue;
            _snwprintf(ents[n].name, 260, L"%s", fd.cFileName);
            ents[n].isDir = 1;
            n++;
        } else {
            if (fmt_path_enabled(fd.cFileName)) {
                _snwprintf(ents[n].name, 260, L"%s", fd.cFileName);
                ents[n].isDir = 0;
                n++;
            }
        }
    } while (FindNextFileW(h, &fd));
    FindClose(h);
    if (n > 1) qsort(ents, n, sizeof(Entry), cmp_entry);
    return n;
}

static void count_trash(void)
{
    WIN32_FIND_DATAW fd;
    HANDLE h;
    wchar_t pat[MAX_PATH_LEN], trash[MAX_PATH_LEN];
    int n = 0, i;

    for (i = 0; i < g_rootN; i++) {
        if (g_roots[i].isFile) continue;
        wjoin(trash, MAX_PATH_LEN, g_roots[i].path, L".trash");
        wjoin(pat, MAX_PATH_LEN, trash, L"*");
        h = FindFirstFileW(pat, &fd);
        if (h == INVALID_HANDLE_VALUE) continue;
        do {
            if (wcscmp(fd.cFileName, L".") && wcscmp(fd.cFileName, L"..")) n++;
        } while (FindNextFileW(h, &fd));
        FindClose(h);
    }
    g_trashCount = n;
}

/* ---------------------------------------------------------------- tree */

static HTREEITEM tree_add(HTREEITEM parent, HTREEITEM after, const wchar_t *label,
                          const wchar_t *rel, int isDir, int expand, int isRoot)
{
    TVINSERTSTRUCTW is;
    int idx;

    if (g_nodeN >= 4096) return NULL;
    idx = g_nodeN++;
    g_nodes[idx].h = NULL;
    _snwprintf(g_nodes[idx].rel, MAX_REL, L"%s", rel);
    g_nodes[idx].isDir = isDir;
    g_nodes[idx].isRoot = isRoot;

    ZeroMemory(&is, sizeof(is));
    is.hParent = parent;
    is.hInsertAfter = after;
    is.item.mask = TVIF_TEXT | TVIF_PARAM | TVIF_IMAGE | TVIF_SELECTEDIMAGE;
    is.item.iImage = (isDir ? g_iconFolder : g_iconNote);
    is.item.iSelectedImage = is.item.iImage;
    if (isRoot) {
        is.item.mask |= TVIF_STATE;
        is.item.state = TVIS_BOLD;
        is.item.stateMask = TVIS_BOLD;
    }
    is.item.pszText = (LPWSTR)label;
    is.item.lParam = idx;
    is.itemex.hItem = NULL;
    g_nodes[idx].h = (HTREEITEM)SendMessageW(g_tree, TVM_INSERTITEMW, 0, (LPARAM)&is);
    if (expand) SendMessageW(g_tree, TVM_EXPAND, TVE_EXPAND, (LPARAM)g_nodes[idx].h);
    return g_nodes[idx].h;
}

static void build_dir(const wchar_t *rel, HTREEITEM parent, int depth)
{
    Entry *ents;
    wchar_t full[MAX_PATH_LEN], childRel[MAX_REL], label[300];
    int n, i;

    ents = (Entry *)malloc(sizeof(Entry) * 512);
    if (!ents) return;
    rel_to_full(rel, full, MAX_PATH_LEN);
    n = list_entries(full, ents, 512);
    for (i = 0; i < n; i++) {
        if (rel[0]) _snwprintf(childRel, MAX_REL, L"%s\\%s", rel, ents[i].name);
        else _snwprintf(childRel, MAX_REL, L"%s", ents[i].name);
        childRel[MAX_REL - 1] = 0;
        if (hidden_has(childRel)) continue;   /* removed from the list by hand */
        if (ents[i].isDir) {
            HTREEITEM dh;
            g_folderCount++;
            _snwprintf(label, 300, L"%s", ents[i].name);
            /* expand after the children exist: TVM_EXPAND on a childless item
               is a no-op, which used to leave every folder closed on startup */
            dh = tree_add(parent, TVI_LAST, label, childRel, 1, 0, 0);
            build_dir(childRel, dh, depth + 1);
            if (dh && !g_noAutoExpand) {
                wchar_t childFull[MAX_PATH_LEN];
                int want = (depth < 1);   /* one level open by default */
                rel_to_full(childRel, childFull, MAX_PATH_LEN);
                if (collapsed_has(childFull)) want = 0;
                else if (expanded_has(childFull)) want = 1;
                if (want) {
                    BOOL hasChild = SendMessageW(g_tree, TVM_GETNEXTITEM, TVGN_CHILD, (LPARAM)dh) != 0;
                    if (hasChild) SendMessageW(g_tree, TVM_EXPAND, TVE_EXPAND, (LPARAM)dh);
                }
            }
        } else {
            g_noteCount++;
            fmt_note_label(ents[i].name, label, 300);
            tree_add(parent, TVI_LAST, label, childRel, 0, 0, 0);
        }
    }
    free(ents);
}

static int note_matches(const wchar_t *rel, const wchar_t *needle)
{
    wchar_t full[MAX_PATH_LEN], *text;
    const wchar_t *leaf = rel_leaf(rel);
    int hit = 0;

    if (StrStrIW(leaf, needle)) return 1;
    rel_to_full(rel, full, MAX_PATH_LEN);
    if (!read_text(full, &text)) return 0;
    if (StrStrIW(text, needle)) hit = 1;
    free(text);
    return hit;
}

static void collect_matches(const wchar_t *rel, const wchar_t *needle,
                            wchar_t rels[][MAX_REL], int max, int *n)
{
    Entry *ents;
    wchar_t full[MAX_PATH_LEN], childRel[MAX_REL];
    int cnt, i;

    ents = (Entry *)malloc(sizeof(Entry) * 512);
    if (!ents) return;
    rel_to_full(rel, full, MAX_PATH_LEN);
    cnt = list_entries(full, ents, 512);
    for (i = 0; i < cnt && *n < max; i++) {
        if (rel[0]) _snwprintf(childRel, MAX_REL, L"%s\\%s", rel, ents[i].name);
        else _snwprintf(childRel, MAX_REL, L"%s", ents[i].name);
        childRel[MAX_REL - 1] = 0;
        if (hidden_has(childRel)) continue;
        if (ents[i].isDir) collect_matches(childRel, needle, rels, max, n);
        else if (note_matches(childRel, needle)) {
            _snwprintf(rels[*n], MAX_REL, L"%s", childRel);
            (*n)++;
        }
    }
    free(ents);
}

static void rebuild_tree(void)
{
    wchar_t keep[MAX_REL], label[600];
    int ri;

    _snwprintf(keep, MAX_REL, L"%s", g_curNote);
    g_buildingTree = 1;
    g_nodeN = 0;
    g_noteCount = 0;
    g_folderCount = 0;
    g_hits = 0;
    SendMessageW(g_tree, TVM_DELETEITEM, 0, (LPARAM)TVI_ROOT);
    count_trash();

    if (g_filter[0]) {
        static wchar_t rels[300][MAX_REL];
        int n = 0, i;
        HTREEITEM rootH;
        for (ri = 0; ri < g_rootN && n < 300; ri++) {
            if (g_roots[ri].isFile) {
                if (note_matches(g_roots[ri].path, g_filter)) {
                    _snwprintf(rels[n], MAX_REL, L"%s", g_roots[ri].path);
                    n++;
                }
            } else {
                collect_matches(g_roots[ri].path, g_filter, rels, 300, &n);
            }
        }
        g_hits = n;
        _snwprintf(label, 600, L"搜索结果：%d 篇", n);
        rootH = tree_add(TVI_ROOT, TVI_LAST, label, L"", 1, 1, 0);
        for (i = 0; i < n; i++) {
            wchar_t shown[MAX_REL + 300];
            display_label(rels[i], shown, MAX_REL + 300);
            tree_add(rootH, TVI_LAST, shown, rels[i], 0, 0, 0);
        }
    } else {
        recent_prune();
        if (g_recentN && !g_filter[0]) {
            HTREEITEM rh = NULL;
            for (ri = 0; ri < g_recentN; ri++) {
                wchar_t shown[MAX_REL + 300];
                int before = g_nodeN;
                /* the list lives inside the workspace tree, so only entries that
                   belong to an open place are shown here */
                if (root_owning(g_recent[ri]) < 0) continue;
                if (!fmt_path_enabled(g_recent[ri])) continue;
                if (!rh) rh = tree_add(TVI_ROOT, TVI_LAST, L"最近打开", L"", 1, 1, 0);
                display_label(g_recent[ri], shown, MAX_REL + 300);
                tree_add(rh, TVI_LAST, shown, g_recent[ri], 0, 0, 0);
                if (g_nodeN > before) g_nodes[before].isRecent = 1;
            }
        }
        for (ri = 0; ri < g_rootN; ri++) {
            if (g_roots[ri].isFile) {
                wchar_t leaf[300];
                if (!fmt_path_enabled(g_roots[ri].path)) continue;
                fmt_note_label(g_roots[ri].path, leaf, 300);
                tree_add(TVI_ROOT, TVI_LAST, leaf, g_roots[ri].path, 0, 0, 1);
                g_noteCount++;
            } else {
                HTREEITEM rh;
                const wchar_t *nm = rel_leaf(g_roots[ri].path);
                int expand = collapsed_has(g_roots[ri].path) ? 0 : 1;
                _snwprintf(label, 600, L"%s", nm && nm[0] ? nm : g_roots[ri].path);
                rh = tree_add(TVI_ROOT, TVI_LAST, label, g_roots[ri].path, 1, 0, 1);
                build_dir(g_roots[ri].path, rh, 0);
                if (rh && expand && !g_noAutoExpand) {
                    BOOL hasChild = SendMessageW(g_tree, TVM_GETNEXTITEM, TVGN_CHILD, (LPARAM)rh) != 0;
                    if (hasChild) SendMessageW(g_tree, TVM_EXPAND, TVE_EXPAND, (LPARAM)rh);
                }
            }
        }
        if (g_rootN == 0)
            tree_add(TVI_ROOT, TVI_LAST, L"（没有打开的位置 · 文件 > 打开目录）", L"", 1, 1, 0);
    }

    /* restore selection */
    if (keep[0]) {
        int i;
        for (i = 0; i < g_nodeN; i++) {
            if (!g_nodes[i].isDir && path_eq(g_nodes[i].rel, keep)) {
                HTREEITEM it;
                SendMessageW(g_tree, TVM_SELECTITEM, TVGN_CARET, (LPARAM)g_nodes[i].h);
                if (!g_noAutoExpand) {
                    for (it = g_nodes[i].h; it;) {
                        HTREEITEM par = (HTREEITEM)SendMessageW(g_tree, TVM_GETNEXTITEM, TVGN_PARENT, (LPARAM)it);
                        if (!par) break;
                        SendMessageW(g_tree, TVM_EXPAND, TVE_EXPAND, (LPARAM)par);
                        it = par;
                    }
                    /* ENSUREVISIBLE silently expands every parent, so it must be
                       skipped as well while "collapse all" is in effect */
                    SendMessageW(g_tree, TVM_ENSUREVISIBLE, 0, (LPARAM)g_nodes[i].h);
                }
                break;
            }
        }
    }
    g_buildingTree = 0;
}

static void tree_select_rel(const wchar_t *rel)
{
    int i;
    for (i = 0; i < g_nodeN; i++) {
        if (path_eq(g_nodes[i].rel, rel)) {
            HTREEITEM it;
            SendMessageW(g_tree, TVM_SELECTITEM, TVGN_CARET, (LPARAM)g_nodes[i].h);
            if (!g_noAutoExpand) {
                for (it = g_nodes[i].h; it;) {
                    HTREEITEM par = (HTREEITEM)SendMessageW(g_tree, TVM_GETNEXTITEM, TVGN_PARENT, (LPARAM)it);
                    if (!par) break;
                    SendMessageW(g_tree, TVM_EXPAND, TVE_EXPAND, (LPARAM)par);
                    it = par;
                }
                SendMessageW(g_tree, TVM_ENSUREVISIBLE, 0, (LPARAM)g_nodes[i].h);
            }
            return;
        }
    }
}

static TNode *node_of(HTREEITEM h)
{
    TVITEMW it;
    int idx;
    ZeroMemory(&it, sizeof(it));
    it.mask = TVIF_PARAM | TVIF_HANDLE;
    it.hItem = h;
    if (!SendMessageW(g_tree, TVM_GETITEMW, 0, (LPARAM)&it)) return NULL;
    idx = (int)it.lParam;
    if (idx < 0 || idx >= g_nodeN) return NULL;
    return &g_nodes[idx];
}

/* -------------------------------------------------------------- document */

static void set_label(HWND h, const wchar_t *text)
{
    SetWindowTextW(h, text);
}

static void update_status(void)
{
    wchar_t buf[300], t[64];
    int len = GetWindowTextLengthW(g_editor);
    int lines = (int)SendMessageW(g_editor, EM_GETLINECOUNT, 0, 0);

    if (!g_curNote[0]) {
        set_label(g_status, L"未打开笔记");
        return;
    }
    if (g_dirty) _snwprintf(t, 64, L"编辑中…");
    else if (g_savedTs) {
        struct tm *lt = localtime(&g_savedTs);
        _snwprintf(t, 64, L"已保存 %02d:%02d:%02d", lt->tm_hour, lt->tm_min, lt->tm_sec);
    } else _snwprintf(t, 64, L"已打开");

    _snwprintf(buf, 300, L"%s   ·   %s   ·   %d 字   ·   %d 行%s", t,
               fmt_name_for_path(g_curNote), len, lines,
               g_autosave ? L"" : L"   ·   自动保存已关");
    if (g_dual && g_curNote2[0]) {
        wchar_t extra[120];
        _snwprintf(extra, 120, L"   ·   副栏 %d 字%s", GetWindowTextLengthW(g_editor2),
                   g_dirty2 ? L"（未保存）" : L"");
        wcscat(buf, extra);
    }
    set_label(g_status, buf);
}

static int save_note_direct(void);
static int file_mtime(const wchar_t *full, FILETIME *ft);
static void set_view(int mode);
static void remember_disk_state(void);
static void render_rendered(void);
static LRESULT CALLBACK editor_proc(HWND h, UINT m, WPARAM wp, LPARAM lp, UINT_PTR id, DWORD_PTR ref);
static void after_insert(void);
static void save_settings(void);
static void load_settings(void);
static void update_caption(void);
static void rebuild_tree(void);
static void tree_select_rel(const wchar_t *rel);
static int remove_place(int idx);
static void open_path(const wchar_t *path);
static void action_remove_from_list(void);
static void action_restore_hidden(void);
static void action_open_file(void);
static void action_open_parent(void);
static void note_dir(wchar_t *out, int cap);
static HMENU build_menu(void);
static void refresh_menu(void);
#ifdef UI_BRIDGE_ENABLE
static int state_provider(char *buf, int cap);
#endif

/* startup stage log: %TEMP%\marknote-start.log (diagnostics only). */
static void slog(const char *fmt, ...)
{
    wchar_t path[MAX_PATH_LEN];
    char buf[512];
    va_list ap;
    FILE *f;
    if (!GetEnvironmentVariableW(L"TEMP", path, MAX_PATH_LEN)) return;
    wcscat(path, L"\\marknote-start.log");
    f = _wfopen(path, L"a");
    if (!f) return;
    va_start(ap, fmt);
    vsnprintf(buf, sizeof(buf), fmt, ap);
    va_end(ap);
    fprintf(f, "%s\n", buf);
    fflush(f);
    fclose(f);
}

static void render_preview(void)
{
    /* the native preview only exists in 预览 mode; in the other views the
       editor / WebView2 renderer owns the pane, so skip the wasted layout */
    if (g_viewMode != 2) return;
    if (!g_curNote[0] && GetWindowTextLengthW(g_editor) == 0) return;
    wchar_t *text;
    int n;
    if (!IsWindow(g_preview)) return;
    n = GetWindowTextLengthW(g_editor);
    text = (wchar_t *)malloc(sizeof(wchar_t) * (n + 8));
    if (!text) return;
    GetWindowTextW(g_editor, text, n + 1);
    if (fmt_path_is_markdown(g_curNote))
        md_render(g_preview, text);
    else
        md_render_plain(g_preview, text, strcmp(fmt_render_mode(g_curNote), "text") != 0);
    free(text);
}

/* Current editor text as UTF-8 with LF-only line endings, malloc'd (caller frees). */
static char *editor_text_utf8(void)
{
    int n = GetWindowTextLengthW(g_editor), i, j = 0, blen;
    wchar_t *text, *tmp;
    char *buf;

    text = (wchar_t *)malloc(sizeof(wchar_t) * (size_t)(n + 8));
    if (!text) return NULL;
    GetWindowTextW(g_editor, text, n + 1);
    n = (int)wcslen(text);
    tmp = (wchar_t *)malloc(sizeof(wchar_t) * (size_t)(n + 2));
    if (!tmp) { free(text); return NULL; }
    for (i = 0; i < n; i++) {
        if (text[i] == L'\r') continue;
        tmp[j++] = text[i];
    }
    tmp[j] = 0;
    blen = WideCharToMultiByte(CP_UTF8, 0, tmp, j, NULL, 0, NULL, NULL);
    buf = (char *)malloc((size_t)blen + 2);
    if (buf) {
        WideCharToMultiByte(CP_UTF8, 0, tmp, j, buf, blen, NULL, NULL);
        buf[blen] = 0;
    }
    free(tmp);
    free(text);
    return buf;
}

/* file:/// URL of the folder holding the current note, so relative images resolve. */
static void note_base_url(wchar_t *out, int cap)
{
    wchar_t full[MAX_PATH_LEN];
    int i;

    out[0] = 0;
    if (!g_curNote[0]) return;
    rel_to_full(g_curNote, full, MAX_PATH_LEN);
    for (i = (int)wcslen(full) - 1; i >= 0; i--) {
        if (full[i] == L'\\' || full[i] == L'/') { full[i] = 0; break; }
    }
    for (i = 0; full[i]; i++) if (full[i] == L'\\') full[i] = L'/';
    _snwprintf(out, (size_t)cap, L"file:///%s/", full);
}

/* Vertical scroll sync for split view. The editor and WebView2 have completely
   different scroll models, so both sides are mapped to a 0..1 document ratio.
   A short guard prevents the two "scroll" notifications from echoing. */
static int editor_visible_lines(void)
{
    RECT rc;
    HDC dc;
    HFONT font;
    HGDIOBJ old;
    TEXTMETRICW tm;
    int lineH, visible;

    if (!IsWindow(g_editor)) return 1;
    GetClientRect(g_editor, &rc);
    dc = GetDC(g_editor);
    if (!dc) return 1;
    font = (HFONT)SendMessageW(g_editor, WM_GETFONT, 0, 0);
    old = font ? SelectObject(dc, font) : NULL;
    ZeroMemory(&tm, sizeof(tm));
    GetTextMetricsW(dc, &tm);
    if (old) SelectObject(dc, old);
    ReleaseDC(g_editor, dc);
    lineH = tm.tmHeight + tm.tmExternalLeading;
    if (lineH < 1) lineH = 1;
    visible = (rc.bottom - rc.top - S(4)) / lineH;
    if (visible < 1) visible = 1;
    return visible;
}

static double editor_scroll_ratio(void)
{
    int lines, first, visible, maxFirst;
    if (!IsWindow(g_editor)) return 0.0;
    lines = (int)SendMessageW(g_editor, EM_GETLINECOUNT, 0, 0);
    first = (int)SendMessageW(g_editor, EM_GETFIRSTVISIBLELINE, 0, 0);
    visible = editor_visible_lines();
    maxFirst = lines - visible;
    if (maxFirst <= 0) return 0.0;
    if (first < 0) first = 0;
    if (first > maxFirst) first = maxFirst;
    return (double)first / (double)maxFirst;
}

static void sync_preview_to_editor(double ratio)
{
    int lines, visible, maxFirst, first, target, delta;
    if (g_viewMode != 1 || !IsWindow(g_editor)) return;
    if (GetTickCount64() < g_scrollGuardUntil) return;
    if (ratio < 0.0) ratio = 0.0;
    if (ratio > 1.0) ratio = 1.0;
    lines = (int)SendMessageW(g_editor, EM_GETLINECOUNT, 0, 0);
    visible = editor_visible_lines();
    maxFirst = lines - visible;
    if (maxFirst <= 0) return;
    first = (int)SendMessageW(g_editor, EM_GETFIRSTVISIBLELINE, 0, 0);
    target = (int)(ratio * maxFirst + 0.5);
    delta = target - first;
    if (!delta) return;
    g_scrollGuardUntil = GetTickCount64() + 160;
    SendMessageW(g_editor, EM_LINESCROLL, 0, (LPARAM)delta);
}

static void sync_editor_to_preview(void)
{
    if (g_viewMode != 1 || !g_wv) return;
    if (GetTickCount64() < g_scrollGuardUntil) return;
    g_scrollGuardUntil = GetTickCount64() + 160;
    wv_scroll_to(g_wv, editor_scroll_ratio());
}

static void render_rendered(void)
{
    char *u8;
    wchar_t base[MAX_PATH_LEN + 16];
    double ratio;
    if (!g_wv) return;
    u8 = editor_text_utf8();
    if (!u8) return;
    note_base_url(base, MAX_PATH_LEN + 16);
    ratio = (g_viewMode == 1) ? editor_scroll_ratio() : 0.0;
    wv_render_at_mode(g_wv, u8, base, ratio,
                      g_curNote[0] ? fmt_render_mode(g_curNote) : "markdown");
    free(u8);
}

static void update_pane_labels(void)
{
    wchar_t b[400], leaf[300];
    if (!g_pane1 || !g_pane2) return;
    if (g_curNote[0]) {
        fmt_note_label(g_curNote, leaf, 300);
        _snwprintf(b, 400, L"主 · %s%s", leaf, g_dirty ? L"  ●" : L"");
    } else {
        wcscpy(b, L"主 · 未打开");
    }
    set_label(g_pane1, b);
    if (g_curNote2[0]) {
        fmt_note_label(g_curNote2, leaf, 300);
        _snwprintf(b, 400, L"副 · %s%s", leaf, g_dirty2 ? L"  ●" : L"");
    } else {
        wcscpy(b, L"副 · 未打开");
    }
    set_label(g_pane2, b);
}

static const wchar_t *active_note_path(void)
{
    if (g_dual && g_activePane == 1 && g_curNote2[0]) return g_curNote2;
    return g_curNote;
}

static void leaf_stem(const wchar_t *path, wchar_t *out, int cap)
{
    fmt_stem(rel_leaf(path ? path : L""), out, cap);
}

static void update_header(void)
{
    wchar_t leaf[300], path[MAX_REL + 16];
    const wchar_t *cur = active_note_path();

    if (!cur[0]) {
        set_label(g_title, L"选择或新建一篇笔记");
        EnableWindow(g_title, FALSE);
        set_label(g_path, g_rootN ? L"" : L"文件 > 打开目录，或把文本文件直接拖进来");
        return;
    }
    EnableWindow(g_title, TRUE);
    leaf_stem(cur, leaf, 300);
    set_label(g_title, leaf);

    display_label(cur, path, MAX_REL + 16);
    /* in dual mode the two pane headers name both documents, so the header
       stays one line instead of repeating them */
    set_label(g_path, path);
    update_pane_labels();
}

static void load_note(const wchar_t *rel, int force)
{
    wchar_t full[MAX_PATH_LEN], *text;

    if (!rel || !rel[0]) return;
    if (!force && path_eq(g_curNote, rel)) return;

    /* Do not replace the editor with another note when the current buffer
       could not be written. Returning keeps both the text and its path intact;
       the status line already explains why the save failed. */
    if (g_dirty && g_curNote[0] && !save_note_direct()) {
        tree_select_rel(g_curNote);   /* put the tree caret back on the open note */
        return;
    }

    rel_to_full(rel, full, MAX_PATH_LEN);
    if (!read_text(full, &text)) {
        set_label(g_status, L"读取失败");
        return;
    }
    g_suppressChange = 1;
    SetWindowTextW(g_editor, text);
    g_suppressChange = 0;
    free(text);

    _snwprintf(g_curNote, MAX_REL, L"%s", rel);
    g_dirty = 0;
    g_savedTs = time(NULL);
    remember_disk_state();
    if (recent_add(rel) && g_main) PostMessageW(g_main, WM_MN_REFRESH, 0, 0);
    update_header();
    update_status();
    render_preview();
    if (g_viewMode == 1 || g_viewMode == 3) render_rendered();
}

static int save_note_direct(void)
{
    wchar_t full[MAX_PATH_LEN], *text;
    int n;
    FILETIME ft;

    if (!g_curNote[0]) return 0;
    rel_to_full(g_curNote, full, MAX_PATH_LEN);
    /* Never silently overwrite a file that changed on disk after we loaded it.
       This check also runs for autosave, which is exactly the dangerous path. */
    if (g_diskKnown) {
        if (!file_mtime(full, &ft)) {
            g_extWarned = 1;
            set_label(g_status, L"冲突：磁盘文件已被删除，保存暂停（先处理冲突）");
            return 0;
        }
        if (ft.dwLowDateTime != g_diskTime.dwLowDateTime ||
            ft.dwHighDateTime != g_diskTime.dwHighDateTime) {
            g_extWarned = 1;
            set_label(g_status, L"冲突：磁盘文件已被外部修改，保存暂停（先处理冲突）");
            return 0;
        }
    }
    if (g_extWarned) {
        set_label(g_status, L"冲突未处理：重新载入外部版本，或保留本地内容覆盖外部版本");
        return 0;
    }
    n = GetWindowTextLengthW(g_editor);
    text = (wchar_t *)malloc(sizeof(wchar_t) * (n + 8));
    if (!text) return 0;
    GetWindowTextW(g_editor, text, n + 1);
    if (!write_text(full, text)) {
        free(text);
        set_label(g_status, L"保存失败：文件被占用或目录不可写（内容仍在编辑器里）");
        return 0;
    }
    free(text);
    g_dirty = 0;
    g_savedTs = time(NULL);
    remember_disk_state();
    update_status();
    return 1;
}

/* ------------------------------------------------------------- dual pane */

static int save_note2(void);

/* The second document is a full editor, not a read-only preview: two notes
   side by side in one window, each with its own dirty flag and its own save. */
static void load_note2(const wchar_t *path)
{
    wchar_t full[MAX_PATH_LEN], *text;

    if (!path || !path[0]) return;
    if (g_dirty2 && g_curNote2[0] && !save_note2()) return;
    rel_to_full(path, full, MAX_PATH_LEN);
    if (!read_text(full, &text)) {
        set_label(g_status, L"副栏读取失败：文件可能已被删除");
        return;
    }
    g_suppressChange2 = 1;
    SetWindowTextW(g_editor2, text);
    g_suppressChange2 = 0;
    free(text);
    _snwprintf(g_curNote2, MAX_PATH_LEN, L"%s", path);
    g_dirty2 = 0;
    update_header();
    update_status();
}

static int save_note2(void)
{
    wchar_t full[MAX_PATH_LEN], *text;
    int n;

    if (!g_curNote2[0]) return 0;
    n = GetWindowTextLengthW(g_editor2);
    text = (wchar_t *)malloc(sizeof(wchar_t) * (n + 8));
    if (!text) return 0;
    GetWindowTextW(g_editor2, text, n + 1);
    rel_to_full(g_curNote2, full, MAX_PATH_LEN);
    if (!write_text(full, text)) {
        free(text);
        set_label(g_status, L"副栏保存失败：文件被占用或目录不可写");
        return 0;
    }
    free(text);
    g_dirty2 = 0;
    update_status();
    return 1;
}

/* A destructive command must not continue with an unwritable buffer. Both
   panes are checked because the operation may rebuild the whole tree. */
static int save_all_dirty(void)
{
    if (g_dirty && g_curNote[0] && !save_note_direct()) return 0;
    if (g_dual && g_dirty2 && g_curNote2[0] && !save_note2()) return 0;
    return 1;
}

/* ---------------------------------------------------- page title = file name */

/* Windows reserves these device names even with an extension (CON.md). */
static int title_reserved(const wchar_t *name)
{
    static const wchar_t *bad[] = {
        L"CON", L"PRN", L"AUX", L"NUL",
        L"COM1", L"COM2", L"COM3", L"COM4", L"COM5", L"COM6", L"COM7", L"COM8", L"COM9",
        L"LPT1", L"LPT2", L"LPT3", L"LPT4", L"LPT5", L"LPT6", L"LPT7", L"LPT8", L"LPT9"
    };
    wchar_t base[300];
    int i, n = 0;
    while (name[n] && name[n] != L'.' && n < 299) { base[n] = name[n]; n++; }
    base[n] = 0;
    for (i = 0; i < (int)(sizeof(bad) / sizeof(bad[0])); i++)
        if (!_wcsicmp(base, bad[i])) return 1;
    return 0;
}

/* OneNote puts the caret in the page title after Ctrl+N and only names the
   page when you type. Here the page title *is* the .md file name, so Enter
   (or leaving the field) renames the file without touching its contents. */
static void title_commit(void)
{
    wchar_t typed[300], clean[300], oldPath[MAX_PATH_LEN], parent[MAX_PATH_LEN];
    wchar_t finalName[300], newPath[MAX_PATH_LEN], curStem[300], msg[500];
    const wchar_t *cur = active_note_path();
    int i, o = 0, start = 0, active2;
    size_t n;

    if (!cur[0] || !g_title || !IsWindow(g_title)) return;
    GetWindowTextW(g_title, typed, 300);
    while (typed[start] == L' ' || typed[start] == L'\t') start++;
    n = wcslen(typed);
    while (n > (size_t)start && (typed[n - 1] == L' ' || typed[n - 1] == L'\t')) typed[--n] = 0;
    {
        wchar_t stem[300];
        fmt_stem(typed, stem, 300);
        wcscpy(typed, stem);
    }

    for (i = start; typed[i] && o < 240; i++) {
        wchar_t c = typed[i];
        if (c == L'\\' || c == L'/' || c == L':' || c == L'*' || c == L'?' ||
            c == L'"' || c == L'<' || c == L'>' || c == L'|') c = L'-';
        if (c < 32) continue;
        clean[o++] = c;
    }
    clean[o] = 0;
    while (o > 0 && (clean[o - 1] == L' ' || clean[o - 1] == L'.')) clean[--o] = 0;
    if (!o) wcscpy(clean, L"未命名笔记");
    if (title_reserved(clean) && wcslen(clean) < 240) wcscat(clean, L"-");

    leaf_stem(cur, curStem, 300);
    if (!_wcsicmp(clean, curStem)) {
        set_label(g_title, curStem);
        return;
    }

    active2 = (g_dual && g_activePane == 1 && path_eq(cur, g_curNote2));
    if (active2) {
        if (g_dirty2 && !save_note2()) { update_header(); return; }
    } else if (g_dirty && !save_note_direct()) {
        update_header();
        return;
    }

    _snwprintf(oldPath, MAX_PATH_LEN, L"%s", cur);
    rel_parent(oldPath, parent, MAX_PATH_LEN);
    if (!parent[0]) { update_header(); return; }
    unique_name(parent, clean, fmt_ext_for_path(cur), finalName, 300);
    wjoin(newPath, MAX_PATH_LEN, parent, finalName);
    if (path_exists(newPath)) {
        update_header();
        set_label(g_status, L"同名文件已存在，标题未改");
        return;
    }

    if (!MoveFileExW(oldPath, newPath, 0)) {
        update_header();
        set_label(g_status, L"改标题失败：文件被占用或没有写权限");
        return;
    }

    if (active2) _snwprintf(g_curNote2, MAX_PATH_LEN, L"%s", newPath);
    if (path_eq(g_curNote, oldPath)) _snwprintf(g_curNote, MAX_REL, L"%s", newPath);
    if (path_eq(g_curNote2, oldPath)) _snwprintf(g_curNote2, MAX_PATH_LEN, L"%s", newPath);
    recent_remove(oldPath);
    recent_add(newPath);

    i = root_index_of(oldPath);
    if (i >= 0 && g_roots[i].isFile) {
        _snwprintf(g_roots[i].path, MAX_PATH_LEN, L"%s", newPath);
        refresh_primary_root();
        update_caption();
    }

    rebuild_tree();
    /* rebuild_tree keeps the tree caret on the primary document. Do NOT call
       tree_select_rel(newPath) here: when the *secondary* pane was renamed,
       selecting it would load it into the primary editor and swap the panes. */
    update_header();
    update_status();
    save_settings();
    _snwprintf(msg, 500, L"已改名为 %s · 标题就是文件名", finalName);
    set_label(g_status, msg);
    ui_bridge_log("title rename: %ls -> %ls", oldPath, newPath);
}

static LRESULT CALLBACK title_proc(HWND h, UINT msg, WPARAM wp, LPARAM lp,
                                   UINT_PTR id, DWORD_PTR ref)
{
    (void)id; (void)ref;
    if (msg == WM_KEYDOWN && wp == VK_RETURN) {
        title_commit();
        if (g_editor && IsWindow(g_editor)) SetFocus(g_editor);
        return 0;
    }
    if (msg == WM_KEYDOWN && wp == VK_ESCAPE) {
        update_header();
        if (g_editor && IsWindow(g_editor)) SetFocus(g_editor);
        return 0;
    }
    if (msg == WM_CHAR && (wp == L'\r' || wp == L'\n')) return 0;
    if (msg == WM_KILLFOCUS) title_commit();
    return DefSubclassProc(h, msg, wp, lp);
}


static void toggle_dual(int on)
{
    if (on) {
        if (!g_dual && !g_curNote2[0]) {
            int i;
            for (i = 0; i < g_recentN && i < 4; i++) {
                if (!path_eq(g_recent[i], g_curNote)) { load_note2(g_recent[i]); break; }
            }
        }
        g_dual = 1;
        if (g_viewMode != 0) set_view(0);
    } else {
        if (g_dirty2 && !save_note2()) {
            set_label(g_status, L"副栏保存失败，暂不关闭副栏");
            return;
        }
        g_dual = 0;
    }
    SendMessageW(g_main, WM_SIZE, 0, 0);
    update_header();
    update_status();
    ui_bridge_log("dual=%d second=%ls", g_dual, g_curNote2);
}

/* Open the selected note (or the current one) in the right pane.
   Clicking a note in the tree already puts it in the primary pane, so "open to
   the side" means: park the clicked note on the right and put the note you were
   reading back on the left. Without that step the command would always answer
   "it is already in the main pane". */
static int pick_other_note(const wchar_t *exclude, wchar_t *out, int cap)
{
    int i;
    for (i = 0; i < g_nodeN; i++) {
        if (g_nodes[i].isDir || g_nodes[i].isRecent) continue;
        if (!g_nodes[i].rel[0] || path_eq(g_nodes[i].rel, exclude)) continue;
        _snwprintf(out, cap, L"%s", g_nodes[i].rel);
        return 1;
    }
    for (i = 0; i < g_recentN; i++) {
        wchar_t full[MAX_PATH_LEN];
        if (path_eq(g_recent[i], exclude)) continue;
        rel_to_full(g_recent[i], full, MAX_PATH_LEN);
        if (!path_exists(full)) continue;
        _snwprintf(out, cap, L"%s", g_recent[i]);
        return 1;
    }
    return 0;
}

static void open_in_second(void)
{
    HTREEITEM sel = (HTREEITEM)SendMessageW(g_tree, TVM_GETNEXTITEM, TVGN_CARET, 0);
    TNode *n = node_of(sel);
    const wchar_t *path = (n && !n->isDir && !n->isRecent && n->rel[0]) ? n->rel : g_curNote;
    wchar_t other[MAX_REL];

    if (!path || !path[0]) {
        set_label(g_status, L"先选一篇笔记，再打开到副栏");
        return;
    }
    /* the tree single-click already loaded it on the left, so "open in the
       second pane" means: keep it on the right, put a *different* note left */
    if (path_eq(path, g_curNote)) {
        if (!pick_other_note(path, other, MAX_REL)) {
            set_label(g_status, L"还没有第二篇笔记：先新建一篇，再并排对比");
            return;
        }
        load_note(other, 1);
        tree_select_rel(other);
    }
    load_note2(path);
    if (!g_dual) toggle_dual(1);
    else SendMessageW(g_main, WM_SIZE, 0, 0);
    update_header();
    set_label(g_status, L"已在副栏打开（Ctrl+\\ 收起副栏）");
}

/* --------------------------------------------------- disk state / conflicts */

static int file_mtime(const wchar_t *full, FILETIME *ft)
{
    WIN32_FILE_ATTRIBUTE_DATA d;
    if (!GetFileAttributesExW(full, GetFileExInfoStandard, &d)) return 0;
    *ft = d.ftLastWriteTime;
    return 1;
}

static void remember_disk_state(void)
{
    wchar_t full[MAX_PATH_LEN];
    if (!g_curNote[0]) { g_diskKnown = 0; return; }
    rel_to_full(g_curNote, full, MAX_PATH_LEN);
    g_diskKnown = file_mtime(full, &g_diskTime);
    g_extWarned = 0;
}

/* Someone edited the .md outside MarkNote: reload silently when we have no
   unsaved edits, warn once instead of silently clobbering when we do. */
static void check_external_change(void)
{
    wchar_t full[MAX_PATH_LEN];
    FILETIME ft;

    if (!g_curNote[0] || !g_diskKnown) return;
    rel_to_full(g_curNote, full, MAX_PATH_LEN);
    if (!file_mtime(full, &ft)) return;
    if (ft.dwLowDateTime == g_diskTime.dwLowDateTime &&
        ft.dwHighDateTime == g_diskTime.dwHighDateTime) return;
    if (!g_dirty) {
        load_note(g_curNote, 1);
        set_label(g_status, L"文件在外部被修改，已重新载入");
        ui_bridge_log("external change reload: %ls", g_curNote);
    } else if (!g_extWarned) {
        g_extWarned = 1;
        set_label(g_status, L"冲突：磁盘文件已被外部修改。重新载入外部版本，或保留本地内容覆盖");
        ui_bridge_log("external change conflict: %ls", g_curNote);
    }
}

/* Two explicit ways out of a conflict. Neither is automatic: the user must
   decide whether the disk version or the editor version wins. */
static void reload_external_version(void)
{
    wchar_t full[MAX_PATH_LEN], *text = NULL;

    if (!g_curNote[0]) { set_label(g_status, L"没有打开的笔记"); return; }
    rel_to_full(g_curNote, full, MAX_PATH_LEN);
    if (!read_text(full, &text)) {
        set_label(g_status, L"重新载入失败：磁盘文件已删除或不可读");
        return;
    }
    g_suppressChange = 1;
    SetWindowTextW(g_editor, text);
    g_suppressChange = 0;
    free(text);
    g_dirty = 0;
    g_extWarned = 0;
    g_diskKnown = 0;
    remember_disk_state();
    update_header();
    update_status();
    render_preview();
    if (g_viewMode == 1 || g_viewMode == 3) render_rendered();
    set_label(g_status, L"已重新载入磁盘上的外部版本");
    ui_bridge_log("external reload: %ls", g_curNote);
}

static void overwrite_external_version(void)
{
    if (!g_curNote[0]) { set_label(g_status, L"没有打开的笔记"); return; }
    g_extWarned = 0;
    g_diskKnown = 0;   /* user explicitly chose the editor version */
    if (!save_note_direct()) {
        g_extWarned = 1;   /* keep the conflict gate closed */
        g_diskKnown = 1;
        return;
    }
    set_label(g_status, L"已保留本地内容，并覆盖磁盘上的外部版本");
    ui_bridge_log("external overwrite: %ls", g_curNote);
}

static void undo_delete(void)
{
    wchar_t parentRel[MAX_REL], parentFull[MAX_PATH_LEN];

    if (!g_canUndo) { set_label(g_status, L"没有可撤销的删除"); return; }
    rel_parent(g_undoRel, parentRel, MAX_REL);
    rel_to_full(parentRel, parentFull, MAX_PATH_LEN);
    if (parentRel[0] && !path_isdir(parentFull)) {
        set_label(g_status, L"撤销失败：原目录已不存在");
        g_canUndo = 0;
        return;
    }
    if (!MoveFileExW(g_undoFrom, g_undoTo, MOVEFILE_COPY_ALLOWED)) {
        set_label(g_status, L"撤销失败：回收区已无该文件，或原位置已被占用");
        g_canUndo = 0;
        return;
    }
    g_canUndo = 0;
    rebuild_tree();
    tree_select_rel(g_undoRel);
    update_status();
    set_label(g_status, L"已恢复刚才删除的条目");
    ui_bridge_log("undo delete: %ls", g_undoRel);
}

static void set_view(int mode)
{
    int i;
    if (mode < 0 || mode > 3) return;
    g_viewMode = mode;
    g_scrollGuardUntil = 0;
    for (i = 0; i < 4; i++)
        if (IsWindow(g_viewBtn[i])) InvalidateRect(g_viewBtn[i], NULL, TRUE);
    SendMessageW(g_main, WM_SIZE, 0, 0);
    if (mode == 1 || mode == 3) render_rendered();
    else render_preview();
}

static void reveal_in_explorer(void)
{
    wchar_t full[MAX_PATH_LEN], args[MAX_PATH_LEN + 24];
    HTREEITEM sel = (HTREEITEM)SendMessageW(g_tree, TVM_GETNEXTITEM, TVGN_CARET, 0);
    TNode *n = node_of(sel);
    const wchar_t *rel = (n && n->rel[0]) ? n->rel : g_curNote;

    rel_to_full(rel ? rel : L"", full, MAX_PATH_LEN);
    if (!path_exists(full)) _snwprintf(full, MAX_PATH_LEN, L"%s", g_root);
    if (path_isdir(full)) _snwprintf(args, MAX_PATH_LEN + 24, L"\"%s\"", full);
    else _snwprintf(args, MAX_PATH_LEN + 24, L"/select,\"%s\"", full);
    ShellExecuteW(NULL, L"open", L"explorer.exe", args, NULL, SW_SHOWNORMAL);
}

static void show_keys(void)
{
    MessageBoxW(g_main,
        L"文件\n"
        L"  Ctrl+N            新建笔记（在选择的位置/文件夹里）\n"
        L"  Ctrl+Shift+N      新建文件夹\n"
        L"  Ctrl+S            保存（焦点在哪个编辑区就存哪个）\n"
        L"  Ctrl+O            打开目录加入工作区\n"
        L"  Ctrl+Shift+O      打开任意文本文件\n"
        L"  Ctrl+Shift+Delete 从列表移除（不动磁盘文件）\n"
        L"  F2 / Delete       改标题（即文件名）/ 删除（进 .trash，可撤销）\n\n"
        L"查看\n"
        L"  F9                编辑 → 分栏 → 纯文本 → 渲染\n"
        L"  Ctrl+E            源码 ↔ 渲染\n"
        L"  Ctrl+\\            双栏（同一窗口并排两篇）\n"
        L"  Ctrl+B            显示/隐藏目录树\n"
        L"  F11               专注模式（只留正文）\n"
        L"  F5                刷新目录\n\n"
        L"整理\n"
        L"  拖动条目到文件夹  移动笔记/文件夹\n"
        L"  拖动位置上下      调整工作区顺序\n"
        L"  Ctrl+Alt+↑ / ↓    位置上移 / 下移\n"
        L"  Ctrl+Shift+B      折叠 / 展开全部位置\n"
        L"  Ctrl+F            搜索标题与正文\n"
        L"  Ctrl+Alt+Z        撤销上一次删除\n\n"
        L"插入（编辑器或渲染视图右键）\n"
        L"  标题 / 代码块 / Mermaid / 表格 / 待办 / 列表 / 引用 / 链接 / 分隔线 / 日期\n"
        L"  Ctrl+Shift+I      插入图片    Ctrl+Shift+V  粘贴剪贴板图片\n\n"
        L"这一次改动实时保存到磁盘（默认开启自动保存）。",
        L"MarkNote 快捷键", MB_OK | MB_ICONINFORMATION);
}

static void show_about(void)
{
    wchar_t msg[1800];
    _snwprintf(msg, 1800,
        L"MarkNote 墨记  1.10.0\n\n"
        L"OneNote 式的 Markdown 笔记本：目录即结构，笔记就是磁盘上的文本文件。\n\n"
        L"已打开 %d 个位置（目录或单个文本文件）：\n"
        L"  %s\n"
        L"AI 桥接：127.0.0.1:%d（/ui-tree /state /action /logs）\n\n"
        L"Ctrl+N 新建 · Ctrl+Shift+N 新建文件夹 · Ctrl+S 保存\n"
        L"Ctrl+O 打开目录 · Ctrl+Shift+O 打开文本文件\n"
        L"Ctrl+Shift+Delete 从列表移除 · F5 刷新 · Ctrl+B 显示/隐藏目录\n"
        L"F9 编辑/分栏/纯文本/渲染 · F11 专注 · Ctrl+F 搜索 · Ctrl+E 原文↔渲染\n"
        L"F2 改标题（即文件名） · Del 删除（进 .trash，可撤销）\n"
        L"Ctrl+Shift+B 折叠/展开全部位置 · Ctrl+Alt+↑/↓ 调整位置顺序\n"
        L"Ctrl+\\ 双栏并排两篇 · 拖动条目到文件夹即可搬家 · F1 全部快捷键\n"
        L"「格式」菜单控制目录显示的文本格式（默认 Markdown）\n\n"
        L"工作区可以同时放多个目录和散落在任意路径的文本文件；\n"
        L"右击任一条目可从列表移除，文件本身不动，随时可恢复。\n"
        L"保存方式：先写临时文件再原子替换，断电不会写坏笔记；\n"
        L"编码兼容：UTF-8 / UTF-8 BOM / UTF-16LE / GBK 都能读，统一存 UTF-8。",
        g_rootN, g_root[0] ? g_root : L"（无）", g_uiPort);
    MessageBoxW(g_main, msg, L"关于 MarkNote", MB_OK | MB_ICONINFORMATION);
}

/* ---------------------------------------------------------------- actions */

static void unique_name(const wchar_t *dirRel, const wchar_t *base, const wchar_t *ext,
                        wchar_t *out, int cap)
{
    wchar_t full[MAX_PATH_LEN], name[300];
    int i = 1;
    _snwprintf(name, 300, L"%s%s", base, ext);
    rel_to_full(dirRel, full, MAX_PATH_LEN);
    {
        wchar_t probe[MAX_PATH_LEN];
        wjoin(probe, MAX_PATH_LEN, full, name);
        while (path_exists(probe) && i < 999) {
            i++;
            _snwprintf(name, 300, L"%s %d%s", base, i, ext);
            wjoin(probe, MAX_PATH_LEN, full, name);
        }
    }
    _snwprintf(out, cap, L"%s", name);
    out[cap - 1] = 0;
}

static void action_new_note(void)
{
    wchar_t dirRel[MAX_REL], name[300], rel[MAX_REL], full[MAX_PATH_LEN];

    if (!g_rootN) { set_label(g_status, L"还没有打开任何位置：文件 > 打开目录"); return; }
    /* Ctrl+N while the title is being edited must keep the typed name on the
       old page before creating the next one */
    if (g_title && GetFocus() == g_title) title_commit();
    if (!save_all_dirty()) {
        set_label(g_status, L"新建已取消：当前笔记保存失败，内容仍在编辑器里");
        return;
    }
    _snwprintf(dirRel, MAX_REL, L"%s", g_curFolder[0] ? g_curFolder : g_root);
    rel_to_full(dirRel, full, MAX_PATH_LEN);
    if (!path_isdir(full)) {          /* selected a file -> create next to it */
        wchar_t par[MAX_REL];
        rel_parent(dirRel, par, MAX_REL);
        if (path_isdir(par)) _snwprintf(dirRel, MAX_REL, L"%s", par);
        else _snwprintf(dirRel, MAX_REL, L"%s", g_root);
        rel_to_full(dirRel, full, MAX_PATH_LEN);
    }
    if (!path_isdir(full)) { set_label(g_status, L"当前目录不可写，换个目录再试"); return; }
    /* a note created outside every place would be invisible in the tree */
    if (root_owning(dirRel) < 0 && g_root[0] && path_isdir(g_root)) {
        _snwprintf(dirRel, MAX_REL, L"%s", g_root);
        rel_to_full(dirRel, full, MAX_PATH_LEN);
    }

    unique_name(dirRel, L"未命名笔记", L".md", name, 300);
    if (dirRel[0]) _snwprintf(rel, MAX_REL, L"%s\\%s", dirRel, name);
    else _snwprintf(rel, MAX_REL, L"%s", name);

    rel_to_full(rel, full, MAX_PATH_LEN);
    if (!write_text(full, L"")) {
        set_label(g_status, L"新建失败：目录不可写，或文件被占用");
        return;
    }

    _snwprintf(g_curFolder, MAX_REL, L"%s", dirRel);
    if (g_filter[0]) {
        g_filter[0] = 0;
        SetWindowTextW(g_search, L"");
    }
    _snwprintf(g_curNote, MAX_REL, L"%s", rel);
    g_dirty = 0;
    g_diskKnown = 0;
    rebuild_tree();
    tree_select_rel(rel);
    load_note(rel, 1);
    /* OneNote creates a page and puts the cursor in its title. Here the title
       is the file name, so typing immediately replaces 未命名笔记; Enter drops
       into the body and keeps the default name if you skip naming. */
    SetFocus(g_title);
    SendMessageW(g_title, EM_SETSEL, 0, -1);
    set_label(g_status, L"输入标题，Enter 开始写正文 · 标题就是文件名");
    ui_bridge_log("new note: %ls", rel);
}

static void begin_label_edit(HTREEITEM h)
{
    if (!h) return;
    SendMessageW(g_tree, TVM_EDITLABELW, 0, (LPARAM)h);
}

static void action_new_folder(void)
{
    wchar_t dirRel[MAX_REL], name[300], rel[MAX_REL], full[MAX_PATH_LEN];
    HTREEITEM h = NULL;

    if (!g_rootN) { set_label(g_status, L"还没有打开任何位置：文件 > 打开目录"); return; }
    _snwprintf(dirRel, MAX_REL, L"%s", g_curFolder[0] ? g_curFolder : g_root);
    rel_to_full(dirRel, full, MAX_PATH_LEN);
    if (!path_isdir(full)) {
        wchar_t par[MAX_REL];
        rel_parent(dirRel, par, MAX_REL);
        if (path_isdir(par)) _snwprintf(dirRel, MAX_REL, L"%s", par);
        else _snwprintf(dirRel, MAX_REL, L"%s", g_root);
        rel_to_full(dirRel, full, MAX_PATH_LEN);
    }
    if (!path_isdir(full)) { set_label(g_status, L"当前目录不可写，换个目录再试"); return; }

    if (root_owning(dirRel) < 0 && g_root[0] && path_isdir(g_root)) {
        _snwprintf(dirRel, MAX_REL, L"%s", g_root);
        rel_to_full(dirRel, full, MAX_PATH_LEN);
    }

    unique_name(dirRel, L"新建文件夹", L"", name, 300);
    if (dirRel[0]) _snwprintf(rel, MAX_REL, L"%s\\%s", dirRel, name);
    else _snwprintf(rel, MAX_REL, L"%s", name);
    rel_to_full(rel, full, MAX_PATH_LEN);
    CreateDirectoryW(full, NULL);

    if (g_filter[0]) { g_filter[0] = 0; SetWindowTextW(g_search, L""); }
    _snwprintf(g_curFolder, MAX_REL, L"%s", rel);
    rebuild_tree();
    tree_select_rel(rel);
    {
        int i;
        for (i = 0; i < g_nodeN; i++) if (path_eq(g_nodes[i].rel, rel)) { h = g_nodes[i].h; begin_label_edit(h); break; }
    }
    ui_bridge_log("new folder: %ls", rel);
}

static int move_to_trash(const wchar_t *rel)
{
    wchar_t full[MAX_PATH_LEN], trash[MAX_PATH_LEN], dest[MAX_PATH_LEN];
    SYSTEMTIME st;
    wchar_t stamp[80], name[400];
    DWORD err;

    rel_to_full(rel, full, MAX_PATH_LEN);
    trash_dir_for(full, trash, MAX_PATH_LEN);
    ensure_dir(trash);
    GetLocalTime(&st);
    _snwprintf(stamp, 80, L"%04d%02d%02d-%02d%02d%02d_",
               st.wYear, st.wMonth, st.wDay, st.wHour, st.wMinute, st.wSecond);
    _snwprintf(name, 400, L"%s%s", stamp, rel_leaf(rel));
    wjoin(dest, MAX_PATH_LEN, trash, name);
    if (MoveFileExW(full, dest, MOVEFILE_COPY_ALLOWED)) {
        _snwprintf(g_undoFrom, MAX_PATH_LEN, L"%s", dest);
        _snwprintf(g_undoTo, MAX_PATH_LEN, L"%s", full);
        _snwprintf(g_undoRel, MAX_REL, L"%s", rel);
        g_canUndo = 1;
        ui_bridge_log("trash: %ls", rel);
        return 1;
    }
    err = GetLastError();
    set_label(g_status, L"删除失败：文件被占用或没有权限，磁盘文件没有动");
    ui_bridge_log("trash failed: %ls err=%lu", rel, err);
    (void)err;
    return 0;
}

static void action_delete(void)
{
    HTREEITEM sel = (HTREEITEM)SendMessageW(g_tree, TVM_GETNEXTITEM, TVGN_CARET, 0);
    TNode *n = node_of(sel);
    wchar_t parentRel[MAX_REL];

    if (!n || !n->rel[0]) return;
    if (!save_all_dirty()) {
        set_label(g_status, L"删除已取消：当前笔记保存失败，内容仍在编辑器里");
        return;
    }
    if (n->isRoot) {
        if (!n->isDir) {
            /* a single-file place: deleting it means trashing the note */
            if (!move_to_trash(n->rel)) return;
            if (!remove_place(root_index_of(n->rel))) return;
            set_label(g_status, L"已把该文件移到 .trash，并从列表移除 · Ctrl+Alt+Z 撤销");
            return;
        }
        /* deleting a place would destroy a whole folder tree: only unlist it */
        if (!remove_place(root_index_of(n->rel))) return;
        set_label(g_status, L"已从列表移除该位置（磁盘上的文件没有动）");
        return;
    }
    rel_parent(n->rel, parentRel, MAX_REL);
    if (!move_to_trash(n->rel)) return;
    recent_remove(n->rel);      /* a recent shortcut must not outlive the file */
    if (g_curNote[0] &&
        (path_eq(g_curNote, n->rel) || (n->isDir && path_under(g_curNote, n->rel)))) {
        g_curNote[0] = 0;
        SetWindowTextW(g_editor, L"");
        g_dirty = 0;
        g_diskKnown = 0;
    }
    if (g_curNote2[0] &&
        (path_eq(g_curNote2, n->rel) || (n->isDir && path_under(g_curNote2, n->rel)))) {
        g_curNote2[0] = 0;
        if (g_editor2 && IsWindow(g_editor2)) SetWindowTextW(g_editor2, L"");
        g_dirty2 = 0;
    }
    _snwprintf(g_curFolder, MAX_REL, L"%s", parentRel);
    rebuild_tree();
    update_header();
    update_status();
    set_label(g_status, L"已移到 .trash · 撤销：编辑菜单 或 Ctrl+Alt+Z");
}

static void action_rename(void)
{
    HTREEITEM sel = (HTREEITEM)SendMessageW(g_tree, TVM_GETNEXTITEM, TVGN_CARET, 0);
    TNode *n = node_of(sel);
    const wchar_t *cur = active_note_path();

    /* F2 on the open note edits the page title (and therefore the file name),
       exactly like OneNote. Folders and other tree rows keep inline rename. */
    if (cur[0] && (!n || (!n->isDir && path_eq(n->rel, cur)))) {
        SetFocus(g_title);
        SendMessageW(g_title, EM_SETSEL, 0, -1);
        return;
    }
    begin_label_edit(sel);
}

static void cycle_view(void)
{
    set_view((g_viewMode + 1) % 4);   /* 编辑 → 分栏 → 预览 → 渲染 */
}

/* vault switching + collapsing chrome, so the editor can own the window */
static void update_side_button(void)
{
    set_label(g_btSide, g_sideVisible ? L"目录 ◀" : L"目录 ▶");
}

static void toggle_sidebar(void)
{
    g_sideVisible = !g_sideVisible;
    update_side_button();
    SendMessageW(g_main, WM_SIZE, 0, 0);
    save_settings();
}

static void toggle_focus(void)
{
    g_focus = !g_focus;
    SendMessageW(g_main, WM_SIZE, 0, 0);
    if (!g_focus) render_preview();
}

static void update_caption(void)
{
    wchar_t t[600], where[MAX_PATH_LEN];
    if (g_rootN > 1) _snwprintf(where, MAX_PATH_LEN, L"%s 等 %d 个位置", g_root, g_rootN);
    else if (g_rootN == 1) _snwprintf(where, MAX_PATH_LEN, L"%s", g_root);
    else _snwprintf(where, MAX_PATH_LEN, L"未打开位置");
    /* the bridge port is diagnostics, not product chrome */
    _snwprintf(t, 600, L"%s — %s", APP_NAME, where);
    SetWindowTextW(g_main, t);
}

/* ------------------------------------------------------------ places (roots) */

static void refresh_primary_root(void)
{
    int i;
    for (i = 0; i < g_rootN; i++) {
        if (!g_roots[i].isFile) {
            _snwprintf(g_root, MAX_PATH_LEN, L"%s", g_roots[i].path);
            return;
        }
    }
    if (g_rootN) _snwprintf(g_root, MAX_PATH_LEN, L"%s", g_roots[0].path);
    else g_root[0] = 0;
}

static int place_add(const wchar_t *path, int isFile)
{
    int i;
    if (!path || !path[0]) return -1;
    for (i = 0; i < g_rootN; i++)
        if (path_eq(g_roots[i].path, path)) return i;
    if (g_rootN >= MAX_ROOTS) return -1;
    i = g_rootN++;
    _snwprintf(g_roots[i].path, MAX_PATH_LEN, L"%s", path);
    g_roots[i].isFile = isFile;
    if (!isFile) {
        wchar_t trash[MAX_PATH_LEN];
        wjoin(trash, MAX_PATH_LEN, path, L".trash");
        ensure_dir(trash);
    }
    refresh_primary_root();
    update_caption();
    return i;
}

static int remove_place(int idx)
{
    int i;
    if (idx < 0 || idx >= g_rootN) return 0;
    if (!save_all_dirty()) {
        set_label(g_status, L"移出已取消：当前笔记保存失败，内容仍在编辑器里");
        return 0;
    }
    {
        const wchar_t *gone = g_roots[idx].path;
        _snwprintf(g_lastRemoved, MAX_PATH_LEN, L"%s", gone);
        g_lastRemovedIsFile = g_roots[idx].isFile;
        g_haveLastRemoved = 1;
        if (g_curNote[0] && path_under(g_curNote, gone)) {
            g_curNote[0] = 0;
            SetWindowTextW(g_editor, L"");
            g_dirty = 0;
            g_diskKnown = 0;
        }
        if (g_curNote2[0] && path_under(g_curNote2, gone)) {
            g_curNote2[0] = 0;
            if (g_editor2 && IsWindow(g_editor2)) SetWindowTextW(g_editor2, L"");
            g_dirty2 = 0;
        }
        if (g_curFolder[0] && path_under(g_curFolder, gone)) g_curFolder[0] = 0;
        for (i = idx; i < g_rootN - 1; i++) g_roots[i] = g_roots[i + 1];
        g_rootN--;
    }
    refresh_primary_root();
    rebuild_tree();
    update_header();
    update_status();
    update_caption();
    save_settings();
    return 1;
}

/* add a folder or a single .md file to the workspace and show it */
static void open_path(const wchar_t *path)
{
    wchar_t buf[MAX_PATH_LEN];
    int idx, owner, fi;

    if (!path || !path[0]) return;
    _snwprintf(buf, MAX_PATH_LEN, L"%s", path);
    while (wcslen(buf) > 3 &&
           (buf[wcslen(buf) - 1] == L'\\' || buf[wcslen(buf) - 1] == L'/'))
        buf[wcslen(buf) - 1] = 0;
    if (!path_exists(buf)) { set_label(g_status, L"路径不存在"); return; }

    if (path_isdir(buf)) {
        if (root_index_of(buf) < 0 && g_rootN >= MAX_ROOTS) {
            set_label(g_status, L"打开的位置太多（上限 16 个），先移除几个");
            return;
        }
        idx = place_add(buf, 0);
        _snwprintf(g_curFolder, MAX_REL, L"%s", buf);
        g_curNote[0] = 0;
        SetWindowTextW(g_editor, L"");
        g_dirty = 0;
        if (g_filter[0]) { g_filter[0] = 0; SetWindowTextW(g_search, L""); }
        rebuild_tree();
        tree_select_rel(buf);
        update_header();
        update_status();
        set_label(g_status, L"已加入位置 · Ctrl+N 在这里新建笔记，Ctrl+Shift+N 建子文件夹");
        save_settings();
        (void)idx;
        return;
    }

    owner = root_owning(buf);
    fi = fmt_index_of_path(buf);
    if (fi < 0) {
        set_label(g_status, L"这不是支持的文本格式；可在「格式」菜单启用更多文本类型");
        return;
    }
    if (!(g_fmtMask & (1ULL << fi))) {
        /* explicitly opening a file is a strong signal: reveal its family too */
        g_fmtMask |= fmt_group_mask(g_fmts[fi].group);
        save_settings();
        refresh_menu();
    }
    if (root_index_of(buf) < 0 && owner < 0) {
        if (g_rootN >= MAX_ROOTS) {
            set_label(g_status, L"打开的位置太多（上限 16 个），先移除几个");
            return;
        }
        place_add(buf, 1);
    }
    if (g_filter[0]) { g_filter[0] = 0; SetWindowTextW(g_search, L""); }
    rebuild_tree();
    tree_select_rel(buf);
    load_note(buf, 1);
    set_label(g_status, L"已打开笔记");
    save_settings();
}

static void action_open_folder(void)
{
    BROWSEINFOW bi;
    wchar_t shown[MAX_PATH_LEN], picked[MAX_PATH_LEN];
    PIDLIST_ABSOLUTE pidl;
    HRESULT hr;

    memset(&bi, 0, sizeof(bi));
    memset(shown, 0, sizeof(shown));
    memset(picked, 0, sizeof(picked));
    bi.hwndOwner = g_main;
    bi.pszDisplayName = shown;
    bi.lpszTitle = L"选择一个目录加入工作区（可加多个；文本格式在「格式」菜单选择）";
    bi.ulFlags = BIF_RETURNONLYFSDIRS | BIF_NEWDIALOGSTYLE;
    /* BIF_NEWDIALOGSTYLE needs OLE initialized, otherwise SHBrowseForFolder
       fails immediately and no dialog is ever shown. */
    hr = CoInitializeEx(NULL, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE);
    pidl = SHBrowseForFolderW(&bi);
    if (pidl && SHGetPathFromIDListW(pidl, picked)) {
        CoTaskMemFree(pidl);
        open_path(picked);
        if (SUCCEEDED(hr)) CoUninitialize();
        SetForegroundWindow(g_main);
        return;
    }
    if (pidl) CoTaskMemFree(pidl);
    if (SUCCEEDED(hr)) CoUninitialize();
    SetForegroundWindow(g_main);
}

static void append_filter_field(wchar_t *out, int *pos, int cap, const wchar_t *s)
{
    int n = (int)wcslen(s);
    if (n > 0 && *pos + n < cap - 1) {
        memcpy(out + *pos, s, (size_t)n * sizeof(wchar_t));
        *pos += n;
    }
}

/* Build the Open dialog filter from the same table the tree uses, so every
   supported family is reachable without falling back to "all files". */
static void make_open_filter(wchar_t *out, int cap)
{
    wchar_t spec[4096];
    int i, sp = 0, pos = 0;

    spec[0] = 0;
    for (i = 0; i < FMT_COUNT; i++) {
        append_filter_field(spec, &sp, 4096, i ? L";" : L"");
        append_filter_field(spec, &sp, 4096, L"*");
        append_filter_field(spec, &sp, 4096, g_fmts[i].ext);
    }
    spec[sp] = 0;

    append_filter_field(out, &pos, cap, L"支持的文本文件");
    out[pos++] = 0;
    append_filter_field(out, &pos, cap, spec);
    out[pos++] = 0;
    append_filter_field(out, &pos, cap, L"Markdown (*.md;*.markdown;*.mdown;*.mkd)");
    out[pos++] = 0;
    append_filter_field(out, &pos, cap, L"*.md;*.markdown;*.mdown;*.mkd");
    out[pos++] = 0;
    append_filter_field(out, &pos, cap, L"所有文件 (*.*)");
    out[pos++] = 0;
    append_filter_field(out, &pos, cap, L"*.*");
    out[pos++] = 0;
    out[pos] = 0;
}

static void action_open_file(void)
{
    OPENFILENAMEW ofn;
    wchar_t file[MAX_PATH_LEN];
    wchar_t filter[8192];

    make_open_filter(filter, 8192);
    file[0] = 0;
    ZeroMemory(&ofn, sizeof(ofn));
    ofn.lStructSize = sizeof(ofn);
    ofn.hwndOwner = g_main;
    ofn.lpstrFilter = filter;
    ofn.lpstrFile = file;
    ofn.nMaxFile = MAX_PATH_LEN;
    ofn.lpstrTitle = L"打开一个文本文件（可以来自任何路径）";
    ofn.lpstrInitialDir = g_root[0] ? g_root : NULL;
    ofn.Flags = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST | OFN_EXPLORER;
    if (GetOpenFileNameW(&ofn)) open_path(file);
}

static void action_open_parent(void)
{
    HTREEITEM sel = (HTREEITEM)SendMessageW(g_tree, TVM_GETNEXTITEM, TVGN_CARET, 0);
    TNode *n = node_of(sel);
    wchar_t par[MAX_REL];
    if (!n || !n->rel[0]) return;
    rel_parent(n->rel, par, MAX_REL);
    if (par[0]) open_path(par);
}

static void action_remove_from_list(void)
{
    HTREEITEM sel = (HTREEITEM)SendMessageW(g_tree, TVM_GETNEXTITEM, TVGN_CARET, 0);
    TNode *n = node_of(sel);

    if (!n || !n->rel[0]) return;
    if (!save_all_dirty()) {
        set_label(g_status, L"移出已取消：当前笔记保存失败，内容仍在编辑器里");
        return;
    }
    if (n->isRecent) {
        /* unlisting a shortcut means unlisting the file it points at, so the
           entry does not immediately reappear under 最近打开 */
        hidden_add(n->rel);
        recent_remove(n->rel);
        if (g_curNote[0] && path_eq(g_curNote, n->rel)) {
            g_curNote[0] = 0;
            SetWindowTextW(g_editor, L"");
            g_dirty = 0;
            g_diskKnown = 0;
            update_header();
        }
        if (g_curNote2[0] && path_eq(g_curNote2, n->rel)) {
            g_curNote2[0] = 0;
            if (g_editor2 && IsWindow(g_editor2)) SetWindowTextW(g_editor2, L"");
            g_dirty2 = 0;
        }
        rebuild_tree();
        update_status();
        save_settings();
        set_label(g_status, L"已从列表移除 · 文件 > 恢复从列表移除的项 可还原");
        return;
    }
    if (n->isRoot) {
        if (!remove_place(root_index_of(n->rel))) return;
        set_label(g_status, L"已从列表移除该位置（磁盘上的文件没有动）");
        return;
    }
    hidden_add(n->rel);
    /* a file that left the list must not pop back in through 最近打开 */
    {
        int k = 0;
        while (k < g_recentN) {
            if (path_under(g_recent[k], n->rel)) {
                recent_remove(g_recent[k]);
                continue;
            }
            k++;
        }
    }
    if (g_curNote[0] && path_under(g_curNote, n->rel)) {
        g_curNote[0] = 0;
        SetWindowTextW(g_editor, L"");
        g_dirty = 0;
        g_diskKnown = 0;
        update_header();
    }
    if (g_curNote2[0] && path_under(g_curNote2, n->rel)) {
        g_curNote2[0] = 0;
        if (g_editor2 && IsWindow(g_editor2)) SetWindowTextW(g_editor2, L"");
        g_dirty2 = 0;
    }
    rebuild_tree();
    update_status();
    save_settings();
    set_label(g_status, L"已从列表移除 · 文件 > 恢复从列表移除的项 可还原");
}

static void action_restore_hidden(void)
{
    if (!g_hiddenN) { set_label(g_status, L"没有被移除的条目"); return; }
    g_hiddenN = 0;
    rebuild_tree();
    if (g_curNote[0]) tree_select_rel(g_curNote);
    update_status();
    save_settings();
    set_label(g_status, L"已恢复所有从列表移除的条目");
}

static void action_restore_place(void)
{
    if (!g_haveLastRemoved || !path_exists(g_lastRemoved)) {
        set_label(g_status, L"没有可恢复的位置");
        return;
    }
    {
        wchar_t what[MAX_PATH_LEN];
        _snwprintf(what, MAX_PATH_LEN, L"%s", g_lastRemoved);
        g_haveLastRemoved = 0;
        open_path(what);
        set_label(g_status, L"已恢复上次移除的位置");
    }
}

/* reorder the places themselves; the tree order is the workspace order */
static void action_place_move(int delta)
{
    HTREEITEM sel = (HTREEITEM)SendMessageW(g_tree, TVM_GETNEXTITEM, TVGN_CARET, 0);
    TNode *n = node_of(sel);
    int idx, to;
    RootItem tmp;

    if (!n || !n->isRoot) {
        set_label(g_status, L"先选中一个位置（树上加粗的那一行）");
        return;
    }
    idx = root_index_of(n->rel);
    to = idx + delta;
    if (idx < 0 || to < 0 || to >= g_rootN) return;
    tmp = g_roots[idx];
    g_roots[idx] = g_roots[to];
    g_roots[to] = tmp;
    refresh_primary_root();
    rebuild_tree();
    tree_select_rel(g_roots[to].path);
    update_caption();
    save_settings();
    set_label(g_status, L"位置顺序已调整");
}

/* --------------------------------------------------------- move / drag */

/* "笔记.md" + 2 => "笔记 (2).md" */
static void name_with_suffix(const wchar_t *leaf, int k, wchar_t *out, int cap)
{
    const wchar_t *dot = wcsrchr(leaf, L'.');
    if (!dot || dot == leaf) {
        _snwprintf(out, cap, L"%s (%d)", leaf, k);
    } else {
        _snwprintf(out, cap, L"%.*s (%d)%s", (int)(dot - leaf), leaf, k, dot);
    }
    out[cap - 1] = 0;
}

/* Rewrite absolute paths that live under oldPrefix. Used by 最近打开, the
   hidden list and the remembered folder states after a move or rename. */
static void prefix_repath_buf(wchar_t *buf, int cap, const wchar_t *oldPrefix,
                              const wchar_t *newPrefix)
{
    wchar_t tmp[MAX_PATH_LEN];
    if (!path_eq(buf, oldPrefix) && !path_under(buf, oldPrefix)) return;
    _snwprintf(tmp, MAX_PATH_LEN, L"%s%s", newPrefix, buf + wcslen(oldPrefix));
    _snwprintf(buf, cap, L"%s", tmp);
    buf[cap - 1] = 0;
}

/* Move a file or a folder into destDir. Returns 1 and fills outNew on success.
   Files that already exist at the destination get " (2)" instead of failing. */
static int move_into(const wchar_t *srcFull, const wchar_t *destDir, int isDir,
                     wchar_t *outNew, int cap)
{
    wchar_t leaf[300], dest[MAX_PATH_LEN], name[300];
    int k = 1;

    if (!srcFull || !srcFull[0] || !destDir || !destDir[0]) return 0;
    if (!path_isdir(destDir)) {
        set_label(g_status, L"移动失败：目标不是文件夹");
        return 0;
    }
    if (path_isdir(srcFull) && (path_eq(srcFull, destDir) || path_under(destDir, srcFull))) {
        set_label(g_status, L"不能把文件夹移进它自己里面");
        return 0;
    }
    _snwprintf(leaf, 300, L"%s", rel_leaf(srcFull));
    wjoin(dest, MAX_PATH_LEN, destDir, leaf);
    if (path_eq(dest, srcFull)) return 0;              /* already there */
    if (path_exists(dest)) {
        if (isDir) {
            set_label(g_status, L"移动失败：目标文件夹里已有同名文件夹");
            return 0;
        }
        do {
            k++;
            name_with_suffix(leaf, k, name, 300);
            wjoin(dest, MAX_PATH_LEN, destDir, name);
        } while (path_exists(dest) && k < 999);
    }
    if (!MoveFileExW(srcFull, dest, MOVEFILE_COPY_ALLOWED)) {
        set_label(g_status, L"移动失败：文件被占用或没有权限");
        ui_bridge_log("move failed: %ls -> %ls", srcFull, dest);
        return 0;
    }
    _snwprintf(outNew, cap, L"%s", dest);
    outNew[cap - 1] = 0;
    return 1;
}

static void after_move(const wchar_t *oldFull, const wchar_t *newFull, int isDir)
{
    int i;
    wchar_t tmp[MAX_PATH_LEN];

    if (path_eq(g_curNote, oldFull)) {
        _snwprintf(g_curNote, MAX_REL, L"%s", newFull);
    } else if (isDir && path_under(g_curNote, oldFull)) {
        _snwprintf(tmp, MAX_PATH_LEN, L"%s%s", newFull, g_curNote + wcslen(oldFull));
        _snwprintf(g_curNote, MAX_REL, L"%s", tmp);
    }
    if (g_curNote2[0]) {
        if (path_eq(g_curNote2, oldFull)) {
            _snwprintf(g_curNote2, MAX_PATH_LEN, L"%s", newFull);
        } else if (isDir && path_under(g_curNote2, oldFull)) {
            _snwprintf(tmp, MAX_PATH_LEN, L"%s%s", newFull, g_curNote2 + wcslen(oldFull));
            _snwprintf(g_curNote2, MAX_PATH_LEN, L"%s", tmp);
        }
    }
    for (i = 0; i < g_recentN; i++) prefix_repath_buf(g_recent[i], MAX_REL, oldFull, newFull);
    for (i = 0; i < g_hiddenN; i++) prefix_repath_buf(g_hidden[i], MAX_PATH_LEN, oldFull, newFull);
    for (i = 0; i < g_rootN; i++) prefix_repath_buf(g_roots[i].path, MAX_PATH_LEN, oldFull, newFull);
    state_repath(oldFull, newFull);
    rebuild_tree();
    tree_select_rel(newFull);
    update_header();
    update_status();
    save_settings();
}

/* Selected tree item -> destSpec (absolute, or relative to its own place). */
static void action_move_selected(const wchar_t *destSpec)
{
    HTREEITEM sel = (HTREEITEM)SendMessageW(g_tree, TVM_GETNEXTITEM, TVGN_CARET, 0);
    TNode *n = node_of(sel);
    wchar_t src[MAX_PATH_LEN], dest[MAX_PATH_LEN], newFull[MAX_PATH_LEN];
    int r;

    if (!n || n->isRecent || !n->rel[0]) {
        set_label(g_status, L"先选中一篇笔记或一个文件夹");
        return;
    }
    if (!destSpec || !destSpec[0]) {
        set_label(g_status, L"没有指定目标文件夹");
        return;
    }
    _snwprintf(src, MAX_PATH_LEN, L"%s", n->rel);
    if (path_is_abs(destSpec)) {
        _snwprintf(dest, MAX_PATH_LEN, L"%s", destSpec);
    } else {
        r = root_owning(src);
        if (r >= 0 && !g_roots[r].isFile) wjoin(dest, MAX_PATH_LEN, g_roots[r].path, destSpec);
        else rel_to_full(destSpec, dest, MAX_PATH_LEN);
    }
    {
        size_t L = wcslen(dest);
        while (L > 3 && (dest[L - 1] == L'\\' || dest[L - 1] == L'/')) dest[--L] = 0;
    }
    if (!path_isdir(dest)) {
        set_label(g_status, L"目标文件夹不存在");
        return;
    }
    if (move_into(src, dest, n->isDir, newFull, MAX_PATH_LEN)) {
        wchar_t msg[MAX_PATH_LEN + 64];
        after_move(src, newFull, n->isDir);
        _snwprintf(msg, MAX_PATH_LEN + 64, L"已移动：%s", rel_leaf(newFull));
        set_label(g_status, msg);
        ui_bridge_log("moved %ls -> %ls", src, newFull);
    }
}

/* drag & drop: drag a note / folder onto a folder to move it there, drag a
   place root up or down to reorder the workspace */
static HTREEITEM g_dragItem;
static HIMAGELIST g_dragImage;
static int g_dragging, g_dropAfter, g_dropValid;

static void place_reorder(int from, int to)
{
    RootItem item;
    int i;

    if (from < 0 || from >= g_rootN) return;
    if (to < 0) to = 0;
    if (to >= g_rootN) to = g_rootN - 1;
    if (from == to) return;
    item = g_roots[from];
    if (from < to) {
        for (i = from; i < to; i++) g_roots[i] = g_roots[i + 1];
    } else {
        for (i = from; i > to; i--) g_roots[i] = g_roots[i - 1];
    }
    g_roots[to] = item;
    refresh_primary_root();
    rebuild_tree();
    tree_select_rel(item.path);
    update_caption();
    save_settings();
    set_label(g_status, L"位置顺序已调整");
}

static void drag_begin(NMTREEVIEWW *tv)
{
    TNode *n = node_of(tv->itemNew.hItem);

    if (!n || n->isRecent || !n->rel[0]) return;
    g_dragItem = tv->itemNew.hItem;
    g_dragImage = (HIMAGELIST)SendMessageW(g_tree, TVM_CREATEDRAGIMAGE, 0, (LPARAM)g_dragItem);
    if (!g_dragImage) { g_dragItem = NULL; return; }
    ImageList_BeginDrag(g_dragImage, 0, 0, 0);
    ImageList_DragEnter(g_tree, tv->ptDrag.x, tv->ptDrag.y);
    SetCapture(g_main);
    g_dragging = 1;
    g_dropValid = 0;
}

static void drag_move(int x, int y)
{
    TVHITTESTINFO ht;
    TNode *src, *dst;
    POINT pt;

    if (!g_dragging) return;
    pt.x = x; pt.y = y;
    ImageList_DragMove(x, y);
    ZeroMemory(&ht, sizeof(ht));
    ht.pt = pt;
    SendMessageW(g_tree, TVM_HITTEST, 0, (LPARAM)&ht);
    src = g_dragItem ? node_of(g_dragItem) : NULL;
    dst = ht.hItem ? node_of(ht.hItem) : NULL;
    g_dropValid = 0;
    g_dropAfter = 0;
    SendMessageW(g_tree, TVM_SETINSERTMARK, 0, 0);
    if (!src || !dst) return;
    if (src->isRoot && !src->isRecent) {
        RECT r;
        if (!dst->isRoot || dst->isRecent) return;
        r.left = (LONG)(INT_PTR)ht.hItem;   /* TVM_GETITEMRECT wants the handle here */
        if (SendMessageW(g_tree, TVM_GETITEMRECT, TRUE, (LPARAM)&r))
            g_dropAfter = (y > (r.top + r.bottom) / 2);
        /* TVM_SETINSERTMARK: wParam = insert after, lParam = item */
        SendMessageW(g_tree, TVM_SETINSERTMARK, g_dropAfter ? 1 : 0, (LPARAM)ht.hItem);
        g_dropValid = 1;
    } else if (dst->isDir && !dst->isRecent) {
        g_dropValid = 1;
        SendMessageW(g_tree, TVM_SELECTITEM, TVGN_DROPHILITE, (LPARAM)ht.hItem);
    }
}

static void drag_end(int cancel)
{
    TVHITTESTINFO ht;
    POINT pt;
    TNode *src, *dst;
    int valid = g_dropValid;

    if (!g_dragging) return;
    g_dragging = 0;            /* before ReleaseCapture: it re-enters us */
    GetCursorPos(&pt);
    ScreenToClient(g_tree, &pt);
    ImageList_DragLeave(g_tree);
    ImageList_EndDrag();
    if (g_dragImage) { ImageList_Destroy(g_dragImage); g_dragImage = NULL; }
    ReleaseCapture();
    g_dropValid = 0;
    SendMessageW(g_tree, TVM_SETINSERTMARK, 0, 0);
    SendMessageW(g_tree, TVM_SELECTITEM, TVGN_DROPHILITE, 0);

    if (cancel || !g_dragItem || !valid) { g_dragItem = NULL; return; }
    ZeroMemory(&ht, sizeof(ht));
    ht.pt = pt;
    SendMessageW(g_tree, TVM_HITTEST, 0, (LPARAM)&ht);
    if (!ht.hItem) { g_dragItem = NULL; return; }
    src = node_of(g_dragItem);
    dst = node_of(ht.hItem);
    if (!src || !dst) { g_dragItem = NULL; return; }

    if (src->isRoot && !src->isRecent) {
        if (dst->isRoot && !dst->isRecent) {
            int from = root_index_of(src->rel);
            int to = root_index_of(dst->rel);
            if (from >= 0 && to >= 0) {
                if (g_dropAfter) to++;
                if (from < to) to--;
                place_reorder(from, to);
            }
        }
    } else {
        wchar_t destDir[MAX_PATH_LEN], parent[MAX_REL], newFull[MAX_PATH_LEN];
        if (dst->isDir) {
            _snwprintf(destDir, MAX_PATH_LEN, L"%s", dst->rel);
        } else {
            rel_parent(dst->rel, parent, MAX_REL);
            _snwprintf(destDir, MAX_PATH_LEN, L"%s", parent);
        }
        if (move_into(src->rel, destDir, src->isDir, newFull, MAX_PATH_LEN)) {
            wchar_t msg[MAX_PATH_LEN + 64];
            after_move(src->rel, newFull, src->isDir);
            _snwprintf(msg, MAX_PATH_LEN + 64, L"已移动：%s", rel_leaf(newFull));
            set_label(g_status, msg);
            ui_bridge_log("drag moved %ls -> %ls", src->rel, newFull);
        }
    }
    g_dragItem = NULL;
}

/* one key folds everything, the next unfold everything. The decision is read
   from the per-root collapsed set, not from a counter, so the shortcut can
   never get out of step with what the tree actually shows. */static void action_collapse_all(void)
{
    int i, dirRoots = 0, openRoots = 0;
    for (i = 0; i < g_rootN; i++) {
        if (g_roots[i].isFile) continue;
        dirRoots++;
        if (!collapsed_has(g_roots[i].path)) openRoots++;
    }
    if (openRoots > 0) {
        g_noAutoExpand = 1;
        g_collapsedN = 0;
        for (i = 0; i < g_rootN; i++)
            if (!g_roots[i].isFile) collapsed_set(g_roots[i].path, 1);
        set_label(g_status, L"已折叠全部位置");
    } else {
        g_noAutoExpand = 0;
        g_collapsedN = 0;
        set_label(g_status, dirRoots ? L"已展开全部位置" : L"没有可折叠的位置");
    }
    rebuild_tree();
    if (g_curNote[0]) tree_select_rel(g_curNote);
    save_settings();
}

static void action_clear_recent(void)
{
    if (!g_recentN) { set_label(g_status, L"最近打开是空的"); return; }
    g_recentN = 0;
    rebuild_tree();
    if (g_curNote[0]) tree_select_rel(g_curNote);
    save_settings();
    set_label(g_status, L"已清空「最近打开」");
}

/* ------------------------------------------------------------------ export */

/* folder of the exe: web assets and the loader DLL live next to it */
static void app_dir(wchar_t *out, int cap)
{
    wchar_t exe[MAX_PATH_LEN];
    DWORD n = GetModuleFileNameW(NULL, exe, MAX_PATH_LEN);
    if (!n) { out[0] = 0; return; }
    {
        wchar_t *slash = wcsrchr(exe, L'\\');
        if (slash) *slash = 0;
    }
    _snwprintf(out, cap, L"%s", exe);
}

/* raw bytes of a file (js bundles, html template); caller frees */
static char *read_raw(const wchar_t *path, DWORD *sizeOut)
{
    HANDLE h;
    DWORD size = 0, rd = 0;
    char *buf;

    h = CreateFileW(path, GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING,
                    FILE_ATTRIBUTE_NORMAL, NULL);
    if (h == INVALID_HANDLE_VALUE) return NULL;
    size = GetFileSize(h, NULL);
    if (size == INVALID_FILE_SIZE || size == 0) { CloseHandle(h); return NULL; }
    buf = (char *)malloc((size_t)size + 1);
    if (!buf) { CloseHandle(h); return NULL; }
    if (!ReadFile(h, buf, size, &rd, NULL)) { free(buf); CloseHandle(h); return NULL; }
    buf[rd] = 0;
    CloseHandle(h);
    if (sizeOut) *sizeOut = rd;
    return buf;
}

/* Export target: same folder as the note, same base name, new extension. */
static int export_target(const wchar_t *cur, const wchar_t *ext, wchar_t *out, int cap)
{
    wchar_t dir[MAX_PATH_LEN], leaf[MAX_PATH_LEN];
    const wchar_t *name;
    size_t len;

    note_dir(dir, MAX_PATH_LEN);
    if (!dir[0]) return 0;
    name = rel_leaf(cur);
    _snwprintf(leaf, MAX_PATH_LEN, L"%s", name);
    len = wcslen(leaf);
    if (len > 3 && !_wcsicmp(leaf + len - 3, L".md")) leaf[len - 3] = 0;
    if (!leaf[0]) wcscpy(leaf, L"note");
    _snwprintf(out, cap, L"%s\\%s%s", dir, leaf, ext);
    return 1;
}

/* JSON/JS string body for embedding a note in <script>, '<' escaped so a
   "</script>" inside the markdown cannot terminate the block. */
static char *js_escape_utf8(const char *in, int len)
{
    char *out = (char *)malloc((size_t)len * 6 + 16);
    int i, o = 0;

    if (!out) return NULL;
    for (i = 0; i < len; i++) {
        unsigned char c = (unsigned char)in[i];
        switch (c) {
        case '"':  out[o++] = '\\'; out[o++] = '"'; break;
        case '\\': out[o++] = '\\'; out[o++] = '\\'; break;
        case '\n': out[o++] = '\\'; out[o++] = 'n'; break;
        case '\r': out[o++] = '\\'; out[o++] = 'r'; break;
        case '\t': out[o++] = '\\'; out[o++] = 't'; break;
        case '<':  out[o++] = '\\'; out[o++] = 'u'; out[o++] = '0'; out[o++] = '0';
                   out[o++] = '3'; out[o++] = 'c'; break;
        case '>':  out[o++] = '\\'; out[o++] = 'u'; out[o++] = '0'; out[o++] = '0';
                   out[o++] = '3'; out[o++] = 'e'; break;
        default:
            if (c < 0x20) {
                char tmp[8];
                _snprintf(tmp, sizeof(tmp), "\\u%04x", c);
                memcpy(out + o, tmp, 6);
                o += 6;
            } else out[o++] = (char)c;
        }
    }
    out[o] = 0;
    return out;
}

/* Write a self-contained HTML file: the rendered page, its CSS, marked.js and
   (only when the note needs it) mermaid.js are all inlined, so the export opens
   offline with no MarkNote install and no network. Images stay relative, which
   works because the file sits next to the note. */
static int write_export_html(const wchar_t *dst, const char *mdUtf8, int mdLen,
                             const wchar_t *title, int useMermaid)
{
    static const char kMarkedTag[]  = "<script src=\"marked.min.js\"></script>";
    static const char kMermaidTag[] = "<script src=\"mermaid.min.js\"></script>";
    wchar_t webDir[MAX_PATH_LEN], p[MAX_PATH_LEN];
    char *tpl = NULL, *marked = NULL, *mm = NULL, *esc = NULL;
    char *a, *aEnd, *b, *bEnd, *tail, *titleAt;
    FILE *f = NULL;
    int ok = 0;

    app_dir(webDir, MAX_PATH_LEN);
    wjoin(p, MAX_PATH_LEN, webDir, L"web\\preview.html");
    tpl = read_raw(p, NULL);
    if (!tpl) {
        wjoin(p, MAX_PATH_LEN, webDir, L"preview.html");
        tpl = read_raw(p, NULL);
    }
    if (!tpl) return 0;

    wjoin(p, MAX_PATH_LEN, webDir, L"web\\marked.min.js");
    marked = read_raw(p, NULL);
    if (!marked) {
        wjoin(p, MAX_PATH_LEN, webDir, L"marked.min.js");
        marked = read_raw(p, NULL);
    }
    if (!marked) { free(tpl); return 0; }

    if (useMermaid) {
        wjoin(p, MAX_PATH_LEN, webDir, L"web\\mermaid.min.js");
        mm = read_raw(p, NULL);
        if (!mm) {
            wjoin(p, MAX_PATH_LEN, webDir, L"mermaid.min.js");
            mm = read_raw(p, NULL);
        }
        useMermaid = (mm != NULL);
    }

    esc = js_escape_utf8(mdUtf8 ? mdUtf8 : "", mdLen);

    a = strstr(tpl, kMarkedTag);
    if (!a) goto done;
    aEnd = a + strlen(kMarkedTag);
    b = strstr(aEnd, kMermaidTag);
    bEnd = b ? b + strlen(kMermaidTag) : aEnd;
    if (bEnd < aEnd) bEnd = aEnd;

    f = _wfopen(dst, L"wb");
    if (!f) goto done;

    /* <head>, with the generic title replaced by the note name */
    titleAt = strstr(tpl, "<title>");
    if (titleAt && titleAt < a) {
        char *titleEnd = strstr(titleAt, "</title>");
        fwrite(tpl, 1, (size_t)(titleAt - tpl), f);
        fputs("<title>", f);
        {
            char t8[600];
            int n = WideCharToMultiByte(CP_UTF8, 0, title ? title : L"MarkNote",
                                        -1, t8, sizeof(t8) - 1, NULL, NULL);
            if (n > 0) fwrite(t8, 1, (size_t)(n - 1), f);
        }
        fputs("</title>", f);
        if (titleEnd) {
            titleEnd += 8;
            fwrite(titleEnd, 1, (size_t)(a - titleEnd), f);
        } else {
            fwrite(titleAt + 7, 1, (size_t)(a - (titleAt + 7)), f);
        }
    } else {
        fwrite(tpl, 1, (size_t)(a - tpl), f);
    }

    fputs("<script>\n", f);
    fwrite(marked, 1, strlen(marked), f);
    fputs("\n</script>\n", f);
    fwrite(aEnd, 1, (size_t)(bEnd - aEnd), f);

    if (useMermaid) {
        fputs("<script>\n", f);
        fwrite(mm, 1, strlen(mm), f);
        fputs("\n</script>\n", f);
    } else {
        fputs("<script>window.mermaid={initialize:function(){},run:function(){}};</script>\n", f);
    }

    tail = strstr(bEnd, "</body>");
    if (!tail) tail = bEnd + strlen(bEnd);
    fwrite(bEnd, 1, (size_t)(tail - bEnd), f);

    fputs("<script>\nvar __mnSrc = \"", f);
    if (esc) fwrite(esc, 1, strlen(esc), f);
    fputs("\";\nwindow.addEventListener('load', function(){"
          "window.postMessage({type:'render', md:__mnSrc, base:''}, '*'); });\n</script>\n", f);
    fputs("</body></html>\n", f);
    fclose(f);
    f = NULL;
    ok = 1;

done:
    if (f) fclose(f);
    free(tpl);
    free(marked);
    if (mm) free(mm);
    if (esc) free(esc);
    return ok;
}

static void action_export_html(void)
{
    wchar_t dst[MAX_PATH_LEN], title[300];
    char *md;
    int len = 0, useMermaid = 0;
    size_t tl;

    if (!g_curNote[0]) { set_label(g_status, L"先打开一篇笔记再导出"); return; }
    if (!export_target(g_curNote, L".html", dst, MAX_PATH_LEN)) {
        set_label(g_status, L"导出失败：找不到笔记所在目录");
        return;
    }
    if (GetFileAttributesW(dst) != INVALID_FILE_ATTRIBUTES) {
        if (MessageBoxW(g_main, L"同名 HTML 已存在，覆盖它吗？", L"导出为 HTML",
                        MB_YESNO | MB_ICONQUESTION) != IDYES) return;
    }
    md = editor_text_utf8();
    if (!md) { set_label(g_status, L"导出失败：读不到编辑器内容"); return; }
    len = (int)strlen(md);
    useMermaid = strstr(md, "```mermaid") != NULL;

    /* the <title> is the note name without the .md extension */
    _snwprintf(title, 300, L"%s", rel_leaf(g_curNote));
    tl = wcslen(title);
    if (tl > 3 && !_wcsicmp(title + tl - 3, L".md")) title[tl - 3] = 0;

    if (!write_export_html(dst, md, len, title, useMermaid)) {
        free(md);
        set_label(g_status, L"导出失败：缺少 web 资源（marked.min.js）");
        return;
    }
    free(md);
    ui_bridge_log("export html -> %ls", dst);
    {
        wchar_t msg[MAX_PATH_LEN + 64];
        _snwprintf(msg, MAX_PATH_LEN + 64, L"已导出 HTML：%s", dst);
        set_label(g_status, msg);
    }
}

static void action_export_pdf(void)
{
    wchar_t msg[MAX_PATH_LEN + 64];

    if (!g_curNote[0]) { set_label(g_status, L"先打开一篇笔记再导出"); return; }
    if (!g_wv) {
        MessageBoxW(g_main, L"导出 PDF 需要 WebView2 运行时（渲染视图）。\n"
                            L"当前环境没有加载到它，请改用「导出为 HTML」。",
                    L"导出为 PDF", MB_OK | MB_ICONINFORMATION);
        return;
    }
    if (!export_target(g_curNote, L".pdf", g_exportPath, MAX_PATH_LEN)) {
        set_label(g_status, L"导出失败：找不到笔记所在目录");
        return;
    }
    /* render first, then print: the page needs a moment for marked + mermaid */
    render_rendered();
    SetTimer(g_main, IDT_EXPORT, 900, NULL);
    _snwprintf(msg, MAX_PATH_LEN + 64, L"正在生成 PDF：%s", g_exportPath);
    set_label(g_status, msg);
}

/* a second window on the same or another note: own settings slot, own mutex */
static void action_new_window(void)
{
    wchar_t exe[MAX_PATH_LEN], args[MAX_PATH_LEN + 64];

    GetModuleFileNameW(NULL, exe, MAX_PATH_LEN);
    if (g_curNote[0])
        _snwprintf(args, MAX_PATH_LEN + 64, L"--new-instance --file=\"%s\"", g_curNote);
    else
        wcscpy(args, L"--new-instance");
    if ((INT_PTR)ShellExecuteW(NULL, L"open", exe, args, NULL, SW_SHOWNORMAL) <= 32)
        set_label(g_status, L"无法打开新窗口");
}

/* .md -> MarkNote. HKCU only: no admin, easy to undo. Windows 10/11 may keep a
   UserChoice that wins over this; the hint says so instead of pretending. */
static int assoc_registered(void)
{
    HKEY k;
    if (RegOpenKeyExW(HKEY_CURRENT_USER, L"Software\\Classes\\MarkNote.md\\shell\\open\\command",
                      0, KEY_READ, &k) != ERROR_SUCCESS) return 0;
    RegCloseKey(k);
    return 1;
}

static void action_toggle_assoc(void)
{
    HKEY k;
    wchar_t exe[MAX_PATH_LEN], cmd[MAX_PATH_LEN + 32];

    if (assoc_registered()) {
        SHDeleteKeyW(HKEY_CURRENT_USER, L"Software\\Classes\\MarkNote.md");
        SHDeleteKeyW(HKEY_CURRENT_USER, L"Software\\Classes\\.md");
        set_label(g_status, L"已取消 .md 与 MarkNote 的关联");
        return;
    }
    GetModuleFileNameW(NULL, exe, MAX_PATH_LEN);
    if (RegCreateKeyExW(HKEY_CURRENT_USER, L"Software\\Classes\\MarkNote.md", 0, NULL, 0,
                        KEY_WRITE, NULL, &k, NULL) == ERROR_SUCCESS) {
        const wchar_t *desc = L"Markdown 文档";
        RegSetValueExW(k, NULL, 0, REG_SZ, (const BYTE *)desc,
                       (DWORD)((wcslen(desc) + 1) * sizeof(wchar_t)));
        RegCloseKey(k);
    }
    if (RegCreateKeyExW(HKEY_CURRENT_USER, L"Software\\Classes\\MarkNote.md\\shell\\open\\command",
                        0, NULL, 0, KEY_WRITE, NULL, &k, NULL) == ERROR_SUCCESS) {
        _snwprintf(cmd, MAX_PATH_LEN + 32, L"\"%s\" \"%%1\"", exe);
        RegSetValueExW(k, NULL, 0, REG_SZ, (const BYTE *)cmd,
                       (DWORD)((wcslen(cmd) + 1) * sizeof(wchar_t)));
        RegCloseKey(k);
    }
    if (RegCreateKeyExW(HKEY_CURRENT_USER, L"Software\\Classes\\.md", 0, NULL, 0,
                        KEY_WRITE, NULL, &k, NULL) == ERROR_SUCCESS) {
        const wchar_t *prog = L"MarkNote.md";
        RegSetValueExW(k, NULL, 0, REG_SZ, (const BYTE *)prog,
                       (DWORD)((wcslen(prog) + 1) * sizeof(wchar_t)));
        RegCloseKey(k);
    }
    set_label(g_status, L"已注册 .md 关联；若系统仍用别的程序，请到「设置 → 默认应用」选 MarkNote");
}

/* kept for WM_COPYDATA: a second launch asks this window to open something */
static void switch_root(const wchar_t *dir)
{
    open_path(dir);
}

static void apply_filter(const wchar_t *q)
{
    _snwprintf(g_filter, 128, L"%s", q ? q : L"");
    rebuild_tree();
    if (g_filter[0]) {
        wchar_t buf[200];
        _snwprintf(buf, 200, L"搜索「%s」：%d 篇", g_filter, g_hits);
        set_label(g_status, buf);
    } else update_status();
}

/* ------------------------------------------------------------ editing ops */

static void insert_wrap(const wchar_t *before, const wchar_t *after)
{
    DWORD s = 0, e = 0;
    wchar_t *sel;
    int n;
    wchar_t *ins;

    SendMessageW(g_editor, EM_GETSEL, (WPARAM)&s, (LPARAM)&e);
    n = (int)(e - s);
    sel = (wchar_t *)malloc(sizeof(wchar_t) * (n + 2));
    if (!sel) return;
    if (n > 0) {
        wchar_t *all = (wchar_t *)malloc(sizeof(wchar_t) * (GetWindowTextLengthW(g_editor) + 2));
        if (all) {
            GetWindowTextW(g_editor, all, GetWindowTextLengthW(g_editor) + 1);
            memcpy(sel, all + s, sizeof(wchar_t) * n);
            free(all);
        }
        sel[n] = 0;
    } else sel[0] = 0;

    ins = (wchar_t *)malloc(sizeof(wchar_t) * (n + wcslen(before) + wcslen(after) + 8));
    if (!ins) { free(sel); return; }
    _snwprintf(ins, n + (int)wcslen(before) + (int)wcslen(after) + 8,
               L"%s%s%s", before, sel, after);
    SendMessageW(g_editor, EM_REPLACESEL, TRUE, (LPARAM)ins);
    {
        DWORD ns = s + (DWORD)wcslen(before);
        SendMessageW(g_editor, EM_SETSEL, ns, ns + n);
    }
    free(ins);
    free(sel);
    SetFocus(g_editor);
}

static void prefix_line(const wchar_t *prefix)
{
    DWORD s = 0, e = 0;
    int lineStart = 0, i, n;
    wchar_t *all;

    SendMessageW(g_editor, EM_GETSEL, (WPARAM)&s, (LPARAM)&e);
    n = GetWindowTextLengthW(g_editor);
    all = (wchar_t *)malloc(sizeof(wchar_t) * (n + 2));
    if (!all) return;
    GetWindowTextW(g_editor, all, n + 1);
    for (i = (int)s - 1; i >= 0; i--) {
        if (all[i] == L'\n') { lineStart = i + 1; break; }
    }
    free(all);
    SendMessageW(g_editor, EM_SETSEL, lineStart, lineStart);
    SendMessageW(g_editor, EM_REPLACESEL, TRUE, (LPARAM)prefix);
    SendMessageW(g_editor, EM_SETSEL, s + (DWORD)wcslen(prefix), e + (DWORD)wcslen(prefix));
    SetFocus(g_editor);
}

/* ---------------------------------------------------------------- images */

/* absolute folder holding the current note */
static void note_dir(wchar_t *out, int cap)
{
    wchar_t full[MAX_PATH_LEN];
    int i;
    out[0] = 0;
    if (!g_curNote[0]) { _snwprintf(out, (size_t)cap, L"%s", g_root); return; }
    rel_to_full(g_curNote, full, MAX_PATH_LEN);
    for (i = (int)wcslen(full) - 1; i >= 0; i--) {
        if (full[i] == L'\\') { full[i] = 0; break; }
    }
    _snwprintf(out, (size_t)cap, L"%s", full);
}

static void stamp_name(const wchar_t *ext, wchar_t *out, int cap)
{
    SYSTEMTIME st;
    GetLocalTime(&st);
    _snwprintf(out, (size_t)cap, L"%04d%02d%02d-%02d%02d%02d%s",
               st.wYear, st.wMonth, st.wDay, st.wHour, st.wMinute, st.wSecond, ext);
}

/* drop an "![name](attachments/file)" reference at the caret */
static void insert_image_markdown(const wchar_t *relPath)
{
    wchar_t ins[MAX_REL + 64];
    DWORD s = 0, e = 0;

    if (g_viewMode == 3) s = e = (DWORD)GetWindowTextLengthW(g_editor);
    else SendMessageW(g_editor, EM_GETSEL, (WPARAM)&s, (LPARAM)&e);
    _snwprintf(ins, MAX_REL + 64, L"\r\n![图片](%s)\r\n", relPath);
    SendMessageW(g_editor, EM_SETSEL, s, s);
    SendMessageW(g_editor, EM_REPLACESEL, TRUE, (LPARAM)ins);
    after_insert();
    SetFocus(g_editor);
}

/* clipboard bitmap -> attachments/<stamp>.bmp next to the note */
static int save_clipboard_image(void)
{
    HANDLE hb;
    BITMAP bm;
    BITMAPINFOHEADER bi;
    HDC dc;
    int rowBytes, imgSize, ok = 0;
    unsigned char *bits = NULL;
    wchar_t dir[MAX_PATH_LEN], att[MAX_PATH_LEN], file[MAX_PATH_LEN + 32], name[64];
    HANDLE fh;
    DWORD wr;

    if (!g_curNote[0]) { set_label(g_status, L"先选一篇笔记再粘贴图片"); return 1; }
    if (!IsClipboardFormatAvailable(CF_BITMAP) || !OpenClipboard(g_main)) return 0;
    hb = GetClipboardData(CF_BITMAP);
    if (!hb || !GetObjectW(hb, sizeof(bm), &bm)) { CloseClipboard(); return 0; }

    note_dir(dir, MAX_PATH_LEN);
    _snwprintf(att, MAX_PATH_LEN, L"%s\\attachments", dir);
    ensure_dir(att);
    stamp_name(L".bmp", name, 64);
    _snwprintf(file, MAX_PATH_LEN + 32, L"%s\\%s", att, name);

    rowBytes = ((bm.bmWidth * 3 + 3) & ~3);
    imgSize = rowBytes * bm.bmHeight;

    ZeroMemory(&bi, sizeof(bi));
    bi.biSize = sizeof(bi);
    bi.biWidth = bm.bmWidth;
    bi.biHeight = bm.bmHeight;
    bi.biPlanes = 1;
    bi.biBitCount = 24;
    bi.biCompression = BI_RGB;
    bi.biSizeImage = imgSize;

    bits = (unsigned char *)malloc((size_t)imgSize);
    dc = GetDC(NULL);
    if (bits && dc) {
        if (GetDIBits(dc, (HBITMAP)hb, 0, (UINT)bm.bmHeight, bits, (BITMAPINFO *)&bi, DIB_RGB_COLORS)) {
            BITMAPFILEHEADER fhdr;
            ZeroMemory(&fhdr, sizeof(fhdr));
            fhdr.bfType = 0x4D42;
            fhdr.bfOffBits = sizeof(fhdr) + sizeof(bi);
            fhdr.bfSize = fhdr.bfOffBits + (DWORD)imgSize;
            fh = CreateFileW(file, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
            if (fh != INVALID_HANDLE_VALUE) {
                ok = WriteFile(fh, &fhdr, sizeof(fhdr), &wr, NULL) &&
                     WriteFile(fh, &bi, sizeof(bi), &wr, NULL) &&
                     WriteFile(fh, bits, (DWORD)imgSize, &wr, NULL);
                CloseHandle(fh);
                if (!ok) DeleteFileW(file);
            }
        }
        ReleaseDC(NULL, dc);
    }
    free(bits);
    CloseClipboard();
    if (!ok) { set_label(g_status, L"图片写入失败"); return 1; }

    {
        wchar_t rel[MAX_REL + 32];
        _snwprintf(rel, MAX_REL + 32, L"attachments/%s", name);
        insert_image_markdown(rel);
    }
    return 1;
}

/* pick an image file and copy it into attachments/ beside the note */
static void action_insert_image(void)
{
    wchar_t file[MAX_PATH_LEN], dir[MAX_PATH_LEN], att[MAX_PATH_LEN], dst[MAX_PATH_LEN];
    const wchar_t *leaf;
    OPENFILENAMEW ofn;
    TCHAR filter[] = L"图片\0*.png;*.jpg;*.jpeg;*.gif;*.webp;*.bmp;*.svg\0所有文件\0*.*\0\0";

    if (!g_curNote[0]) { set_label(g_status, L"先选一篇笔记再插入图片"); return; }
    file[0] = 0;
    ZeroMemory(&ofn, sizeof(ofn));
    ofn.lStructSize = sizeof(ofn);
    ofn.hwndOwner = g_main;
    ofn.lpstrFile = file;
    ofn.nMaxFile = MAX_PATH_LEN;
    ofn.lpstrFilter = filter;
    ofn.Flags = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST | OFN_EXPLORER;
    if (!GetOpenFileNameW(&ofn)) return;

    note_dir(dir, MAX_PATH_LEN);
    _snwprintf(att, MAX_PATH_LEN, L"%s\\attachments", dir);
    ensure_dir(att);
    leaf = wcsrchr(file, L'\\');
    leaf = leaf ? leaf + 1 : file;
    _snwprintf(dst, MAX_PATH_LEN, L"%s\\%s", att, leaf);
    if (_wcsicmp(dst, file) && !CopyFileW(file, dst, TRUE)) {
        wchar_t stamped[64];
        stamp_name(L".png", stamped, 64);
        _snwprintf(dst, MAX_PATH_LEN, L"%s\\%s", att, stamped);
        if (!CopyFileW(file, dst, TRUE)) {
            set_label(g_status, L"图片复制失败");
            return;
        }
    }
    {
        wchar_t rel[MAX_REL + 32];
        _snwprintf(rel, MAX_REL + 32, L"attachments/%s", wcsrchr(dst, L'\\') + 1);
        insert_image_markdown(rel);
    }
}

static void apply_zoom(void);

static LRESULT CALLBACK editor_proc(HWND h, UINT m, WPARAM wp, LPARAM lp,
                                    UINT_PTR id, DWORD_PTR ref)
{
    (void)id; (void)ref;
    if (m == WM_PASTE && save_clipboard_image()) return 0;
    /* Ctrl+wheel: the fastest way to make a 200-line note readable without
       leaving the keyboard or hunting a settings dialog */
    if (m == WM_MOUSEWHEEL && (GET_KEYSTATE_WPARAM(wp) & MK_CONTROL)) {
        int d = GET_WHEEL_DELTA_WPARAM(wp);
        if (d > 0 && g_fontPt < 22) { g_fontPt++; apply_zoom(); }
        else if (d < 0 && g_fontPt > 9) { g_fontPt--; apply_zoom(); }
        return 0;
    }
    return DefSubclassProc(h, m, wp, lp);
}

/* --------------------------------------------------------- insert commands
   The rendered view is read-only, so every block the user might want to add is
   available from a right-click menu there (and from the 插入 menu bar). After
   inserting we switch to 分栏 so the new block is visible in both halves. */

static void after_insert(void)
{
    if (!g_curNote[0]) return;
    g_dirty = 1;
    update_status();
    if (g_viewMode == 3) set_view(1);
    else if (g_viewMode == 0) SetFocus(g_editor);
    if (g_autosave) save_note_direct();
    render_preview();
    if (g_viewMode == 1 || g_viewMode == 3) render_rendered();
}

static void insert_snippet(const wchar_t *before, const wchar_t *ph, const wchar_t *after)
{
    wchar_t *buf;
    size_t need;
    DWORD s = 0, e = 0, total = 0;
    int head;

    if (!g_curNote[0]) { set_label(g_status, L"先选一篇笔记再插入"); return; }
    need = wcslen(before) + wcslen(ph) + wcslen(after) + 8;
    buf = (wchar_t *)malloc(sizeof(wchar_t) * need);
    if (!buf) return;
    wcscpy(buf, L"\r\n");
    wcscat(buf, before);
    wcscat(buf, ph);
    wcscat(buf, after);
    wcscat(buf, L"\r\n");

    /* In the rendered view there is no meaningful source caret, so new blocks
       go to the end of the document. */
    if (g_viewMode == 3) {
        e = s = (DWORD)GetWindowTextLengthW(g_editor);
    } else {
        SendMessageW(g_editor, EM_GETSEL, (WPARAM)&s, (LPARAM)&e);
    }
    total = (DWORD)wcslen(buf);
    SendMessageW(g_editor, EM_SETSEL, s, s);
    SendMessageW(g_editor, EM_REPLACESEL, TRUE, (LPARAM)buf);
    head = 2 + (int)wcslen(before);
    /* caret right after the new block: the next insert lands below it instead
       of overwriting the placeholder we just put there */
    SendMessageW(g_editor, EM_SETSEL, s + total, s + total);
    (void)head;
    free(buf);
    after_insert();
}

static void insert_datetime(void)
{
    SYSTEMTIME st;
    wchar_t stamp[64];
    GetLocalTime(&st);
    _snwprintf(stamp, 64, L"%04d-%02d-%02d %02d:%02d",
               st.wYear, st.wMonth, st.wDay, st.wHour, st.wMinute);
    insert_snippet(L"", stamp, L"");
}

/* double-click a heading in the rendered view -> put the source caret there */
static void jump_to_heading(const wchar_t *text)
{
    int n = GetWindowTextLengthW(g_editor), i, lineStart = 0, hit = -1;
    wchar_t *all;

    if (!text || !text[0] || n <= 0) return;
    all = (wchar_t *)malloc(sizeof(wchar_t) * (size_t)(n + 2));
    if (!all) return;
    GetWindowTextW(g_editor, all, n + 1);
    for (i = 0; i <= n; i++) {
        int end = i, j, hashes = 0;
        if (i < n && all[i] != L'\n') continue;
        if (end > lineStart && all[end - 1] == L'\r') end--;
        j = lineStart;
        while (j < end && all[j] == L'#') { j++; hashes++; }
        if (hashes >= 1 && hashes <= 6) {
            while (j < end && (all[j] == L' ' || all[j] == L'\t')) j++;
            if (j < end && (int)wcslen(text) == end - j &&
                !wcsncmp(all + j, text, (size_t)(end - j))) hit = lineStart;
        }
        lineStart = i + 1;
    }
    free(all);
    if (hit < 0) { set_label(g_status, L"源码里没找到这个标题（可能在代码块里）"); return; }
    SendMessageW(g_editor, EM_SETSEL, (WPARAM)hit, (LPARAM)hit);
    if (g_viewMode == 3) set_view(1);
    SetFocus(g_editor);
    set_label(g_status, L"已跳到该标题");
}

/* one menu definition shared by the 插入 menu bar and the rendered right-click */
static void add_insert_items(HMENU m)
{
    HMENU hd = CreatePopupMenu();
    AppendMenuW(hd, MF_STRING, IDC_INS_H1, L"一级标题  #");
    AppendMenuW(hd, MF_STRING, IDC_INS_H2, L"二级标题  ##");
    AppendMenuW(hd, MF_STRING, IDC_INS_H3, L"三级标题  ###");
    AppendMenuW(m, MF_POPUP, (UINT_PTR)hd, L"标题");
    AppendMenuW(m, MF_STRING, IDC_INS_CODE, L"代码块");
    AppendMenuW(m, MF_STRING, IDC_INS_MERMAID, L"Mermaid 图");
    AppendMenuW(m, MF_STRING, IDC_INS_TABLE, L"表格");
    AppendMenuW(m, MF_STRING, IDC_INS_TASKS, L"任务清单");
    AppendMenuW(m, MF_STRING, IDC_INS_LIST, L"无序列表");
    AppendMenuW(m, MF_STRING, IDC_INS_QUOTE, L"引用");
    AppendMenuW(m, MF_SEPARATOR, 0, NULL);
    AppendMenuW(m, MF_STRING, IDC_INS_LINK, L"链接");
    AppendMenuW(m, MF_STRING, IDC_INSERT_IMAGE, L"图片文件…\tCtrl+Shift+I");
    AppendMenuW(m, MF_STRING, IDC_PASTE_IMAGE, L"粘贴剪贴板图片\tCtrl+Shift+V");
    AppendMenuW(m, MF_SEPARATOR, 0, NULL);
    AppendMenuW(m, MF_STRING, IDC_INS_HR, L"分隔线");
    AppendMenuW(m, MF_STRING, IDC_INS_DATETIME, L"日期时间");
}

static void show_insert_menu(void)
{
    HMENU m = CreatePopupMenu();
    POINT pt;
    int cmd;
    add_insert_items(m);
    AppendMenuW(m, MF_SEPARATOR, 0, NULL);
    AppendMenuW(m, MF_STRING, IDC_RENDER_TOGGLE, L"回到 Markdown 原文\tCtrl+E");
    GetCursorPos(&pt);
    SetForegroundWindow(g_main);
    cmd = (int)TrackPopupMenu(m, TPM_RETURNCMD | TPM_RIGHTBUTTON | TPM_NONOTIFY,
                              pt.x, pt.y, 0, g_main, NULL);
    DestroyMenu(m);
    if (cmd) SendMessageW(g_main, WM_COMMAND, MAKEWPARAM(cmd, 0), 0);
}

/* ------------------------------------------------------------- state json */

#ifdef UI_BRIDGE_ENABLE
static void json_esc_w(const wchar_t *w, char *out, int cap)
{
    char u8[2048];
    int i = 0, o = 0;
    u8[0] = 0;
    if (w && w[0]) WideCharToMultiByte(CP_UTF8, 0, w, -1, u8, sizeof(u8), NULL, NULL);
    while (u8[i] && o < cap - 8) {
        char c = u8[i++];
        if (c == '"' || c == '\\') { out[o++] = '\\'; out[o++] = c; }
        else if ((unsigned char)c < 0x20) out[o++] = ' ';
        else out[o++] = c;
    }
    out[o] = 0;
}

static const char *view_name(void)
{
    return g_viewMode == 0 ? "editor" : g_viewMode == 1 ? "split" :
           g_viewMode == 2 ? "preview" : "rendered";
}

static int state_provider(char *buf, int cap)
{
    char rootEsc[2200], curEsc[1200], qEsc[400], cur2Esc[2200], fmtEsc[64];
    json_esc_w(g_root, rootEsc, sizeof(rootEsc));
    json_esc_w(g_curNote, curEsc, sizeof(curEsc));
    json_esc_w(g_curNote2, cur2Esc, sizeof(cur2Esc));
    json_esc_w(g_filter, qEsc, sizeof(qEsc));
    json_esc_w(fmt_name_for_path(g_curNote), fmtEsc, sizeof(fmtEsc));
    return snprintf(buf, cap,
        "{\"root\":\"%s\",\"roots\":%d,\"hidden\":%d,"
        "\"note_count\":%d,\"folder_count\":%d,"
        "\"current_path\":\"%s\",\"dirty\":%s,\"autosave\":%s,\"view_mode\":\"%s\","
        "\"chars\":%d,\"lines\":%d,\"search_query\":\"%s\",\"search_hits\":%d,"
        "\"trash_count\":%d,\"saved_ts\":%ld,\"bridge_port\":%d,"
        "\"sidebar\":%s,\"focus\":%s,\"recent\":%d,\"collapsed\":%d,"
        "\"dual\":%s,\"current_path2\":\"%s\",\"dirty2\":%s,"
        "\"sidebar_w\":%d,\"font_pt\":%d,\"split_pct\":%d,"
        "\"format\":\"%s\",\"formats\":\"%llu\"}",
        rootEsc, g_rootN, g_hiddenN, g_noteCount, g_folderCount, curEsc,
        g_dirty ? "true" : "false", g_autosave ? "true" : "false", view_name(),
        GetWindowTextLengthW(g_editor),
        (int)SendMessageW(g_editor, EM_GETLINECOUNT, 0, 0),
        qEsc, g_hits, g_trashCount, (long)g_savedTs, g_uiPort,
        g_sideVisible ? "true" : "false", g_focus ? "true" : "false", g_recentN, g_collapsedN,
        g_dual ? "true" : "false", cur2Esc, g_dirty2 ? "true" : "false",
        g_sideW, g_fontPt, g_splitPct, fmtEsc, g_fmtMask);
}

#endif

/* ------------------------------------------------------------------- ui */

static HFONT make_font(int pt, int weight, const wchar_t *face)
{
    return CreateFontW(-MulDiv(pt, g_dpi, 72), 0, 0, 0, weight, FALSE, FALSE, FALSE,
                       DEFAULT_CHARSET, OUT_TT_PRECIS, CLIP_DEFAULT_PRECIS,
                       CLEARTYPE_QUALITY, DEFAULT_PITCH | FF_DONTCARE, face);
}

static HWND mk(const wchar_t *cls, const wchar_t *text, DWORD style, DWORD ex,
               int id, HFONT font)
{
    HWND h = CreateWindowExW(ex, cls, text, style | WS_CHILD | WS_VISIBLE,
                             0, 0, 10, 10, g_main, (HMENU)(INT_PTR)id,
                             GetModuleHandleW(NULL), NULL);
    if (h && font) SendMessageW(h, WM_SETFONT, (WPARAM)font, TRUE);
    return h;
}

/* every toolbar control gets a one-line explanation: the eight glyph buttons
   are the main source of "what does this do" questions */
static void add_tip(HWND tip, HWND ctl, const wchar_t *text)
{
    TOOLINFOW ti;
    ZeroMemory(&ti, sizeof(ti));
    ti.cbSize = sizeof(ti);
    ti.uFlags = TTF_IDISHWND | TTF_SUBCLASS;
    ti.hwnd = g_main;
    ti.uId = (UINT_PTR)ctl;
    ti.lpszText = (LPWSTR)text;
    SendMessageW(tip, TTM_ADDTOOLW, 0, (LPARAM)&ti);
}

static void build_tooltips(void)
{
    HWND tip = CreateWindowExW(WS_EX_TOPMOST, TOOLTIPS_CLASSW, NULL,
                               WS_POPUP | TTS_ALWAYSTIP | TTS_NOPREFIX,
                               0, 0, 0, 0, g_main, NULL, GetModuleHandleW(NULL), NULL);
    if (!tip) return;
    SendMessageW(tip, TTM_SETMAXTIPWIDTH, 0, S(320));
    add_tip(tip, g_btOpen, L"打开目录（Ctrl+O）");
    add_tip(tip, g_btSide, L"显示 / 隐藏目录（Ctrl+B）");
    add_tip(tip, g_btnNewNote, L"新建笔记（Ctrl+N）");
    add_tip(tip, g_btnNewFolder, L"新建文件夹（Ctrl+Shift+N）");
    add_tip(tip, g_btnSave, L"保存（Ctrl+S，默认自动保存）");
    add_tip(tip, g_fmt[0], L"一级标题");
    add_tip(tip, g_fmt[1], L"二级标题");
    add_tip(tip, g_fmt[2], L"加粗");
    add_tip(tip, g_fmt[3], L"斜体");
    add_tip(tip, g_fmt[4], L"无序列表");
    add_tip(tip, g_fmt[5], L"行内代码");
    add_tip(tip, g_btnImgMenu, L"插入图片：本地文件或剪贴板");
    add_tip(tip, g_btnMore, L"插入、重命名、删除、导出、快捷键");
    add_tip(tip, g_viewBtn[0], L"编辑 Markdown 源码（F9 可循环）");
    add_tip(tip, g_viewBtn[1], L"左边源码，右边实时渲染（F9）");
    add_tip(tip, g_viewBtn[2], L"纯文本快速预览：表格/图片/图表以源码显示");
    add_tip(tip, g_viewBtn[3], L"完整渲染：图片、表格、Mermaid（Ctrl+E）");
    add_tip(tip, g_title, L"标题就是文件名：输入后按 Enter 改名，Esc 取消");
}

static HWND mkbtn(const wchar_t *text, int id)
{
    return mk(L"Button", text, WS_TABSTOP | BS_PUSHBUTTON, 0, id, g_fontBtn);
}

/* Four explicit view buttons, drawn by us so the active one is obvious.
   Native push-buttons all look alike; "current mode" needs a pressed state. */
static HWND mkviewbtn(const wchar_t *text, int id)
{
    return mk(L"Button", text, WS_TABSTOP | BS_OWNERDRAW, 0, id, g_fontBtn);
}

static void draw_view_button(const DRAWITEMSTRUCT *dis)
{
    int idx = (int)dis->CtlID - IDC_VIEW_EDIT;
    int active;
    COLORREF bg, fg, border;
    HBRUSH br;
    HPEN pen;
    HGDIOBJ oldBr, oldPen, oldFont;
    wchar_t text[32];
    RECT r;

    if (idx < 0 || idx > 3 || !dis || !dis->hwndItem) return;
    active = (idx == g_viewMode);
    if (active) {
        bg = RGB(9, 105, 218);
        fg = RGB(255, 255, 255);
        border = bg;
    } else {
        bg = (dis->itemState & ODS_SELECTED) ? RGB(232, 237, 243) : RGB(246, 248, 250);
        fg = RGB(31, 35, 40);
        border = RGB(209, 217, 224);
    }
    br = CreateSolidBrush(bg);
    pen = CreatePen(PS_SOLID, 1, border);
    oldBr = SelectObject(dis->hDC, br);
    oldPen = SelectObject(dis->hDC, pen);
    r = dis->rcItem;
    RoundRect(dis->hDC, r.left, r.top, r.right, r.bottom, 6, 6);

    GetWindowTextW(dis->hwndItem, text, 31);
    text[31] = 0;
    SetBkMode(dis->hDC, TRANSPARENT);
    SetTextColor(dis->hDC, fg);
    oldFont = SelectObject(dis->hDC, g_fontBtn);
    DrawTextW(dis->hDC, text, -1, &r, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
    SelectObject(dis->hDC, oldFont);
    if (dis->itemState & ODS_FOCUS)
        DrawFocusRect(dis->hDC, &r);

    SelectObject(dis->hDC, oldPen);
    SelectObject(dis->hDC, oldBr);
    DeleteObject(pen);
    DeleteObject(br);
}

static void create_ui(void)
{
    g_brushBg = CreateSolidBrush(RGB(255, 255, 255));
    g_brushPane = CreateSolidBrush(RGB(246, 247, 249));

    /* The page title is an edit field, not a label: OneNote's Ctrl+N lands in
       the title, and here the title is the .md file name. It sits at the top of
       the document column, so the tree column can start with search right under
       the toolbar. */
    g_title = mk(L"Edit", L"", WS_TABSTOP | ES_AUTOHSCROLL, 0, IDC_TITLE, g_fontTitle);
    SendMessageW(g_title, EM_SETCUEBANNER, TRUE, (LPARAM)L"无标题笔记");
    SendMessageW(g_title, EM_SETMARGINS, EC_LEFTMARGIN | EC_RIGHTMARGIN,
                 MAKELPARAM(S(2), S(6)));
    SetWindowSubclass(g_title, title_proc, 3, 0);
    g_path = mk(L"Static", L"", SS_RIGHT | SS_ENDELLIPSIS | SS_CENTERIMAGE, 0, IDC_PATH, g_fontSmall);
    g_hdrLine = CreateWindowExW(0, L"Static", NULL, WS_CHILD | SS_ETCHEDHORZ,
                                0, 0, 1, 1, g_main, (HMENU)(INT_PTR)IDC_HDRLINE,
                                GetModuleHandleW(NULL), NULL);

    g_btOpen = mkbtn(L"打开目录", IDC_OPEN);
    g_btSide = mkbtn(L"目录", IDC_SIDEBAR);
    g_btnNewNote = mkbtn(L"＋ 笔记", IDC_NEWNOTE);
    g_btnNewFolder = mkbtn(L"＋ 文件夹", IDC_NEWFOLDER);
    g_btnSave = mkbtn(L"保存", IDC_SAVE);
    g_btnRename = mkbtn(L"改名", IDC_RENAME);
    g_btnDelete = mkbtn(L"删除", IDC_DELETE);

    g_fmt[0] = mkbtn(L"H1", IDC_FMT_H1);
    g_fmt[1] = mkbtn(L"H2", IDC_FMT_H2);
    g_fmt[2] = mkbtn(L"B", IDC_FMT_B);
    g_fmt[3] = mkbtn(L"I", IDC_FMT_I);
    g_fmt[4] = mkbtn(L"列表", IDC_FMT_LIST);
    g_fmt[5] = mkbtn(L"代码", IDC_FMT_CODE);
    g_fmt[6] = mkbtn(L">", IDC_FMT_QUOTE);
    g_fmt[7] = mkbtn(L"链接", IDC_FMT_LINK);

    g_viewBtn[0] = mkviewbtn(L"编辑", IDC_VIEW_EDIT);
    g_viewBtn[1] = mkviewbtn(L"分栏", IDC_VIEW_SPLIT);
    g_viewBtn[2] = mkviewbtn(L"纯文本", IDC_VIEW_PREVIEW);
    g_viewBtn[3] = mkviewbtn(L"渲染", IDC_VIEW_RENDER);
    /* Hidden compatibility drivers for older bridge scripts. The visible UI
       has four explicit buttons now, but btn.mode / btn.render keep working. */
    g_btnMode = mkbtn(L"", IDC_MODE);
    g_btnRender = mkbtn(L"", IDC_BTN_RENDER);
    ShowWindow(g_btnMode, SW_HIDE);
    ShowWindow(g_btnRender, SW_HIDE);
    MoveWindow(g_btnMode, 0, 0, 1, 1, FALSE);
    MoveWindow(g_btnRender, 0, 0, 1, 1, FALSE);
    g_btnImage = mkbtn(L"图片", IDC_INSERT_IMAGE);
    g_btnPaste = mkbtn(L"贴图", IDC_PASTE_IMAGE);
    update_side_button();
    g_chkAuto = mk(L"Button", L"自动保存", WS_TABSTOP | BS_AUTOCHECKBOX, 0, IDC_CHK_AUTO, g_fontUI);
    SendMessageW(g_chkAuto, BM_SETCHECK, BST_CHECKED, 0);

    g_status = mk(L"Static", L"就绪", SS_RIGHT | SS_ENDELLIPSIS, 0, IDC_STATUS, g_fontSmall);
    g_tip = mk(L"Static", L"F1 快捷键 · 标题即文件名 · 右键插入结构 · Ctrl+B 收起目录",
               SS_LEFT | SS_ENDELLIPSIS, 0, IDC_TIP, g_fontSmall);

    g_search = mk(L"Edit", L"", WS_TABSTOP | ES_AUTOHSCROLL, WS_EX_CLIENTEDGE, IDC_SEARCH, g_fontUI);
    SendMessageW(g_search, EM_SETCUEBANNER, TRUE, (LPARAM)L"搜索标题或正文…");
    g_btnSearch = mkbtn(L"搜", IDC_BTN_SEARCH);

    g_tree = mk(WC_TREEVIEWW, L"",
                WS_TABSTOP | TVS_HASBUTTONS | TVS_HASLINES | TVS_LINESATROOT |
                TVS_SHOWSELALWAYS | TVS_EDITLABELS | WS_VSCROLL, WS_EX_CLIENTEDGE,
                IDC_TREE, g_fontUI);
    /* folder / note icons from the shell so a 200-row tree can be scanned by
       shape instead of by reading every label */
    {
        SHFILEINFOW sfi;
        HIMAGELIST il;
        ZeroMemory(&sfi, sizeof(sfi));
        il = (HIMAGELIST)SHGetFileInfoW(L"C:\\", FILE_ATTRIBUTE_DIRECTORY, &sfi, sizeof(sfi),
                                        SHGFI_SYSICONINDEX | SHGFI_SMALLICON |
                                        SHGFI_USEFILEATTRIBUTES);
        if (il) {
            SendMessageW(g_tree, TVM_SETIMAGELIST, TVSIL_NORMAL, (LPARAM)il);
            g_iconFolder = sfi.iIcon;
        }
        ZeroMemory(&sfi, sizeof(sfi));
        il = (HIMAGELIST)SHGetFileInfoW(L"note.md", FILE_ATTRIBUTE_NORMAL, &sfi, sizeof(sfi),
                                        SHGFI_SYSICONINDEX | SHGFI_SMALLICON |
                                        SHGFI_USEFILEATTRIBUTES);
        if (il) g_iconNote = sfi.iIcon;
    }

    g_editor = mk(L"Edit", L"",
                  WS_TABSTOP | WS_VSCROLL | ES_MULTILINE | ES_AUTOVSCROLL |
                  ES_WANTRETURN | ES_NOHIDESEL, WS_EX_CLIENTEDGE, IDC_EDITOR, g_fontMono);
    SendMessageW(g_editor, EM_SETLIMITTEXT, 0x7FFFFFFE, 0);
    SetWindowSubclass(g_editor, editor_proc, 1, 0);
    SendMessageW(g_editor, EM_SETCUEBANNER, TRUE,
                   (LPARAM)L"Ctrl+N 新建笔记，或从左侧选一篇开始写");

    g_editor2 = mk(L"Edit", L"",
                   WS_TABSTOP | WS_VSCROLL | ES_MULTILINE | ES_AUTOVSCROLL |
                   ES_WANTRETURN | ES_NOHIDESEL, WS_EX_CLIENTEDGE, IDC_EDITOR2, g_fontMono);
    SendMessageW(g_editor2, EM_SETLIMITTEXT, 0x7FFFFFFE, 0);
    SendMessageW(g_editor2, EM_SETCUEBANNER, TRUE,
                   (LPARAM)L"副栏：左树右键「在副栏打开」，Ctrl+\\ 收起");
    SetWindowSubclass(g_editor2, editor_proc, 2, 0);

    g_btnMore = mkbtn(L"⋯", IDC_MORE);
    g_btnImgMenu = mkbtn(L"图片 ▾", IDC_IMG_MENU);
    /* pane headers: only visible in dual mode, 22px, tell you which file is
       which at a glance instead of one long breadcrumb */
    g_pane1 = mk(L"Static", L"", SS_LEFT | SS_ENDELLIPSIS, 0, IDC_PANE1, g_fontSmall);
    g_pane2 = mk(L"Static", L"", SS_LEFT | SS_ENDELLIPSIS, 0, IDC_PANE2, g_fontSmall);
    /* hidden 1x1 drivers so the bridge can exercise layout commands */
    {
        struct { int id; const char *name; } cmds[] = {
            {IDC_ZOOM_IN, "cmd.zoom_in"}, {IDC_ZOOM_OUT, "cmd.zoom_out"},
            {IDC_SIDE_NARROW, "cmd.side_narrow"}, {IDC_SIDE_WIDE, "cmd.side_wide"},
            {IDC_SIDE_RESET, "cmd.side_reset"}, {IDC_SPLIT_HALF, "cmd.split_half"}, {IDC_SPLIT_EDIT, "cmd.split_edit"},
            {IDC_RELOAD_EXTERNAL, "cmd.reload_external"}, {IDC_OVERWRITE_EXTERNAL, "cmd.overwrite_external"}
        };
        int ci;
        for (ci = 0; ci < (int)(sizeof(cmds) / sizeof(cmds[0])); ci++) {
            HWND hb = CreateWindowExW(0, L"Button", L"", WS_CHILD, 0, 0, 1, 1, g_main,
                                      (HMENU)(INT_PTR)cmds[ci].id, GetModuleHandleW(NULL), NULL);
            ui_bridge_register(hb, cmds[ci].name);
            (void)hb;
        }
    }

    md_init();
    g_preview = mk(md_class_name(), L"",
                   WS_VSCROLL | ES_MULTILINE | ES_READONLY, WS_EX_CLIENTEDGE,
                   IDC_PREVIEW, g_fontUI);
    SendMessageW(g_preview, EM_SETBKGNDCOLOR, 0, (LPARAM)RGB(255, 255, 255));
    SendMessageW(g_preview, EM_SETMARGINS, EC_LEFTMARGIN | EC_RIGHTMARGIN,
                 MAKELPARAM(S(10), S(10)));

    /* Rendered view host. A plain child window; WebView2 is parented into it
       lazily so a missing runtime never blocks the rest of the app. */
    g_rendered = CreateWindowExW(0, L"Static", L"",
                                 WS_CHILD | WS_CLIPCHILDREN | WS_CLIPSIBLINGS,
                                 0, 0, 10, 10, g_main,
                                 (HMENU)(INT_PTR)IDC_RENDERED, GetModuleHandleW(NULL), NULL);

    /* bridge registration: stable ids only */
    ui_bridge_register(g_btnNewNote, "btn.new_note");
    ui_bridge_register(g_btnNewFolder, "btn.new_folder");
    ui_bridge_register(g_btnSave, "btn.save");
    ui_bridge_register(g_btnRename, "btn.rename");
    ui_bridge_register(g_btnDelete, "btn.delete");
    ui_bridge_register(g_btnMode, "btn.mode");
    ui_bridge_register(g_viewBtn[0], "btn.view_edit");
    ui_bridge_register(g_viewBtn[1], "btn.view_split");
    ui_bridge_register(g_viewBtn[2], "btn.view_preview");
    ui_bridge_register(g_viewBtn[3], "btn.view_render");
    ui_bridge_register(g_btOpen, "btn.open");
    ui_bridge_register(g_btSide, "btn.sidebar");
    ui_bridge_register(g_chkAuto, "chk.autosave");
    ui_bridge_register(g_search, "edit.search");
    ui_bridge_register(g_btnSearch, "btn.search");
    ui_bridge_register(g_tree, "tree.notes");
    ui_bridge_register(g_editor, "edit.markdown");
    ui_bridge_register(g_editor2, "edit.markdown2");
    ui_bridge_register(g_preview, "preview.content");
    ui_bridge_register(g_rendered, "preview.rendered");
    ui_bridge_register(g_btnRender, "btn.render");
    ui_bridge_register(g_btnImage, "btn.image");
    ui_bridge_register(g_btnPaste, "btn.paste_image");
    ui_bridge_register(g_btnImgMenu, "btn.image_menu");
    ui_bridge_register(g_btnMore, "btn.more");
    ui_bridge_register(g_pane1, "lbl.pane1");
    ui_bridge_register(g_pane2, "lbl.pane2");
    ui_bridge_register(g_title, "lbl.title");
    ui_bridge_register(g_path, "lbl.path");
    ui_bridge_register(g_status, "lbl.status");
    ui_bridge_register(g_tip, "lbl.tip");
    ui_bridge_register(g_fmt[0], "btn.fmt_h1");
    ui_bridge_register(g_fmt[1], "btn.fmt_h2");
    ui_bridge_register(g_fmt[2], "btn.fmt_bold");
    ui_bridge_register(g_fmt[3], "btn.fmt_italic");
    ui_bridge_register(g_fmt[4], "btn.fmt_list");
    ui_bridge_register(g_fmt[5], "btn.fmt_code");
    ui_bridge_register(g_fmt[6], "btn.fmt_quote");
    ui_bridge_register(g_fmt[7], "btn.fmt_link");
    /* Invisible command buttons: the bridge can drive every insert command
       without a real UI surface, which is what makes them testable. */
    {
        static const struct { int id; const char *name; } cmds[] = {
            { IDC_INS_H1, "cmd.ins_h1" }, { IDC_INS_H2, "cmd.ins_h2" },
            { IDC_INS_H3, "cmd.ins_h3" }, { IDC_INS_CODE, "cmd.ins_code" },
            { IDC_INS_MERMAID, "cmd.ins_mermaid" }, { IDC_INS_TABLE, "cmd.ins_table" },
            { IDC_INS_TASKS, "cmd.ins_tasks" }, { IDC_INS_LIST, "cmd.ins_list" },
            { IDC_INS_QUOTE, "cmd.ins_quote" }, { IDC_INS_LINK, "cmd.ins_link" },
            { IDC_INS_HR, "cmd.ins_hr" }, { IDC_INS_DATETIME, "cmd.ins_datetime" },
            { IDC_REMOVE_LIST, "cmd.remove_list" },
            { IDC_RESTORE_HIDDEN, "cmd.restore_hidden" },
            { IDC_OPEN_PARENT, "cmd.open_parent" },
            { IDC_PLACE_UP, "cmd.place_up" },
            { IDC_PLACE_DOWN, "cmd.place_down" },
            { IDC_COLLAPSE_ALL, "cmd.collapse_all" },
            { IDC_CLEAR_RECENT, "cmd.clear_recent" },
            { IDC_EXPORT_HTML, "cmd.export_html" },
            { IDC_EXPORT_PDF, "cmd.export_pdf" },
            { IDC_NEW_WINDOW, "cmd.new_window" },
            { IDC_FILE_ASSOC, "cmd.file_assoc" },
            { IDC_MOVE_INTO, "cmd.move_into" },
            { IDC_DUAL_TOGGLE, "cmd.dual" },
            { IDC_DUAL_OPEN, "cmd.dual_open" },
            { IDC_KEYS, "cmd.keys" },
            { IDC_ASSOC_SETTINGS, "cmd.assoc_settings" },
            { IDC_TITLE_COMMIT, "cmd.title_commit" },
            { IDC_FMTGRP_MD, "cmd.fmt_md" },
            { IDC_FMTGRP_TEXT, "cmd.fmt_text" },
            { IDC_FMTGRP_DATA, "cmd.fmt_data" },
            { IDC_FMTGRP_WEB, "cmd.fmt_web" },
            { IDC_FMTGRP_CODE, "cmd.fmt_code" },
            { IDC_FMTGRP_DOC, "cmd.fmt_doc" },
            { IDC_FMTGRP_ALL, "cmd.fmt_all" },
            { IDC_FMTGRP_RESET, "cmd.fmt_reset" }
        };
        size_t ci;
        for (ci = 0; ci < sizeof(cmds) / sizeof(cmds[0]); ci++) {
            HWND h = CreateWindowExW(0, L"Button", L"", WS_CHILD, 0, 0, 1, 1, g_main,
                                     (HMENU)(INT_PTR)cmds[ci].id, GetModuleHandleW(NULL), NULL);
            ui_bridge_register(h, cmds[ci].name);
            (void)h;
        }
        /* hidden target box for "move selected into <folder>" — the bridge
           drives it, and it keeps the move path testable without a mouse */
        {
            HWND h = CreateWindowExW(0, L"Edit", L"", WS_CHILD, 0, 0, 1, 1, g_main,
                                     (HMENU)(INT_PTR)IDC_MOVEDEST, GetModuleHandleW(NULL), NULL);
            ui_bridge_register(h, "edit.movedest");
            (void)h;
        }
    }

    ui_bridge_set_state_provider(state_provider);
    build_tooltips();
}

static void layout(void)
{
    RECT rc;
    int W, H, pad, toolbarH, titleRowH, statusH, treeW, contentTop, x, y;
    int btnH, searchH, treeTop, sideTop;
    int editorX, editorW, previewX, previewW, editTop, editH, rightW;
    int showChrome = g_focus ? 0 : 1;
    int showSide = (g_sideVisible && !g_focus) ? 1 : 0;
    int i;

    GetClientRect(g_main, &rc);
    W = rc.right;
    H = rc.bottom;
    pad = S(14);
    /* The toolbar owns the top strip. Below it the window splits into two
       columns: the tree column starts with search, while the document column
       starts with title/path. The title therefore belongs to the page it
       names, not to a full-width global header. */
    toolbarH = showChrome ? S(46) : 0;
    titleRowH = showChrome ? S(34) : 0;
    statusH = showChrome ? S(26) : 0;
    btnH = S(28);
    searchH = S(26);

    if (showSide) {
        treeW = S(g_sideW);
        if (treeW < S(170)) treeW = S(170);
        {
            int cap = (int)(W * 0.38);
            if (cap > S(420)) cap = S(420);
            if (treeW > cap) treeW = cap;
        }
    } else {
        treeW = 0;
    }
    editorX = showSide ? (pad + treeW + S(10)) : pad;
    rightW = W - pad - editorX;
    if (rightW < S(120)) rightW = S(120);
    sideTop = showChrome ? (toolbarH + S(6)) : S(6);
    contentTop = showChrome ? (sideTop + titleRowH + S(4)) : S(6);

    {
        int autoW = S(84), autoGap = S(8), gap = S(4);
        int vw[4] = { S(54), S(54), S(64), S(54) };
        int viewW = vw[0] + vw[1] + vw[2] + vw[3] + gap * 3;
        int autoX = W - pad - autoW;
        int viewX = autoX - autoGap - viewW;
        int titleW = rightW * 54 / 100;
        int pathX, pathW;
        if (titleW < S(180)) titleW = S(180);
        if (titleW > S(420)) titleW = S(420);
        if (titleW > rightW - S(100)) titleW = rightW - S(100);
        if (titleW < S(100)) titleW = S(100);
        pathX = editorX + titleW + S(12);
        pathW = W - pad - pathX;
        if (pathW < 0) pathW = 0;
        MoveWindow(g_title, editorX, sideTop + S(2), titleW, S(30), TRUE);
        MoveWindow(g_path, pathX, sideTop + S(1), pathW, S(32), TRUE);
        MoveWindow(g_chkAuto, autoX, S(6), autoW, btnH, TRUE);
        for (i = 0; i < 4; i++) {
            MoveWindow(g_viewBtn[i], viewX, S(6), vw[i], btnH, TRUE);
            viewX += vw[i] + gap;
        }
        MoveWindow(g_hdrLine, editorX, sideTop + titleRowH - S(1), rightW, S(2), TRUE);
    }

    /* Action bar: open/sidebar/new/save + the six writing formats + image/more.
       At narrow widths the gaps and a few labels compress so this row never
       collides with the view buttons on the right. */
    y = 0;
    x = pad;
    {
        int compact = (W < S(1180));
        int openW = compact ? S(68) : S(74);
        int sideW = compact ? S(46) : S(52);
        int newW = compact ? S(78) : S(86);
        int folderW = compact ? S(92) : S(100);
        int saveW = compact ? S(46) : S(50);
        int imgW = compact ? S(52) : S(58);
        int moreW = compact ? S(30) : S(34);
        int gap1 = compact ? S(4) : S(6);
        int gap2 = compact ? S(8) : S(14);
        int gap3 = compact ? S(8) : S(16);
        int fw[6];
        int fg = compact ? S(4) : S(5);
        if (compact) {
            fw[0] = S(32); fw[1] = S(32); fw[2] = S(26);
            fw[3] = S(26); fw[4] = S(36); fw[5] = S(36);
        } else {
            fw[0] = S(34); fw[1] = S(34); fw[2] = S(28);
            fw[3] = S(28); fw[4] = S(40); fw[5] = S(40);
        }
        MoveWindow(g_btOpen, x, y + S(6), openW, btnH, TRUE); x += openW + gap1;
        MoveWindow(g_btSide, x, y + S(6), sideW, btnH, TRUE); x += sideW + gap2;
        MoveWindow(g_btnNewNote, x, y + S(6), newW, btnH, TRUE); x += newW + gap1;
        MoveWindow(g_btnNewFolder, x, y + S(6), folderW, btnH, TRUE); x += folderW + gap2;
        MoveWindow(g_btnSave, x, y + S(6), saveW, btnH, TRUE); x += saveW + gap3;
        for (i = 0; i < 6; i++) {
            MoveWindow(g_fmt[i], x, y + S(6), fw[i], btnH, TRUE);
            x += fw[i] + fg;
        }
        x += S(4);
        MoveWindow(g_btnImgMenu, x, y + S(6), imgW, btnH, TRUE); x += imgW + gap1;
        MoveWindow(g_btnMore, x, y + S(6), moreW, btnH, TRUE);
    }

    if (showSide) {
        MoveWindow(g_search, pad, sideTop, treeW - S(46), searchH, TRUE);
        MoveWindow(g_btnSearch, pad + treeW - S(42), sideTop, S(42), searchH, TRUE);
        treeTop = sideTop + searchH + S(6);
        MoveWindow(g_tree, pad, treeTop, treeW, H - statusH - treeTop - S(8), TRUE);
    }

    editTop = contentTop;
    editH = H - statusH - editTop - S(8);
    if (editH < S(60)) editH = S(60);

    if (g_viewMode == 0) {
        editorW = W - pad - editorX;
        previewW = 0;
        previewX = W;
    } else if (g_viewMode == 3) {
        editorW = 0;
        previewW = 0;
        previewX = W;
        MoveWindow(g_rendered, editorX, editTop, W - pad - editorX, editH, TRUE);
        wv_resize(g_wv, W - pad - editorX, editH);
    } else if (g_viewMode == 2) {
        editorW = 0;
        previewX = editorX;
        previewW = W - pad - editorX;
    } else {
        /* editor : renderer is the user's choice, default 3:2. A fixed ratio
           made tables wrap at 1280px, so the gutter is draggable. */
        int avail = W - pad - editorX;
        int gap = S(10);
        editorW = (avail - gap) * g_splitPct / 100;
        if (editorW < S(260)) editorW = S(260);
        if (avail - gap - editorW < S(220)) editorW = avail - gap - S(220);
        if (editorW < 0) editorW = 0;
        previewX = editorX + editorW + gap;
        previewW = avail - gap - editorW;
        if (g_viewMode == 1) {
            MoveWindow(g_rendered, previewX, editTop, previewW, editH, TRUE);
            wv_resize(g_wv, previewW, editH);
        }
    }
    if (editorW < 0) editorW = 0;
    if (previewW < 0) previewW = 0;

    /* two documents side by side: the split keeps both panes equal, because
       the whole point is comparing two notes, not previewing one */
    if (g_dual && g_viewMode == 0) {
        int avail = W - pad - editorX;
        int half = (avail - S(10)) / 2;
        int hdr = S(22);
        if (half < S(80)) half = S(80);
        MoveWindow(g_pane1, editorX, editTop, half, hdr, TRUE);
        MoveWindow(g_pane2, editorX + half + S(10), editTop, avail - half - S(10), hdr, TRUE);
        MoveWindow(g_editor, editorX, editTop + hdr, half, editH - hdr, TRUE);
        MoveWindow(g_editor2, editorX + half + S(10), editTop + hdr,
                   avail - half - S(10), editH - hdr, TRUE);
        editorW = 0;   /* already placed */
    }

    if (editorW > 0) MoveWindow(g_editor, editorX, editTop, editorW, editH, TRUE);
    if (previewW > 0) MoveWindow(g_preview, previewX, editTop, previewW, editH, TRUE);
    MoveWindow(g_tip, pad, H - statusH + S(2), (int)(W * 0.62), statusH - S(4), TRUE);
    MoveWindow(g_status, (int)(W * 0.62), H - statusH + S(2),
               W - (int)(W * 0.62) - pad, statusH - S(4), TRUE);

    ShowWindow(g_title, showChrome ? SW_SHOW : SW_HIDE);
    ShowWindow(g_path, showChrome ? SW_SHOW : SW_HIDE);
    ShowWindow(g_hdrLine, showChrome ? SW_SHOW : SW_HIDE);
    for (i = 0; i < 4; i++)
        ShowWindow(g_viewBtn[i], showChrome ? SW_SHOW : SW_HIDE);
    ShowWindow(g_chkAuto, showChrome ? SW_SHOW : SW_HIDE);
    ShowWindow(g_btnNewNote, showChrome ? SW_SHOW : SW_HIDE);
    ShowWindow(g_btnNewFolder, showChrome ? SW_SHOW : SW_HIDE);
    ShowWindow(g_btnSave, showChrome ? SW_SHOW : SW_HIDE);
    /* reachable by bridge and by ⋯, not worth toolbar space */
    ShowWindow(g_btnRename, SW_HIDE);
    ShowWindow(g_btnDelete, SW_HIDE);
    ShowWindow(g_btOpen, showChrome ? SW_SHOW : SW_HIDE);
    ShowWindow(g_btSide, showChrome ? SW_SHOW : SW_HIDE);
    {
        int editable = (g_viewMode == 0 || g_viewMode == 1);
        for (i = 0; i < 8; i++) {
            ShowWindow(g_fmt[i], (showChrome && i < 6 && editable) ? SW_SHOW : SW_HIDE);
            EnableWindow(g_fmt[i], editable);
        }
        ShowWindow(g_btnImage, SW_HIDE);
        ShowWindow(g_btnPaste, SW_HIDE);
        ShowWindow(g_btnImgMenu, (showChrome && editable) ? SW_SHOW : SW_HIDE);
        EnableWindow(g_btnImgMenu, editable);
    }
    ShowWindow(g_btnMore, showChrome ? SW_SHOW : SW_HIDE);
    ShowWindow(g_pane1, (g_dual && g_viewMode == 0 && showChrome) ? SW_SHOW : SW_HIDE);
    ShowWindow(g_pane2, (g_dual && g_viewMode == 0 && showChrome) ? SW_SHOW : SW_HIDE);
    ShowWindow(g_tip, showChrome ? SW_SHOW : SW_HIDE);
    ShowWindow(g_status, showChrome ? SW_SHOW : SW_HIDE);

    ShowWindow(g_search, showSide ? SW_SHOW : SW_HIDE);
    ShowWindow(g_btnSearch, showSide ? SW_SHOW : SW_HIDE);
    ShowWindow(g_tree, showSide ? SW_SHOW : SW_HIDE);
    ShowWindow(g_editor, (g_viewMode == 2 || g_viewMode == 3) ? SW_HIDE : SW_SHOW);
    ShowWindow(g_editor2, (g_dual && g_viewMode == 0) ? SW_SHOW : SW_HIDE);
    ShowWindow(g_preview, (g_viewMode == 2) ? SW_SHOW : SW_HIDE);
    ShowWindow(g_rendered, (g_viewMode == 1 || g_viewMode == 3) ? SW_SHOW : SW_HIDE);
}

static void apply_zoom(void)
{
    HFONT nf = make_font(g_fontPt, FW_NORMAL, L"Consolas");
    if (!nf) return;
    SendMessageW(g_editor, WM_SETFONT, (WPARAM)nf, TRUE);
    SendMessageW(g_editor2, WM_SETFONT, (WPARAM)nf, TRUE);
    if (g_fontMono && g_fontMono != nf) DeleteObject(g_fontMono);
    g_fontMono = nf;
    layout();
    wchar_t b[64];
    _snwprintf(b, 64, L"字号 %d pt", g_fontPt);
    set_label(g_status, b);
}

/* ------------------------------------------------------------------ settings */
static void settings_path(wchar_t *out, int cap)
{
    wchar_t appdata[MAX_PATH_LEN];
    GetEnvironmentVariableW(L"APPDATA", appdata, MAX_PATH_LEN);
    ensure_dir(appdata);
    {
        wchar_t dir[MAX_PATH_LEN];
        wjoin(dir, MAX_PATH_LEN, appdata, L"MarkNote");
        ensure_dir(dir);
    }
    if (g_slot <= 1)
        wjoin(out, cap, appdata, L"MarkNote\\state.ini");
    else {
        wchar_t leaf[32];
        _snwprintf(leaf, 32, L"MarkNote\\state%d.ini", g_slot);
        wjoin(out, cap, appdata, leaf);
    }
}

/* settings are UTF-16 on purpose: Chinese folder names must survive a locale
   change, and the [profile] API writes ANSI on a plain .ini. */
static void ini_put(HANDLE h, const wchar_t *fmt, ...)
{
    wchar_t line[4096];
    DWORD wr = 0;
    va_list ap;
    int n;
    va_start(ap, fmt);
    n = _vsnwprintf(line, 4095, fmt, ap);
    va_end(ap);
    if (n < 0) n = 4095;
    line[n] = 0;
    WriteFile(h, line, (DWORD)(wcslen(line) * sizeof(wchar_t)), &wr, NULL);
}

static int ini_get(const wchar_t *text, const wchar_t *section, const wchar_t *key,
                   wchar_t *out, int cap)
{
    const wchar_t *p = text;
    wchar_t cur[80];
    size_t klen = wcslen(key);

    out[0] = 0;
    cur[0] = 0;
    while (p && *p) {
        const wchar_t *e = p;
        size_t n;
        while (*e && *e != L'\n') e++;
        n = (size_t)(e - p);
        if (n && p[n - 1] == L'\r') n--;
        if (n >= 2 && p[0] == L'[' && p[n - 1] == L']') {
            size_t m = n - 2;
            if (m > 79) m = 79;
            wmemcpy(cur, p + 1, m);
            cur[m] = 0;
        } else if (cur[0] && !_wcsicmp(cur, section) && n > klen &&
                   !_wcsnicmp(p, key, klen) && p[klen] == L'=') {
            size_t m = n - klen - 1, i;
            if (m > (size_t)cap - 1) m = (size_t)cap - 1;
            for (i = 0; i < m; i++) out[i] = p[klen + 1 + i];
            out[m] = 0;
            while (m && (out[m - 1] == L' ' || out[m - 1] == L'\t')) out[--m] = 0;
            return 1;
        }
        p = (*e) ? e + 1 : e;
    }
    return 0;
}

static int ini_get_int(const wchar_t *text, const wchar_t *section, const wchar_t *key, int def)
{
    wchar_t buf[64];
    if (!ini_get(text, section, key, buf, 64)) return def;
    return _wtoi(buf);
}

static void load_settings(void)
{
    wchar_t ini[MAX_PATH_LEN], buf[MAX_PATH_LEN], *text = NULL;
    int i, n;

    if (!g_fmtMask) fmt_set_default();
    settings_path(ini, MAX_PATH_LEN);

    if (read_text(ini, &text)) {
        n = ini_get_int(text, L"workspace", L"count", 0);
        if (n > MAX_ROOTS) n = MAX_ROOTS;
        for (i = 0; i < n; i++) {
            wchar_t key[32];
            int isFile;
            _snwprintf(key, 32, L"root%d", i);
            if (!ini_get(text, L"workspace", key, buf, MAX_PATH_LEN)) continue;
            if (!buf[0] || !path_exists(buf)) continue;
            _snwprintf(key, 32, L"file%d", i);
            isFile = ini_get_int(text, L"workspace", key, 0);
            place_add(buf, isFile ? 1 : 0);
        }
        n = ini_get_int(text, L"hidden", L"count", 0);
        if (n > MAX_HIDDEN) n = MAX_HIDDEN;
        for (i = 0; i < n && g_hiddenN < MAX_HIDDEN; i++) {
            wchar_t key[32];
            _snwprintf(key, 32, L"h%d", i);
            if (ini_get(text, L"hidden", key, buf, MAX_PATH_LEN) && buf[0]) hidden_add(buf);
        }
        n = ini_get_int(text, L"recent", L"count", 0);
        if (n > MAX_RECENT) n = MAX_RECENT;
        g_recentN = 0;
        for (i = 0; i < n; i++) {
            wchar_t key[32];
            _snwprintf(key, 32, L"r%d", i);
            if (ini_get(text, L"recent", key, buf, MAX_PATH_LEN) && buf[0] && path_exists(buf))
                _snwprintf(g_recent[g_recentN++], MAX_REL, L"%s", buf);
        }
        n = ini_get_int(text, L"collapsed", L"count", 0);
        if (n > MAX_FOLD_STATE) n = MAX_FOLD_STATE;
        g_collapsedN = 0;
        for (i = 0; i < n; i++) {
            wchar_t key[32];
            _snwprintf(key, 32, L"c%d", i);
            if (ini_get(text, L"collapsed", key, buf, MAX_PATH_LEN) && buf[0])
                collapsed_set(buf, 1);
        }
        n = ini_get_int(text, L"expanded", L"count", 0);
        if (n > MAX_FOLD_STATE) n = MAX_FOLD_STATE;
        g_expandedN = 0;
        for (i = 0; i < n; i++) {
            wchar_t key[32];
            _snwprintf(key, 32, L"e%d", i);
            if (ini_get(text, L"expanded", key, buf, MAX_PATH_LEN) && buf[0])
                expanded_set(buf, 1);
        }
        g_autosave = ini_get_int(text, L"app", L"autosave", 1);
        g_viewMode = ini_get_int(text, L"app", L"view", 0);
        if (g_viewMode < 0 || g_viewMode > 3) g_viewMode = 0;
        g_sideVisible = ini_get_int(text, L"app", L"sidebar", 1) ? 1 : 0;
        g_sideW = ini_get_int(text, L"app", L"side_w", 240);
        if (g_sideW < 170) g_sideW = 170;
        if (g_sideW > 420) g_sideW = 420;
        g_fontPt = ini_get_int(text, L"app", L"font_pt", 11);
        if (g_fontPt < 9) g_fontPt = 9;
        if (g_fontPt > 22) g_fontPt = 22;
        g_splitPct = ini_get_int(text, L"app", L"split", 60);
        if (g_splitPct < 30) g_splitPct = 30;
        if (g_splitPct > 75) g_splitPct = 75;
        if (ini_get(text, L"app", L"formats", buf, MAX_PATH_LEN)) {
            wchar_t *end = NULL;
            unsigned long long m = wcstoull(buf, &end, 10);
            if (end && end != buf) {
                unsigned long long valid = (FMT_COUNT >= 64) ? ~0ULL : ((1ULL << FMT_COUNT) - 1);
                g_fmtMask = m & valid;
            }
        }
        if (!g_fmtMask) fmt_set_default();
        if (ini_get(text, L"app", L"last", buf, MAX_PATH_LEN) && path_exists(buf))
            _snwprintf(g_curNote, MAX_REL, L"%s", buf);
        free(text);
    }
    if (!g_rootN) {
        /* 1.4 and older kept a single vault in an ANSI .ini */
        GetPrivateProfileStringW(L"app", L"root", L"", buf, MAX_PATH_LEN, ini);
        if (buf[0] && path_isdir(buf)) place_add(buf, 0);
        g_autosave = GetPrivateProfileIntW(L"app", L"autosave", 1, ini);
        g_viewMode = GetPrivateProfileIntW(L"app", L"view", 0, ini);
        if (g_viewMode < 0 || g_viewMode > 3) g_viewMode = 0;
        g_sideVisible = GetPrivateProfileIntW(L"app", L"sidebar", 1, ini) ? 1 : 0;
        GetPrivateProfileStringW(L"app", L"last", L"", buf, MAX_PATH_LEN, ini);
        if (buf[0] && path_exists(buf)) _snwprintf(g_curNote, MAX_REL, L"%s", buf);
    }
}

static void save_settings(void)
{
    wchar_t ini[MAX_PATH_LEN], key[32];
    HANDLE h;
    RECT wr;
    int i;

    settings_path(ini, MAX_PATH_LEN);
    h = CreateFileW(ini, GENERIC_WRITE, FILE_SHARE_READ, NULL, CREATE_ALWAYS,
                    FILE_ATTRIBUTE_NORMAL, NULL);
    if (h == INVALID_HANDLE_VALUE) return;
    {
        DWORD wr2 = 0;
        wchar_t bom = 0xFEFF;
        WriteFile(h, &bom, sizeof(bom), &wr2, NULL);
    }
    ini_put(h, L"[workspace]\ncount=%d\n", g_rootN);
    for (i = 0; i < g_rootN; i++) {
        ini_put(h, L"root%d=%s\n", i, g_roots[i].path);
        ini_put(h, L"file%d=%d\n", i, g_roots[i].isFile);
    }
    ini_put(h, L"[hidden]\ncount=%d\n", g_hiddenN);
    for (i = 0; i < g_hiddenN; i++) ini_put(h, L"h%d=%s\n", i, g_hidden[i]);
    ini_put(h, L"[recent]\ncount=%d\n", g_recentN);
    for (i = 0; i < g_recentN; i++) ini_put(h, L"r%d=%s\n", i, g_recent[i]);
    ini_put(h, L"[collapsed]\ncount=%d\n", g_collapsedN);
    for (i = 0; i < g_collapsedN; i++) ini_put(h, L"c%d=%s\n", i, g_collapsed[i]);
    ini_put(h, L"[expanded]\ncount=%d\n", g_expandedN);
    for (i = 0; i < g_expandedN; i++) ini_put(h, L"e%d=%s\n", i, g_expanded[i]);
    ini_put(h, L"[app]\nlast=%s\n", g_curNote);
    ini_put(h, L"autosave=%d\nview=%d\nsidebar=%d\nside_w=%d\nfont_pt=%d\nsplit=%d\nformats=%llu\n",
            g_autosave, g_viewMode, g_sideVisible, g_sideW, g_fontPt, g_splitPct,
            g_fmtMask);
    if (g_main && GetWindowRect(g_main, &wr)) {
        ini_put(h, L"x=%ld\ny=%ld\nw=%ld\nh=%ld\n",
                (long)wr.left, (long)wr.top,
                (long)(wr.right - wr.left), (long)(wr.bottom - wr.top));
    }
    FlushFileBuffers(h);
    CloseHandle(h);
    (void)key;
}

/* ------------------------------------------------------------------ wndproc */

static void do_search(void)
{
    wchar_t q[128];
    GetWindowTextW(g_search, q, 128);
    apply_filter(q);
}

static void rename_apply(HTREEITEM item, const wchar_t *newLabel)
{
    TNode *n = node_of(item);
    wchar_t clean[300], newRel[MAX_REL], oldFull[MAX_PATH_LEN], newFull[MAX_PATH_LEN];
    int i, o = 0;
    const wchar_t *bad = L"\\/:*?\"<>|";

    if (!n || !newLabel) return;
    for (i = 0; newLabel[i] && o < 280; i++) {
        wchar_t c = newLabel[i];
        if (c == L'\\' || c == L'/' || c == L':' || c == L'*' || c == L'?' ||
            c == L'"' || c == L'<' || c == L'>' || c == L'|') c = L'-';
        if (c < 32) continue;
        clean[o++] = c;
    }
    clean[o] = 0;
    while (o > 0 && clean[o - 1] == L' ') clean[--o] = 0;
    if (!o) return;
    (void)bad;

    if (n->isDir) {
        wchar_t parent[MAX_REL];
        rel_parent(n->rel, parent, MAX_REL);
        if (parent[0]) _snwprintf(newRel, MAX_REL, L"%s\\%s", parent, clean);
        else _snwprintf(newRel, MAX_REL, L"%s", clean);
    } else {
        wchar_t parent[MAX_REL], base[300];
        const wchar_t *ext = fmt_ext_for_path(n->rel);
        size_t L = wcslen(clean), el = wcslen(ext);
        _snwprintf(base, 300, L"%s", clean);
        if (L < el || _wcsicmp(base + (L >= el ? L - el : 0), ext) != 0)
            _snwprintf(base, 300, L"%s%s", clean, ext);
        rel_parent(n->rel, parent, MAX_REL);
        if (parent[0]) _snwprintf(newRel, MAX_REL, L"%s\\%s", parent, base);
        else _snwprintf(newRel, MAX_REL, L"%s", base);
    }

    rel_to_full(n->rel, oldFull, MAX_PATH_LEN);
    rel_to_full(newRel, newFull, MAX_PATH_LEN);
    if (!wcscmp(newRel, n->rel)) return;
    if (path_exists(newFull)) {
        set_label(g_status, L"同名已存在，改名取消");
        return;
    }
    if (MoveFileW(oldFull, newFull)) {
        if (!n->isDir && path_eq(g_curNote, n->rel)) _snwprintf(g_curNote, MAX_REL, L"%s", newRel);
        if (!n->isDir && path_eq(g_curNote2, n->rel)) _snwprintf(g_curNote2, MAX_PATH_LEN, L"%s", newRel);
        if (path_eq(g_curFolder, n->rel)) _snwprintf(g_curFolder, MAX_REL, L"%s", newRel);
        if (!n->isDir) {
            recent_remove(n->rel);
            recent_add(newRel);
        }
        if (n->isRoot) {
            int ri = root_index_of(n->rel);
            if (ri >= 0) _snwprintf(g_roots[ri].path, MAX_PATH_LEN, L"%s", newRel);
            refresh_primary_root();
            update_caption();
        }
        rebuild_tree();
        tree_select_rel(newRel);
        update_header();
        save_settings();
    } else set_label(g_status, L"改名失败");
}

static const wchar_t *format_group_name(int group)
{
    switch (group) {
    case FMT_GROUP_MD: return L"Markdown";
    case FMT_GROUP_TEXT: return L"纯文本";
    case FMT_GROUP_DATA: return L"数据与配置";
    case FMT_GROUP_WEB: return L"网页与样式";
    case FMT_GROUP_CODE: return L"编程代码";
    default: return L"其他文档";
    }
}

static const wchar_t *format_group_menu_text(int group)
{
    switch (group) {
    case FMT_GROUP_MD: return L"Markdown 笔记（.md / .markdown）";
    case FMT_GROUP_TEXT: return L"纯文本与日志（.txt / .log）";
    case FMT_GROUP_DATA: return L"数据与配置（.json / .yaml / .csv …）";
    case FMT_GROUP_WEB: return L"网页与样式（.html / .css …）";
    case FMT_GROUP_CODE: return L"编程代码（.c / .py / .js …）";
    default: return L"其他文档（.rst / .adoc / .tex …）";
    }
}

static void format_apply_mask(unsigned long long mask, const wchar_t *what)
{
    wchar_t msg[300];
    if (!mask) return;
    g_fmtMask = mask;
    save_settings();
    rebuild_tree();
    refresh_menu();
    update_header();
    update_status();
    if (what) {
        if (g_curNote[0] && !fmt_path_enabled(g_curNote))
            _snwprintf(msg, 300, L"目录显示：%s · 当前文档仍打开，但已不在目录中", what);
        else
            _snwprintf(msg, 300, L"目录显示：%s", what);
        set_label(g_status, msg);
    }
}

static void format_toggle_group(int group)
{
    unsigned long long m = fmt_group_mask(group);
    unsigned long long next = fmt_group_on(group) ? (g_fmtMask & ~m) : (g_fmtMask | m);
    wchar_t msg[160];

    if (!next) {
        set_label(g_status, L"至少保留一种文本格式，目录不能全部为空");
        return;
    }
    _snwprintf(msg, 160, L"%s", format_group_name(group));
    format_apply_mask(next, msg);
}

static void refresh_menu(void)
{
    HMENU old;
    if (!g_main) return;
    old = g_menu;
    g_menu = build_menu();
    SetMenu(g_main, g_menu);
    DrawMenuBar(g_main);
    if (old) DestroyMenu(old);
}

static HMENU build_menu(void)
{
    HMENU bar = CreateMenu(), f = CreatePopupMenu(), e = CreatePopupMenu();
    HMENU v = CreatePopupMenu(), h = CreatePopupMenu(), ins = CreatePopupMenu();
    HMENU fm = CreatePopupMenu();
    int g;

    AppendMenuW(f, MF_STRING, IDC_NEWNOTE, L"新建笔记\tCtrl+N");
    AppendMenuW(f, MF_STRING, IDC_NEWFOLDER, L"新建文件夹\tCtrl+Shift+N");
    AppendMenuW(f, MF_SEPARATOR, 0, NULL);
    AppendMenuW(f, MF_STRING, IDC_OPEN, L"打开目录加入工作区…\tCtrl+O");
    AppendMenuW(f, MF_STRING, IDC_OPENFILE, L"打开 Markdown 文件…\tCtrl+Shift+O");
    AppendMenuW(f, MF_STRING, IDC_RELOAD_EXTERNAL, L"重新载入外部版本（放弃本地修改）");
    AppendMenuW(f, MF_STRING, IDC_OVERWRITE_EXTERNAL, L"保留本地内容并覆盖外部版本");
    AppendMenuW(f, MF_STRING, IDC_REMOVE_LIST, L"从列表移除当前选中项\tCtrl+Shift+Delete");
    AppendMenuW(f, MF_STRING, IDC_RESTORE_PLACE, L"恢复上次移除的位置");
    AppendMenuW(f, MF_STRING, IDC_RESTORE_HIDDEN, L"恢复从列表移除的项");
    AppendMenuW(f, MF_SEPARATOR, 0, NULL);
    AppendMenuW(f, MF_STRING, IDC_PLACE_UP, L"位置上移\tCtrl+Alt+↑");
    AppendMenuW(f, MF_STRING, IDC_PLACE_DOWN, L"位置下移\tCtrl+Alt+↓");
    AppendMenuW(f, MF_STRING, IDC_COLLAPSE_ALL, L"折叠 / 展开全部位置\tCtrl+Shift+B");
    AppendMenuW(f, MF_STRING, IDC_CLEAR_RECENT, L"清空「最近打开」");
    AppendMenuW(f, MF_SEPARATOR, 0, NULL);
    AppendMenuW(f, MF_STRING, IDC_EXPORT_HTML, L"导出为 HTML…");
    AppendMenuW(f, MF_STRING, IDC_EXPORT_PDF, L"导出为 PDF…");
    AppendMenuW(f, MF_SEPARATOR, 0, NULL);
    AppendMenuW(f, MF_STRING, IDC_NEW_WINDOW, L"在新窗口打开当前笔记");
    AppendMenuW(f, MF_STRING, IDC_FILE_ASSOC, L"关联 .md 文件（可再次点击取消）");
    AppendMenuW(f, MF_STRING, IDC_ASSOC_SETTINGS, L"打开 Windows 默认应用设置…");
    AppendMenuW(f, MF_SEPARATOR, 0, NULL);
    AppendMenuW(f, MF_STRING, IDC_REVEAL, L"在资源管理器中显示");
    AppendMenuW(f, MF_STRING, IDC_REFRESH, L"刷新目录\tF5");
    AppendMenuW(f, MF_SEPARATOR, 0, NULL);
    AppendMenuW(f, MF_STRING, IDC_SAVE, L"保存\tCtrl+S");
    AppendMenuW(f, MF_SEPARATOR, 0, NULL);
    AppendMenuW(f, MF_STRING, IDC_QUIT, L"退出");

    AppendMenuW(e, MF_STRING, IDC_UNDELETE, L"撤销删除\tCtrl+Alt+Z");
    AppendMenuW(e, MF_SEPARATOR, 0, NULL);
    AppendMenuW(e, MF_STRING, IDC_RENAME, L"重命名\tF2");
    AppendMenuW(e, MF_STRING, IDC_DELETE, L"删除\tDel");
    AppendMenuW(e, MF_SEPARATOR, 0, NULL);
    AppendMenuW(e, MF_SEPARATOR, 0, NULL);
    AppendMenuW(e, MF_STRING, IDC_INSERT_IMAGE, L"插入图片文件…\tCtrl+Shift+I");
    AppendMenuW(e, MF_STRING, IDC_PASTE_IMAGE, L"粘贴剪贴板图片\tCtrl+Shift+V");
    AppendMenuW(e, MF_STRING, IDC_FOCUS_SEARCH, L"查找\tCtrl+F");

    AppendMenuW(v, MF_STRING, IDC_VIEW_EDIT, L"编辑模式");
    AppendMenuW(v, MF_STRING, IDC_VIEW_SPLIT, L"分栏模式\tF9");
    AppendMenuW(v, MF_STRING, IDC_SPLIT_HALF, L"分栏比例 1:1");
    AppendMenuW(v, MF_STRING, IDC_SPLIT_EDIT, L"分栏比例 3:2（编辑器优先）");
    AppendMenuW(v, MF_STRING, IDC_VIEW_PREVIEW, L"纯文本预览（极快，不含图表）");
    AppendMenuW(v, MF_STRING, IDC_RENDER_TOGGLE, L"渲染视图（图片 / 图表）\tCtrl+E");
    AppendMenuW(v, MF_SEPARATOR, 0, NULL);
    AppendMenuW(v, MF_STRING, IDC_DUAL_TOGGLE, L"双栏：同一窗口并排两篇\tCtrl+\\");
    AppendMenuW(v, MF_STRING, IDC_DUAL_OPEN, L"把选中笔记打开到副栏");
    AppendMenuW(v, MF_SEPARATOR, 0, NULL);
    AppendMenuW(v, MF_STRING, IDC_SIDEBAR, L"显示/隐藏目录\tCtrl+B");
    AppendMenuW(v, MF_STRING, IDC_FOCUS, L"专注模式\tF11");
    AppendMenuW(v, MF_SEPARATOR, 0, NULL);
    {
        HMENU sw = CreatePopupMenu();
        AppendMenuW(sw, MF_STRING, IDC_SIDE_NARROW, L"窄（190）");
        AppendMenuW(sw, MF_STRING, IDC_SIDE_RESET, L"标准（240）\tCtrl+0");
        AppendMenuW(sw, MF_STRING, IDC_SIDE_WIDE, L"宽（320）");
        AppendMenuW(v, MF_POPUP, (UINT_PTR)sw, L"目录宽度（也可拖动分隔条）");
    }
    AppendMenuW(v, MF_STRING, IDC_ZOOM_IN, L"放大字号\tCtrl+=");
    AppendMenuW(v, MF_STRING, IDC_ZOOM_OUT, L"缩小字号\tCtrl+-");

    AppendMenuW(fm, MF_STRING | MF_DISABLED, 0, L"勾选后，左侧目录才显示这一类文件");
    AppendMenuW(fm, MF_SEPARATOR, 0, NULL);
    for (g = 0; g < FMT_GROUP_COUNT; g++) {
        static const UINT ids[FMT_GROUP_COUNT] = {
            IDC_FMTGRP_MD, IDC_FMTGRP_TEXT, IDC_FMTGRP_DATA,
            IDC_FMTGRP_WEB, IDC_FMTGRP_CODE, IDC_FMTGRP_DOC
        };
        AppendMenuW(fm, MF_STRING | (fmt_group_on(g) ? MF_CHECKED : 0),
                    ids[g], format_group_menu_text(g));
    }
    AppendMenuW(fm, MF_SEPARATOR, 0, NULL);
    AppendMenuW(fm, MF_STRING, IDC_FMTGRP_ALL, L"启用全部文本格式");
    AppendMenuW(fm, MF_STRING, IDC_FMTGRP_RESET, L"仅显示 Markdown");
    AppendMenuW(fm, MF_SEPARATOR, 0, NULL);
    AppendMenuW(fm, MF_STRING, IDC_REFRESH, L"重新扫描目录\tF5");

    AppendMenuW(h, MF_STRING, IDC_KEYS, L"快捷键一览\tF1");
    AppendMenuW(h, MF_STRING, IDC_ABOUT, L"关于 MarkNote…");

    AppendMenuW(bar, MF_POPUP, (UINT_PTR)f, L"文件");
    AppendMenuW(bar, MF_POPUP, (UINT_PTR)e, L"编辑");
    add_insert_items(ins);


    AppendMenuW(bar, MF_POPUP, (UINT_PTR)v, L"视图");
    AppendMenuW(bar, MF_POPUP, (UINT_PTR)fm, L"格式");
    AppendMenuW(bar, MF_POPUP, (UINT_PTR)ins, L"插入");
    AppendMenuW(bar, MF_POPUP, (UINT_PTR)h, L"帮助");
    return bar;
}

/* the second copy of MarkNote hands its vault to the running window */
static int signal_existing_instance(void)
{
    HWND prev = FindWindowW(CLS_NAME, NULL);
    if (!prev) return 0;
    ShowWindow(prev, SW_RESTORE);
    SetForegroundWindow(prev);
    if ((g_rootFromArgs && g_root[0]) || g_openOnStart[0]) {
        COPYDATASTRUCT cd;
        const wchar_t *what = g_openOnStart[0] ? g_openOnStart : g_root;
        cd.dwData = 0x4D4E5231;
        cd.cbData = (DWORD)((wcslen(what) + 1) * sizeof(wchar_t));
        cd.lpData = (void *)what;
        SendMessageW(prev, WM_COPYDATA, 0, (LPARAM)&cd);
    }
    return 1;
}

/* -------- toolbar dropdowns: keep the rare or destructive actions one click
   away without giving them a permanent button ------------------------------ */

static void popup_under(HWND btn, HMENU m)
{
    RECT r;
    POINT pt;
    GetWindowRect(btn, &r);
    pt.x = r.left;
    pt.y = r.bottom + 2;
    SetForegroundWindow(g_main);
    TrackPopupMenu(m, TPM_LEFTALIGN | TPM_TOPALIGN, pt.x, pt.y, 0, g_main, NULL);
    DestroyMenu(m);
}

static void show_image_menu(void)
{
    HMENU m = CreatePopupMenu();
    AppendMenuW(m, MF_STRING, IDC_INSERT_IMAGE, L"插入图片文件…");
    AppendMenuW(m, MF_STRING, IDC_PASTE_IMAGE, L"粘贴剪贴板图片");
    popup_under(g_btnImgMenu, m);
}

static void show_more_menu(void)
{
    HMENU m = CreatePopupMenu();
    HMENU ins = CreatePopupMenu();
    AppendMenuW(ins, MF_STRING, IDC_INS_H3, L"三级标题");
    AppendMenuW(ins, MF_STRING, IDC_INS_TABLE, L"表格");
    AppendMenuW(ins, MF_STRING, IDC_INS_TASKS, L"待办清单");
    AppendMenuW(ins, MF_STRING, IDC_INS_LIST, L"项目列表");
    AppendMenuW(ins, MF_STRING, IDC_INS_QUOTE, L"引用");
    AppendMenuW(ins, MF_STRING, IDC_INS_LINK, L"链接");
    AppendMenuW(ins, MF_STRING, IDC_INS_CODE, L"代码块");
    AppendMenuW(ins, MF_STRING, IDC_INS_MERMAID, L"流程图 (Mermaid)");
    AppendMenuW(ins, MF_STRING, IDC_INS_HR, L"分隔线");
    AppendMenuW(ins, MF_SEPARATOR, 0, NULL);
    AppendMenuW(ins, MF_STRING, IDC_PASTE_IMAGE, L"粘贴图片");
    AppendMenuW(ins, MF_STRING, IDC_INS_DATETIME, L"日期时间");
    AppendMenuW(m, MF_POPUP, (UINT_PTR)ins, L"插入");
    AppendMenuW(m, MF_SEPARATOR, 0, NULL);
    AppendMenuW(m, MF_STRING, IDC_RENAME, L"重命名\tF2");
    AppendMenuW(m, MF_STRING, IDC_DELETE, L"删除\tDel");
    AppendMenuW(m, MF_SEPARATOR, 0, NULL);
    AppendMenuW(m, MF_STRING, IDC_EXPORT_HTML, L"导出 HTML…");
    AppendMenuW(m, MF_STRING, IDC_EXPORT_PDF, L"导出 PDF…");
    AppendMenuW(m, MF_STRING, IDC_OPEN_PARENT, L"在资源管理器中显示");
    AppendMenuW(m, MF_STRING, IDC_NEW_WINDOW, L"在新窗口打开");
    AppendMenuW(m, MF_SEPARATOR, 0, NULL);
    AppendMenuW(m, MF_STRING, IDC_KEYS, L"快捷键一览\tF1");
    popup_under(g_btnMore, m);
}

/* x of the 10px gutter between the tree and the editor; -1 when hidden */
static int splitter_x(void)
{
    RECT rc;
    int W, treeW;
    if (!g_sideVisible || g_focus) return -1;
    GetClientRect(g_main, &rc);
    W = rc.right;
    treeW = S(g_sideW);
    if (treeW < S(170)) treeW = S(170);
    {
        int cap = (int)(W * 0.38);
        if (cap > S(420)) cap = S(420);
        if (treeW > cap) treeW = cap;
    }
    return S(14) + treeW + S(5);
}

/* x of the editor/renderer gutter in split view; -1 when not in split */
static int split_gap_x(void)
{
    RECT rc;
    int W, pad, treeW, editorX, avail, gap, ew;
    if (g_viewMode != 1 || g_focus) return -1;
    GetClientRect(g_main, &rc);
    W = rc.right;
    pad = S(14);
    treeW = 0;
    if (g_sideVisible) {
        treeW = S(g_sideW);
        if (treeW < S(170)) treeW = S(170);
        {
            int cap = (int)(W * 0.38);
            if (cap > S(420)) cap = S(420);
            if (treeW > cap) treeW = cap;
        }
    }
    editorX = g_sideVisible ? (pad + treeW + S(10)) : pad;
    avail = W - pad - editorX;
    gap = S(10);
    ew = (avail - gap) * g_splitPct / 100;
    if (ew < S(260)) ew = S(260);
    if (avail - gap - ew < S(220)) ew = avail - gap - S(220);
    if (ew < 0) ew = 0;
    return editorX + ew + gap / 2;
}

static LRESULT CALLBACK WndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp)
{
    if (ui_bridge_handle_message(hwnd, msg, wp, lp)) return 0;

    switch (msg) {
    case WV_WM_CONTEXT_MENU:
        show_insert_menu();
        return 0;

    case WV_WM_JUMP_TO: {
        wchar_t *jump = (wchar_t *)lp;
        if (jump) { jump_to_heading(jump); free(jump); }
        return 0;
    }

    case WV_WM_SCROLL:
        sync_preview_to_editor((double)lp / 10000.0);
        return 0;

    case WM_CREATE:
        g_main = hwnd;
        DragAcceptFiles(hwnd, TRUE);   /* drop a folder or a .md anywhere on the window */
        create_ui();
        rebuild_tree();
        if (g_openOnStart[0]) {
            open_path(g_openOnStart);
            g_openOnStart[0] = 0;
        } else if (g_curNote[0]) load_note(g_curNote, 1);
        else update_header();
        update_status();
        SendMessageW(g_chkAuto, BM_SETCHECK, g_autosave ? BST_CHECKED : BST_UNCHECKED, 0);
        return 0;

    case WM_SIZE:
        layout();
        return 0;

    case WM_SETCURSOR:
        if (LOWORD(lp) == HTCLIENT) {
            POINT p;
            int gx = split_gap_x();
            int sx = splitter_x();
            GetCursorPos(&p);
            ScreenToClient(hwnd, &p);
            if (gx > 0 && p.x >= gx - S(5) && p.x <= gx + S(5) && p.y > S(86)) {
                SetCursor(LoadCursorW(NULL, IDC_SIZEWE));
                return TRUE;
            }
            if (sx > 0 && p.x >= sx - S(5) && p.x <= sx + S(5) && p.y > S(86)) {
                SetCursor(LoadCursorW(NULL, IDC_SIZEWE));
                return TRUE;
            }
        }
        break;

    case WM_LBUTTONDOWN: {
        POINT p;
        int sx = splitter_x();
        int gx = split_gap_x();
        p.x = (short)LOWORD(lp);
        p.y = (short)HIWORD(lp);
        /* the editor/renderer gutter wins in split view: it sits to the right */
        if (gx > 0 && p.x >= gx - S(5) && p.x <= gx + S(5) && p.y > S(86)) {
            g_splitDrag = 1;
            SetCapture(hwnd);
            return 0;
        }
        if (sx > 0 && p.x >= sx - S(5) && p.x <= sx + S(5) && p.y > S(86)) {
            g_sideDrag = 1;
            SetCapture(hwnd);
            return 0;
        }
        break;
    }

    case WM_LBUTTONDBLCLK: {
        POINT p;
        int sx = splitter_x();
        p.x = (short)LOWORD(lp);
        p.y = (short)HIWORD(lp);
        if (sx > 0 && p.x >= sx - S(5) && p.x <= sx + S(5) && p.y > S(86)) {
            g_sideW = 240;
            layout();
            save_settings();
            return 0;
        }
        break;
    }

    case WM_MOUSEMOVE:
        if (g_splitDrag) {
            RECT rc;
            int W, pad, treeW, editorX, avail, gap, pct, x;
            GetClientRect(hwnd, &rc);
            W = rc.right;
            pad = S(14);
            treeW = 0;
            if (g_sideVisible) {
                treeW = S(g_sideW);
                if (treeW < S(170)) treeW = S(170);
                {
                    int cap = (int)(W * 0.38);
                    if (cap > S(420)) cap = S(420);
                    if (treeW > cap) treeW = cap;
                }
            }
            editorX = g_sideVisible ? (pad + treeW + S(10)) : pad;
            avail = W - pad - editorX;
            gap = S(10);
            x = (short)LOWORD(lp);
            pct = avail > gap ? (x - editorX) * 100 / (avail - gap) : 60;
            if (pct < 30) pct = 30;
            if (pct > 75) pct = 75;
            if (pct != g_splitPct) { g_splitPct = pct; layout(); }
            return 0;
        }
        if (g_sideDrag) {
            int nx = (short)LOWORD(lp) - S(14);
            if (nx < S(170)) nx = S(170);
            if (nx > S(420)) nx = S(420);
            if (nx != g_sideW) { g_sideW = nx; layout(); }
            return 0;
        }
        if (g_dragging) {
            POINT p;
            p.x = (short)LOWORD(lp);
            p.y = (short)HIWORD(lp);
            MapWindowPoints(hwnd, g_tree, &p, 1);
            drag_move(p.x, p.y);
            return 0;
        }
        break;

    case WM_LBUTTONUP:
        if (g_splitDrag) {
            g_splitDrag = 0;
            ReleaseCapture();
            layout();
            save_settings();
            return 0;
        }
        if (g_sideDrag) {
            g_sideDrag = 0;
            ReleaseCapture();
            layout();
            save_settings();
            return 0;
        }
        if (g_dragging) { drag_end(0); return 0; }
        break;

    case WM_CAPTURECHANGED:
        if (g_splitDrag) g_splitDrag = 0;
        if (g_sideDrag) g_sideDrag = 0;
        if (g_dragging) drag_end(1);
        break;

    case WM_KEYDOWN:
        if (g_dragging && wp == VK_ESCAPE) { drag_end(1); return 0; }
        break;

    case WM_GETMINMAXINFO:
        ((MINMAXINFO *)lp)->ptMinTrackSize.x = S(1040);
        ((MINMAXINFO *)lp)->ptMinTrackSize.y = S(600);
        return 0;

    case WM_DRAWITEM:
        if (wp >= IDC_VIEW_EDIT && wp <= IDC_VIEW_RENDER) {
            draw_view_button((const DRAWITEMSTRUCT *)lp);
            return TRUE;
        }
        break;

    case WM_CTLCOLORSTATIC: {
        HDC dc = (HDC)wp;
        HWND who = (HWND)lp;
        SetBkMode(dc, TRANSPARENT);
        if (who == g_pane1 || who == g_pane2) {
            SetTextColor(dc, RGB(90, 96, 104));
            return (LRESULT)g_brushPane;
        }
        if (who == g_path || who == g_status || who == g_tip)
            SetTextColor(dc, RGB(120, 124, 130));
        else
            SetTextColor(dc, RGB(24, 26, 32));
        return (LRESULT)g_brushBg;
    }

    case WM_MN_REFRESH:
        if (!g_filter[0]) rebuild_tree();
        return 0;

    case WM_TIMER:
        if (wp == IDT_SAVE) {
            KillTimer(hwnd, IDT_SAVE);
            if (g_dirty && g_autosave) save_note_direct();
            if (g_dirty2 && g_autosave && g_dual) save_note2();
        } else if (wp == IDT_PREVIEW) {
            KillTimer(hwnd, IDT_PREVIEW);
            if (g_viewMode == 1 || g_viewMode == 3) render_rendered();
            else render_preview();
        } else if (wp == IDT_SEARCH) {
            KillTimer(hwnd, IDT_SEARCH);
            do_search();
        } else if (wp == IDT_WATCH) {
            check_external_change();
        } else if (wp == IDT_EXPORT) {
            wchar_t msg[MAX_PATH_LEN + 64];
            KillTimer(hwnd, IDT_EXPORT);
            if (!g_exportPath[0]) return 0;
            if (!wv_export_pdf(g_wv, g_exportPath)) {
                MessageBoxW(hwnd, L"PDF 导出不可用（需要较新的 WebView2 运行时）。\n"
                                  L"可以先「导出为 HTML」，再用浏览器打印成 PDF。",
                            L"导出为 PDF", MB_OK | MB_ICONINFORMATION);
                set_label(g_status, L"PDF 导出不可用");
            } else {
                _snwprintf(msg, MAX_PATH_LEN + 64, L"正在写入 PDF：%s", g_exportPath);
                set_label(g_status, msg);
            }
        }
        return 0;

    case WM_COMMAND: {
        int id = LOWORD(wp);
        int code = HIWORD(wp);
        if (id == IDC_SEARCH && code == EN_CHANGE) {
            SetTimer(hwnd, IDT_SEARCH, 350, NULL);
            return 0;
        }
        if (id == IDC_EDITOR && code == EN_SETFOCUS) {
            g_activePane = 0;
            if (g_dual) update_header();
            return 0;
        }
        if (id == IDC_EDITOR2 && code == EN_SETFOCUS) {
            g_activePane = 1;
            if (g_dual) update_header();
            return 0;
        }
        if (id == IDC_EDITOR && code == EN_CHANGE) {
            if (g_suppressChange) return 0;
            if (g_curNote[0]) {
                g_dirty = 1;
                g_activePane = 0;
                update_status();
                if (g_autosave) SetTimer(hwnd, IDT_SAVE, 700, NULL);
            }
            SetTimer(hwnd, IDT_PREVIEW, 150, NULL);
            return 0;
        }
        if (id == IDC_EDITOR && code == EN_VSCROLL) {
            sync_editor_to_preview();
            return 0;
        }
        if (id == IDC_EDITOR2 && code == EN_CHANGE) {
            if (g_suppressChange2) return 0;
            if (g_curNote2[0]) {
                g_dirty2 = 1;
                g_activePane = 1;
                update_status();
                if (g_autosave) SetTimer(hwnd, IDT_SAVE, 700, NULL);
            }
            return 0;
        }
        switch (id) {
        case IDC_NEWNOTE: action_new_note(); break;
        case IDC_NEWFOLDER: action_new_folder(); break;
        case IDC_SAVE:
            if (g_dual && g_activePane == 1) save_note2();
            else save_note_direct();
            break;
        case IDC_RENAME: action_rename(); break;
        case IDC_TITLE_COMMIT: title_commit(); break;
        case IDC_DELETE: action_delete(); break;
        case IDC_MODE: cycle_view(); break;
        case IDC_IMG_MENU: show_image_menu(); break;
        case IDC_MORE: show_more_menu(); break;
        case IDC_SIDE_NARROW: g_sideW = 190; layout(); save_settings(); break;
        case IDC_SIDE_WIDE: g_sideW = 320; layout(); save_settings(); break;
        case IDC_SIDE_RESET: g_sideW = 240; layout(); save_settings(); break;
        case IDC_SPLIT_HALF: g_splitPct = 50; layout(); save_settings(); break;
        case IDC_SPLIT_EDIT: g_splitPct = 60; layout(); save_settings(); break;
        case IDC_ZOOM_IN:
            if (g_fontPt < 22) { g_fontPt++; apply_zoom(); save_settings(); }
            break;
        case IDC_ZOOM_OUT:
            if (g_fontPt > 9) { g_fontPt--; apply_zoom(); save_settings(); }
            break;
        case IDC_OPEN: action_open_folder(); break;
        case IDC_OPENFILE: action_open_file(); break;
        case IDC_FMTGRP_MD: format_toggle_group(FMT_GROUP_MD); break;
        case IDC_FMTGRP_TEXT: format_toggle_group(FMT_GROUP_TEXT); break;
        case IDC_FMTGRP_DATA: format_toggle_group(FMT_GROUP_DATA); break;
        case IDC_FMTGRP_WEB: format_toggle_group(FMT_GROUP_WEB); break;
        case IDC_FMTGRP_CODE: format_toggle_group(FMT_GROUP_CODE); break;
        case IDC_FMTGRP_DOC: format_toggle_group(FMT_GROUP_DOC); break;
        case IDC_FMTGRP_ALL:
            fmt_set_all();
            format_apply_mask(g_fmtMask, L"全部文本格式");
            break;
        case IDC_FMTGRP_RESET:
            fmt_set_default();
            format_apply_mask(g_fmtMask, L"仅 Markdown");
            break;
        case IDC_RELOAD_EXTERNAL: reload_external_version(); break;
        case IDC_OVERWRITE_EXTERNAL: overwrite_external_version(); break;
        case IDC_REMOVE_LIST: action_remove_from_list(); break;
        case IDC_RESTORE_HIDDEN: action_restore_hidden(); break;
        case IDC_RESTORE_PLACE: action_restore_place(); break;
        case IDC_PLACE_UP: action_place_move(-1); break;
        case IDC_PLACE_DOWN: action_place_move(1); break;
        case IDC_COLLAPSE_ALL: action_collapse_all(); break;
        case IDC_CLEAR_RECENT: action_clear_recent(); break;
        case IDC_EXPORT_HTML: action_export_html(); break;
        case IDC_EXPORT_PDF: action_export_pdf(); break;
        case IDC_NEW_WINDOW: action_new_window(); break;
        case IDC_FILE_ASSOC: action_toggle_assoc(); break;
        case IDC_MOVE_INTO: {
            wchar_t dest[MAX_PATH_LEN];
            HWND hDest = GetDlgItem(hwnd, IDC_MOVEDEST);
            if (hDest) GetWindowTextW(hDest, dest, MAX_PATH_LEN);
            else dest[0] = 0;
            action_move_selected(dest);
            break;
        }
        case IDC_DUAL_TOGGLE: toggle_dual(!g_dual); break;
        case IDC_DUAL_OPEN: open_in_second(); break;
        case IDC_KEYS: show_keys(); break;
        case IDC_ASSOC_SETTINGS:
            ShellExecuteW(NULL, L"open", L"ms-settings:defaultapps", NULL, NULL, SW_SHOWNORMAL);
            set_label(g_status, L"已打开 Windows 默认应用设置：找到 .md 选择 MarkNote");
            break;
        case IDC_OPEN_PARENT: action_open_parent(); break;
        case IDC_SIDEBAR: toggle_sidebar(); break;
        case IDC_FOCUS: toggle_focus(); break;
        case IDC_QUIT: SendMessageW(hwnd, WM_CLOSE, 0, 0); break;
        case IDC_REFRESH:
            rebuild_tree();
            if (g_curNote[0]) tree_select_rel(g_curNote);
            update_status();
            set_label(g_status, L"目录已刷新");
            break;
        case IDC_UNDELETE: undo_delete(); break;
        case IDC_ABOUT:
        case IDC_MENU_KEYS: show_about(); break;
        case IDC_REVEAL: reveal_in_explorer(); break;
        case IDC_VIEW_EDIT: set_view(0); break;
        case IDC_VIEW_SPLIT: set_view(1); break;
        case IDC_VIEW_PREVIEW: set_view(2); break;
        case IDC_VIEW_RENDER: set_view(3); break;
        case IDC_RENDERED:
        case IDC_RENDER_TOGGLE:
        case IDC_BTN_RENDER: set_view(g_viewMode == 3 ? 0 : 3); break;
        case IDC_BTN_SEARCH: do_search(); break;
        case IDC_FOCUS_SEARCH: SetFocus(g_search); break;
        case IDC_CHK_AUTO:
            if (code == BN_CLICKED) {
                g_autosave = (SendMessageW(g_chkAuto, BM_GETCHECK, 0, 0) == BST_CHECKED);
                update_status();
                ui_bridge_log("autosave=%d", g_autosave);
                if (g_autosave && g_dirty) SetTimer(hwnd, IDT_SAVE, 200, NULL);
            }
            break;
        case IDC_FMT_H1: prefix_line(L"# "); break;
        case IDC_FMT_H2: prefix_line(L"## "); break;
        case IDC_FMT_B: insert_wrap(L"**", L"**"); break;
        case IDC_FMT_I: insert_wrap(L"*", L"*"); break;
        case IDC_FMT_LIST: prefix_line(L"- "); break;
        case IDC_FMT_CODE: insert_wrap(L"`", L"`"); break;
        case IDC_FMT_QUOTE: prefix_line(L"> "); break;
        case IDC_FMT_LINK: insert_wrap(L"[", L"](url)"); break;
        case IDC_INSERT_IMAGE: action_insert_image(); break;
        case IDC_INS_H1: insert_snippet(L"# ", L"一级标题", L""); break;
        case IDC_INS_H2: insert_snippet(L"## ", L"二级标题", L""); break;
        case IDC_INS_H3: insert_snippet(L"### ", L"三级标题", L""); break;
        case IDC_INS_CODE: insert_snippet(L"```c\r\n", L"int main(void) { return 0; }", L"\r\n```"); break;
        case IDC_INS_MERMAID: insert_snippet(L"```mermaid\r\ngraph TD\r\n  A[", L"开始", L"] --> B[结束]\r\n```"); break;
        case IDC_INS_TABLE: insert_snippet(L"| ", L"列 1", L" | 列 2 |\r\n| --- | --- |\r\n| 值 1 | 值 2 |"); break;
        case IDC_INS_TASKS: insert_snippet(L"- [ ] ", L"待办事项", L"\r\n- [ ] 第二项"); break;
        case IDC_INS_LIST: insert_snippet(L"- ", L"列表项", L"\r\n- 第二项"); break;
        case IDC_INS_QUOTE: insert_snippet(L"> ", L"引用内容", L""); break;
        case IDC_INS_LINK: insert_snippet(L"[", L"链接文字", L"](https://)"); break;
        case IDC_INS_HR: insert_snippet(L"", L"---", L""); break;
        case IDC_INS_DATETIME: insert_datetime(); break;
        case IDC_PASTE_IMAGE:
            if (!save_clipboard_image()) set_label(g_status, L"剪贴板里没有图片");
            break;
        default: break;
        }
        return 0;
    }

    case WM_NOTIFY: {
        NMHDR *nh = (NMHDR *)lp;
        if (nh->idFrom == IDC_TREE) {
            if (nh->code == TVN_SELCHANGEDW) {
                NMTREEVIEWW *tv = (NMTREEVIEWW *)lp;
                TNode *n = node_of(tv->itemNew.hItem);
                if (!n) return 0;
                if (n->isDir) {
                    _snwprintf(g_curFolder, MAX_REL, L"%s", n->rel);
                    if (!g_curNote[0]) set_label(g_status, L"已选中文件夹，Ctrl+N 在此新建笔记");
                } else {
                    wchar_t parent[MAX_REL];
                    rel_parent(n->rel, parent, MAX_REL);
                    _snwprintf(g_curFolder, MAX_REL, L"%s", parent);
                    load_note(n->rel, 0);
                }
            } else if (nh->code == TVN_ITEMEXPANDEDW) {
                NMTREEVIEWW *tv = (NMTREEVIEWW *)lp;
                TNode *n = node_of(tv->itemNew.hItem);
                if (n && n->isDir && n->rel[0] && !n->isRecent && !g_buildingTree) {
                    wchar_t full[MAX_PATH_LEN];
                    rel_to_full(n->rel, full, MAX_PATH_LEN);
                    collapsed_set(full, tv->action == TVE_COLLAPSE);
                    expanded_set(full, tv->action == TVE_EXPAND);
                    if (tv->action == TVE_EXPAND) g_noAutoExpand = 0;
                    save_settings();   /* survive a crash, not just a clean exit */
                }
            } else if (nh->code == TVN_ENDLABELEDITW) {
                NMTVDISPINFO *di = (NMTVDISPINFO *)lp;
                if (di->item.pszText) rename_apply(di->item.hItem, di->item.pszText);
                di->item.pszText = NULL;
            } else if (nh->code == TVN_KEYDOWN) {
                NMTVKEYDOWN *kd = (NMTVKEYDOWN *)lp;
                if (kd->wVKey == VK_DELETE) action_delete();
                else if (kd->wVKey == VK_F2) action_rename();
            } else if (nh->code == TVN_BEGINDRAGW) {
                drag_begin((NMTREEVIEWW *)lp);
            }
        }
        return 0;
    }

    case WM_CONTEXTMENU: {
        POINT pt;
        if ((HWND)wp == g_tree) {
            TVHITTESTINFO ht;
            HMENU pm = CreatePopupMenu();
            GetCursorPos(&pt);
            ht.pt = pt;
            ScreenToClient(g_tree, &ht.pt);
            SendMessageW(g_tree, TVM_HITTEST, 0, (LPARAM)&ht);
            if (ht.hItem) {
                TNode *hit = node_of(ht.hItem);
                SendMessageW(g_tree, TVM_SELECTITEM, TVGN_CARET, (LPARAM)ht.hItem);
                if (hit) _snwprintf(g_curFolder, MAX_REL, L"%s", hit->isDir ? hit->rel : g_curFolder);
            }
            AppendMenuW(pm, MF_STRING, IDC_OPEN, L"打开目录加入工作区…");
            AppendMenuW(pm, MF_STRING, IDC_OPENFILE, L"打开 Markdown 文件…");
            AppendMenuW(pm, MF_SEPARATOR, 0, NULL);
            AppendMenuW(pm, MF_STRING, IDC_NEWNOTE, L"新建笔记");
            AppendMenuW(pm, MF_STRING, IDC_NEWFOLDER, L"新建子文件夹");
            AppendMenuW(pm, MF_SEPARATOR, 0, NULL);
            AppendMenuW(pm, MF_STRING, IDC_RENAME, L"重命名");
            AppendMenuW(pm, MF_STRING, IDC_DELETE, L"删除（移到 .trash）");
            {
                TNode *selNode = node_of((HTREEITEM)SendMessageW(g_tree, TVM_GETNEXTITEM, TVGN_CARET, 0));
                if (selNode && !selNode->isDir && !selNode->isRecent && !selNode->isRoot)
                    AppendMenuW(pm, MF_STRING, IDC_DUAL_OPEN, L"在副栏打开\tCtrl+\\");
                if (selNode && selNode->isRoot)
                    AppendMenuW(pm, MF_STRING, IDC_REMOVE_LIST, L"从列表移除此位置");
                else
                    AppendMenuW(pm, MF_STRING, IDC_REMOVE_LIST, L"从列表移除");
                if (selNode && !selNode->isRoot)
                    AppendMenuW(pm, MF_STRING, IDC_OPEN_PARENT, L"把所在文件夹加入工作区");
            }
            AppendMenuW(pm, MF_STRING, IDC_RESTORE_PLACE, L"恢复上次移除的位置");
            if (!g_haveLastRemoved) EnableMenuItem(pm, IDC_RESTORE_PLACE, MF_BYCOMMAND | MF_GRAYED);
            AppendMenuW(pm, MF_STRING, IDC_RESTORE_HIDDEN, L"恢复从列表移除的项");
            if (!g_hiddenN) EnableMenuItem(pm, IDC_RESTORE_HIDDEN, MF_BYCOMMAND | MF_GRAYED);
            AppendMenuW(pm, MF_STRING, IDC_UNDELETE, L"撤销删除");
            if (!g_canUndo) EnableMenuItem(pm, IDC_UNDELETE, MF_BYCOMMAND | MF_GRAYED);
            AppendMenuW(pm, MF_SEPARATOR, 0, NULL);
            AppendMenuW(pm, MF_STRING, IDC_COLLAPSE_ALL, L"折叠 / 展开全部位置\tCtrl+Shift+B");
            AppendMenuW(pm, MF_STRING, IDC_CLEAR_RECENT, L"清空「最近打开」");
            {
                TNode *rn = node_of((HTREEITEM)SendMessageW(g_tree, TVM_GETNEXTITEM, TVGN_CARET, 0));
                int ri = (rn && rn->isRoot) ? root_index_of(rn->rel) : -1;
                if (rn && rn->isRoot && !rn->isRecent) {
                    AppendMenuW(pm, MF_STRING, IDC_PLACE_UP, L"位置上移\tCtrl+Alt+↑");
                    AppendMenuW(pm, MF_STRING, IDC_PLACE_DOWN, L"位置下移\tCtrl+Alt+↓");
                    if (ri <= 0) EnableMenuItem(pm, IDC_PLACE_UP, MF_BYCOMMAND | MF_GRAYED);
                    if (ri < 0 || ri >= g_rootN - 1)
                        EnableMenuItem(pm, IDC_PLACE_DOWN, MF_BYCOMMAND | MF_GRAYED);
                }
            }
            AppendMenuW(pm, MF_SEPARATOR, 0, NULL);
            AppendMenuW(pm, MF_STRING, IDC_REVEAL, L"在资源管理器中显示");
            SetForegroundWindow(hwnd);
            TrackPopupMenu(pm, TPM_RIGHTBUTTON | TPM_LEFTALIGN | TPM_TOPALIGN,
                           pt.x, pt.y, 0, hwnd, NULL);
            DestroyMenu(pm);
            PostMessageW(hwnd, WM_NULL, 0, 0);
            return 0;
        }
        break;
    }

    case WM_DROPFILES: {
        HDROP drop = (HDROP)wp;
        UINT n = DragQueryFileW(drop, 0xFFFFFFFF, NULL, 0), i;
        for (i = 0; i < n && i < 16; i++) {
            wchar_t p[MAX_PATH_LEN];
            if (DragQueryFileW(drop, i, p, MAX_PATH_LEN)) open_path(p);
        }
        DragFinish(drop);
        SetForegroundWindow(hwnd);
        return 0;
    }

    case WM_COPYDATA: {
        COPYDATASTRUCT *cd = (COPYDATASTRUCT *)lp;
        if (cd && cd->dwData == 0x4D4E5231 && cd->lpData && cd->cbData >= sizeof(wchar_t)) {
            ShowWindow(hwnd, SW_RESTORE);
            SetForegroundWindow(hwnd);
            switch_root((const wchar_t *)cd->lpData);
            return TRUE;
        }
        return FALSE;
    }
    case WV_WM_EXPORT_DONE: {
        wchar_t msg[MAX_PATH_LEN + 80];
        if (wp) {
            _snwprintf(msg, MAX_PATH_LEN + 80, L"已导出 PDF：%s", g_exportPath);
            set_label(g_status, msg);
            ui_bridge_log("export pdf ok -> %ls", g_exportPath);
            g_exportPath[0] = 0;
        } else {
            _snwprintf(msg, MAX_PATH_LEN + 80, L"PDF 导出失败（0x%08lX）", (unsigned long)lp);
            set_label(g_status, msg);
        }
        return 0;
    }

    case WM_CLOSE:
        /* a title typed but not yet Entered must become the file name before
           the window disappears */
        if (g_title && IsWindow(g_title)) title_commit();
        if (g_dirty && g_curNote[0] && !save_note_direct()) {
            if (MessageBoxW(hwnd, L"当前笔记保存失败或存在磁盘冲突。\n"
                                  L"现在退出会丢失编辑器里尚未保存的内容。仍要退出吗？",
                            L"MarkNote", MB_YESNO | MB_ICONWARNING) != IDYES)
                return 0;
            g_dirty = 0;
        }
        if (g_dirty2 && g_curNote2[0] && !save_note2()) {
            if (MessageBoxW(hwnd, L"副栏笔记保存失败。\n"
                                  L"现在退出会丢失副栏里尚未保存的内容。仍要退出吗？",
                            L"MarkNote", MB_YESNO | MB_ICONWARNING) != IDYES)
                return 0;
            g_dirty2 = 0;
        }
        save_settings();
        ui_bridge_stop();
        DestroyWindow(hwnd);
        return 0;

    case WM_DESTROY:
        if (g_wv) { wv_destroy(g_wv); g_wv = NULL; }
        md_shutdown();
        PostQuitMessage(0);
        return 0;
    }
    return DefWindowProcW(hwnd, msg, wp, lp);
}

/* --------------------------------------------------------------------- main */

static void parse_args(void)
{
    int argc = 0, i;
    LPWSTR *argv = CommandLineToArgvW(GetCommandLineW(), &argc);
    if (!argv) return;
    for (i = 1; i < argc; i++) {
        if (!wcsncmp(argv[i], L"--root=", 7)) {
            if (g_argRootN < 8)
                _snwprintf(g_argRoots[g_argRootN++], MAX_PATH_LEN, L"%s", argv[i] + 7);
            _snwprintf(g_root, MAX_PATH_LEN, L"%s", argv[i] + 7);
            g_rootFromArgs = 1;
        } else if (!wcsncmp(argv[i], L"--file=", 7)) {
            _snwprintf(g_openOnStart, MAX_PATH_LEN, L"%s", argv[i] + 7);
        } else if (!_wcsicmp(argv[i], L"--new-instance")) {
            g_newInstance = 1;
        } else if (!wcsncmp(argv[i], L"--ui-port=", 10)) {
            g_uiPort = _wtoi(argv[i] + 10);
        } else if (argv[i][0] != L'-') {
            /* MarkNote.exe D:\notes\todo.md  or  MarkNote.exe D:\notes */
            _snwprintf(g_openOnStart, MAX_PATH_LEN, L"%s", argv[i]);
        }
    }
    LocalFree(argv);
}

int WINAPI wWinMain(HINSTANCE hInst, HINSTANCE hPrev, PWSTR cmdLine, int show)
{
    WNDCLASSEXW wc;
    MSG msg;
    INITCOMMONCONTROLSEX icc;
    int winW, winH, i;
    wchar_t ini[MAX_PATH_LEN];
    HDC screen;

    (void)hPrev; (void)cmdLine;

    SetProcessDPIAware();
    screen = GetDC(NULL);
    g_dpi = GetDeviceCaps(screen, LOGPIXELSX);
    ReleaseDC(NULL, screen);

    parse_args();

    /* one window per desktop: two instances editing the same vault would
       overwrite each other. A second launch activates the first one and,
       when it was given --root, asks it to switch vault. */
    g_instance = CreateMutexW(NULL, FALSE, L"Local\\MarkNote.SingleInstance.v1");
    if (g_newInstance) {
        /* another window on purpose: take the next free slot, with its own
           mutex and its own state<N>.ini so the two windows never fight */
        int slot;
        CloseHandle(g_instance);
        g_instance = NULL;
        for (slot = 2; slot <= 8; slot++) {
            wchar_t name[64];
            HANDLE m;
            _snwprintf(name, 64, L"Local\\MarkNote.SingleInstance.v%d", slot);
            m = CreateMutexW(NULL, FALSE, name);
            if (m && GetLastError() != ERROR_ALREADY_EXISTS) {
                g_slot = slot;
                g_instance = m;
                break;
            }
            if (m) CloseHandle(m);
        }
        if (g_slot <= 1) g_slot = 2;
    } else if (g_instance && GetLastError() == ERROR_ALREADY_EXISTS) {
        /* a previous copy may still be tearing down: wait for its window for
           up to 2s, then take over instead of exiting silently with no UI */
        int k;
        if (signal_existing_instance()) return 0;
        for (k = 0; k < 20; k++) {
            Sleep(100);
            if (signal_existing_instance()) return 0;
        }
        CloseHandle(g_instance);
        g_instance = CreateMutexW(NULL, FALSE, L"Local\\MarkNote.SingleInstance.v1");
    }
    if (!g_root[0]) {
        wchar_t docs[MAX_PATH_LEN], tmp[MAX_PATH_LEN];
        docs[0] = 0;
        SHGetFolderPathW(NULL, CSIDL_PERSONAL, NULL, 0, docs);
        if (!docs[0]) {
            GetEnvironmentVariableW(L"USERPROFILE", docs, MAX_PATH_LEN);
            wjoin(tmp, MAX_PATH_LEN, docs, L"Documents");
            _snwprintf(docs, MAX_PATH_LEN, L"%s", tmp);
        }
        wjoin(g_root, MAX_PATH_LEN, docs, L"MarkNote");
    }
    load_settings();
    if (g_argRootN) {
        /* explicit --root replaces the remembered workspace */
        g_rootN = 0;
        g_root[0] = 0;
        for (i = 0; i < g_argRootN; i++) {
            int isFile = path_exists(g_argRoots[i]) && !path_isdir(g_argRoots[i]);
            place_add(g_argRoots[i], isFile);
        }
        if (!g_openOnStart[0]) {
            /* A saved note may still be valid when the same --root is opened
               again; only drop it when it is outside every new root. A
               single-file root opens that file instead. */
            if (g_rootN == 1 && g_roots[0].isFile)
                _snwprintf(g_openOnStart, MAX_PATH_LEN, L"%s", g_roots[0].path);
            else if (g_curNote[0] && !path_in_roots(g_curNote)) {
                g_curNote[0] = 0;
                g_curNote2[0] = 0;
                g_dirty = 0;
            }
        }
    }
    if (!g_rootN) {
        ensure_dir(g_root);
        place_add(g_root, 0);
    }

    icc.dwSize = sizeof(icc);
    icc.dwICC = ICC_TREEVIEW_CLASSES | ICC_STANDARD_CLASSES | ICC_WIN95_CLASSES;
    InitCommonControlsEx(&icc);

    g_fontTitle = make_font(15, FW_SEMIBOLD, L"Segoe UI");
    g_fontUI = make_font(9, FW_NORMAL, L"Segoe UI");
    g_fontSmall = make_font(8, FW_NORMAL, L"Segoe UI");
    g_fontBtn = make_font(9, FW_NORMAL, L"Segoe UI");
    g_fontMono = make_font(11, FW_NORMAL, L"Consolas");

    ZeroMemory(&wc, sizeof(wc));
    wc.cbSize = sizeof(wc);
    wc.lpfnWndProc = WndProc;
    wc.hInstance = hInst;
    wc.hCursor = LoadCursor(NULL, IDC_ARROW);
    wc.hbrBackground = (HBRUSH)GetStockObject(WHITE_BRUSH);
    wc.lpszClassName = CLS_NAME;
    wc.style = CS_DBLCLKS;   /* splitter double-click resets the sidebar */
    RegisterClassExW(&wc);

    winW = S(1280);
    winH = S(820);
    settings_path(ini, MAX_PATH_LEN);
    {
        int w = GetPrivateProfileIntW(L"app", L"w", winW, ini);
        int h = GetPrivateProfileIntW(L"app", L"h", winH, ini);
        if (w > S(800) && h > S(500)) { winW = w; winH = h; }
    }

    g_main = CreateWindowExW(0, CLS_NAME, APP_NAME,
                             WS_OVERLAPPEDWINDOW | WS_CLIPCHILDREN,
                             CW_USEDEFAULT, CW_USEDEFAULT, winW, winH,
                             NULL, NULL, hInst, NULL);
    if (!g_main) return 1;

    g_menu = build_menu();
    SetMenu(g_main, g_menu);

    /* accelerators: keep Ctrl+N / F9 etc. working while the editor has focus */
    {
        ACCEL acc[23];
        acc[0].fVirt = FCONTROL | FVIRTKEY; acc[0].key = 'N'; acc[0].cmd = IDC_NEWNOTE;
        acc[1].fVirt = FCONTROL | FSHIFT | FVIRTKEY; acc[1].key = 'N'; acc[1].cmd = IDC_NEWFOLDER;
        acc[2].fVirt = FCONTROL | FVIRTKEY; acc[2].key = 'S'; acc[2].cmd = IDC_SAVE;
        acc[3].fVirt = FCONTROL | FVIRTKEY; acc[3].key = 'F'; acc[3].cmd = IDC_FOCUS_SEARCH;
        acc[4].fVirt = FVIRTKEY; acc[4].key = VK_F9; acc[4].cmd = IDC_MODE;
        acc[5].fVirt = FVIRTKEY; acc[5].key = VK_F2; acc[5].cmd = IDC_RENAME;
        acc[6].fVirt = FCONTROL | FVIRTKEY; acc[6].key = 'O'; acc[6].cmd = IDC_OPEN;
        acc[7].fVirt = FCONTROL | FVIRTKEY; acc[7].key = 'B'; acc[7].cmd = IDC_SIDEBAR;
        acc[8].fVirt = FVIRTKEY; acc[8].key = VK_F11; acc[8].cmd = IDC_FOCUS;
        acc[9].fVirt = FCONTROL | FALT | FVIRTKEY; acc[9].key = 'Z'; acc[9].cmd = IDC_UNDELETE;
        acc[10].fVirt = FVIRTKEY; acc[10].key = VK_F5; acc[10].cmd = IDC_REFRESH;
        acc[11].fVirt = FCONTROL | FVIRTKEY; acc[11].key = 'E'; acc[11].cmd = IDC_RENDER_TOGGLE;
        acc[12].fVirt = FCONTROL | FSHIFT | FVIRTKEY; acc[12].key = 'V'; acc[12].cmd = IDC_PASTE_IMAGE;
        acc[13].fVirt = FCONTROL | FSHIFT | FVIRTKEY; acc[13].key = 'O'; acc[13].cmd = IDC_OPENFILE;
        acc[14].fVirt = FCONTROL | FSHIFT | FVIRTKEY; acc[14].key = VK_DELETE; acc[14].cmd = IDC_REMOVE_LIST;
        acc[15].fVirt = FCONTROL | FALT | FVIRTKEY; acc[15].key = VK_UP; acc[15].cmd = IDC_PLACE_UP;
        acc[16].fVirt = FCONTROL | FALT | FVIRTKEY; acc[16].key = VK_DOWN; acc[16].cmd = IDC_PLACE_DOWN;
        acc[17].fVirt = FCONTROL | FSHIFT | FVIRTKEY; acc[17].key = 'B'; acc[17].cmd = IDC_COLLAPSE_ALL;
        acc[18].fVirt = FCONTROL | FVIRTKEY; acc[18].key = VK_OEM_5; acc[18].cmd = IDC_DUAL_TOGGLE;
        acc[19].fVirt = FVIRTKEY; acc[19].key = VK_F1; acc[19].cmd = IDC_KEYS;
        acc[20].fVirt = FCONTROL | FVIRTKEY; acc[20].key = VK_OEM_PLUS; acc[20].cmd = IDC_ZOOM_IN;
        acc[21].fVirt = FCONTROL | FVIRTKEY; acc[21].key = VK_OEM_MINUS; acc[21].cmd = IDC_ZOOM_OUT;
        acc[22].fVirt = FCONTROL | FVIRTKEY; acc[22].key = '0'; acc[22].cmd = IDC_SIDE_RESET;
        g_accel = CreateAcceleratorTableW(acc, 23);
    }

    slog("stage: before ShowWindow");
    ShowWindow(g_main, show);
    UpdateWindow(g_main);
    slog("stage: after ShowWindow");

    /* Rendered view (WebView2). Best effort: if the runtime or the web assets
       are missing, the editor and the native preview keep working unchanged. */
    {
        wchar_t exe[MAX_PATH_LEN], webDir[MAX_PATH_LEN], dataDir[MAX_PATH_LEN], t2[MAX_PATH_LEN];
        wchar_t *slash;
        GetModuleFileNameW(NULL, exe, MAX_PATH_LEN);
        slash = wcsrchr(exe, L'\\');
        if (slash) *slash = 0;
        wjoin(webDir, MAX_PATH_LEN, exe, L"web");
        GetEnvironmentVariableW(L"LOCALAPPDATA", dataDir, MAX_PATH_LEN);
        if (dataDir[0]) {
            wjoin(t2, MAX_PATH_LEN, dataDir, L"MarkNote");
            wjoin(dataDir, MAX_PATH_LEN, t2, L"WebView2");
            ensure_dir(t2);
            ensure_dir(dataDir);
        } else {
            wjoin(dataDir, MAX_PATH_LEN, exe, L"WebView2Data");
            ensure_dir(dataDir);
        }
        slog("stage: before CoInitializeEx");
        CoInitializeEx(NULL, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE);
        slog("stage: after CoInitializeEx");
        /* escape hatch for support: MARKNOTE_DISABLE_WEBVIEW=1 keeps everything
           else working on machines where the runtime misbehaves */
        slog("stage: before wv_create");
        if (GetEnvironmentVariableW(L"MARKNOTE_DISABLE_WEBVIEW", NULL, 0) == 0)
            g_wv = wv_create(g_rendered, webDir, dataDir);
        slog(g_wv ? "stage: wv ready" : "stage: wv unavailable");
        ui_bridge_log(g_wv ? "webview=ready" : "webview=unavailable");
        SendMessageW(g_main, WM_SIZE, 0, 0);
    }

    if (g_uiPort <= 0) g_uiPort = 8086;
    ui_bridge_start(g_main, g_uiPort, NULL);
    g_uiPort = ui_bridge_port();
    update_caption();
    SetTimer(g_main, IDT_WATCH, 1500, NULL);
    ui_bridge_set_title("MarkNote");
    ui_bridge_log("MarkNote started, vault=%ls", g_root);
    while (GetMessageW(&msg, NULL, 0, 0) > 0) {
        if (!TranslateAcceleratorW(g_main, g_accel, &msg)) {
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
        }
    }
    return (int)msg.wParam;
}
