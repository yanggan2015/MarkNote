// rendertest.cpp - offline check of the Markdown render layer (md.c)
//   rendertest.exe <input.md> <out.png> [width] [height]
// Creates a hidden RichEdit, renders, asserts plain text / char formats,
// then rasterizes the control with EM_FORMATRANGE into a PNG.
#include <windows.h>
#include <richedit.h>
#include <gdiplus.h>
#include <stdio.h>
#include <stdlib.h>
#include <string>
#include <vector>

using namespace Gdiplus;

extern "C" {
void md_init(void);
void md_render(HWND rich, const wchar_t *src);
const wchar_t *md_class_name(void);
}

static int fails = 0;
static void ck(bool ok, const char *what)
{
    printf("[%s] %s\n", ok ? "PASS" : "FAIL", what);
    if (!ok) fails++;
}

static std::wstring read_utf8(const wchar_t *path)
{
    HANDLE h = CreateFileW(path, GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING, 0, NULL);
    if (h == INVALID_HANDLE_VALUE) return L"";
    DWORD size = GetFileSize(h, NULL), rd = 0;
    std::vector<char> buf(size + 1);
    ReadFile(h, buf.data(), size, &rd, NULL);
    CloseHandle(h);
    buf[rd] = 0;
    int skip = (size >= 3 && (unsigned char)buf[0] == 0xEF) ? 3 : 0;
    int n = MultiByteToWideChar(CP_UTF8, 0, buf.data() + skip, (int)rd - skip, NULL, 0);
    std::wstring w(n, 0);
    MultiByteToWideChar(CP_UTF8, 0, buf.data() + skip, (int)rd - skip, &w[0], n);
    return w;
}

static int GetEncoderClsid(const WCHAR *format, CLSID *pClsid)
{
    UINT num = 0, size = 0;
    GetImageEncodersSize(&num, &size);
    if (!size) return -1;
    ImageCodecInfo *info = (ImageCodecInfo *)malloc(size);
    GetImageEncoders(num, size, info);
    for (UINT i = 0; i < num; i++)
        if (!wcscmp(info[i].MimeType, format)) { *pClsid = info[i].Clsid; free(info); return (int)i; }
    free(info);
    return -1;
}

static int cp_of(const std::wstring &s, size_t pos)
{
    int extra = 0;
    for (size_t i = 0; i < pos && i < s.size(); i++) if (s[i] == L'\n') extra++;
    return (int)pos - extra;
}

static CHARFORMAT2W fmt_at(HWND h, int pos)
{
    CHARFORMAT2W cf;
    ZeroMemory(&cf, sizeof(cf));
    cf.cbSize = sizeof(cf);
    SendMessageW(h, EM_SETSEL, pos, pos + 1);
    SendMessageW(h, EM_GETCHARFORMAT, SCF_SELECTION, (LPARAM)&cf);
    return cf;
}

int wmain(int argc, wchar_t **argv)
{
    if (argc < 3) { wprintf(L"usage: rendertest.exe in.md out.png [w] [h]\n"); return 2; }
    int W = argc > 3 ? _wtoi(argv[3]) : 860;
    int H = argc > 4 ? _wtoi(argv[4]) : 1180;

    md_init();
    HWND h = CreateWindowExW(0, md_class_name(), L"", WS_POPUP | ES_MULTILINE,
                             0, 0, W, H, NULL, NULL, GetModuleHandleW(NULL), NULL);
    if (!h) { printf("richedit create failed\n"); return 3; }
    SendMessageW(h, EM_SETBKGNDCOLOR, 0, (LPARAM)RGB(255, 255, 255));

    std::wstring src = read_utf8(argv[1]);
    if (src.empty()) { printf("input empty / unreadable\n"); return 4; }

    // LF -> CRLF, same as the app does when loading
    std::wstring crlf;
    for (size_t i = 0; i < src.size(); i++) {
        if (src[i] == L'\n') crlf += L"\r\n";
        else if (src[i] != L'\r') crlf += src[i];
    }
    md_render(h, crlf.c_str());

    int len = GetWindowTextLengthW(h);
    std::vector<wchar_t> txt(len + 2);
    GetWindowTextW(h, txt.data(), len + 1);
    std::wstring out(txt.data(), len);

    ck(len > 0, "rendered text is not empty");
    ck(out.find(L"**") == std::wstring::npos, "bold markers stripped from display text");
    ck(out.find(L"```") == std::wstring::npos, "code fence stripped");
    ck(out.find(L"MarkNote") != std::wstring::npos, "body text preserved");

    // heading run: first non-empty char
    int hpos = cp_of(out, out.find(L"第") == std::wstring::npos ? 0 : out.find(L"第"));
    CHARFORMAT2W hf = fmt_at(h, hpos);
    ck(hf.yHeight >= 20 * 24 - 2, "H1 rendered at ~24pt");
    ck((hf.dwEffects & CFE_BOLD) != 0, "H1 is bold");

    int bpos = cp_of(out, out.find(L"MarkNote"));
    CHARFORMAT2W bf = fmt_at(h, bpos);
    ck((bf.dwEffects & CFE_BOLD) != 0, "**bold** keeps bold effect");
    printf("      bold debug: pos=%d y=%ld eff=0x%lx face=%ls\n", bpos, (long)bf.yHeight, (unsigned long)bf.dwEffects, bf.szFaceName);

    int cpos = cp_of(out, out.find(L"int main"));
    printf("      ctx: %ls\n", out.substr(cpos > 20 ? cpos - 20 : 0, 60).c_str());
    for (int dbg = cpos - 2; dbg < cpos + 4; dbg++) { CHARFORMAT2W x = fmt_at(h, dbg); printf("      pos %d = %lc face=%ls y=%ld eff=%lx\n", dbg, out[dbg], x.szFaceName, (long)x.yHeight, (unsigned long)x.dwEffects); }
    if (cpos > 0) {
        CHARFORMAT2W cf = fmt_at(h, cpos);
        ck(!wcscmp(cf.szFaceName, L"Consolas"), "code block uses Consolas");
        printf("      code debug: pos=%d y=%ld face=%ls back=%06lx\n", cpos, (long)cf.yHeight, cf.szFaceName, (unsigned long)cf.crBackColor);
        ck(cf.crBackColor != RGB(255, 255, 255), "code block has a background tint");
    }

    int qpos = cp_of(out, out.find(L"选择原生"));
    if (qpos > 0) {
        CHARFORMAT2W qf = fmt_at(h, qpos);
        ck((qf.dwEffects & CFE_ITALIC) != 0, "blockquote is italic");
        ck(qf.crTextColor == RGB(95, 99, 104), "blockquote uses muted color");
    }

    // rasterize
    HDC screen = GetDC(NULL);
    HDC mem = CreateCompatibleDC(screen);
    BITMAPINFO bi;
    ZeroMemory(&bi, sizeof(bi));
    bi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    bi.bmiHeader.biWidth = W;
    bi.bmiHeader.biHeight = -H;
    bi.bmiHeader.biPlanes = 1;
    bi.bmiHeader.biBitCount = 32;
    void *bits = NULL;
    HBITMAP bmp = CreateDIBSection(screen, &bi, DIB_RGB_COLORS, &bits, NULL, 0);
    HGDIOBJ old = SelectObject(mem, bmp);
    RECT rc = {0, 0, W * 15, H * 15};  /* EM_FORMATRANGE rect is in twips */
    HBRUSH white = CreateSolidBrush(RGB(255, 255, 255));
    FillRect(mem, &rc, white);
    DeleteObject(white);
    FORMATRANGE fr;
    ZeroMemory(&fr, sizeof(fr));
    fr.hdc = mem;
    fr.hdcTarget = mem;
    fr.rc = rc;
    fr.rcPage = rc;
    fr.chrg.cpMin = 0;
    fr.chrg.cpMax = -1;
    LRESULT fitted = SendMessageW(h, EM_FORMATRANGE, TRUE, (LPARAM)&fr);
    SendMessageW(h, EM_FORMATRANGE, FALSE, 0);
    printf("formatrange fitted=%ld of %d chars\n", (long)fitted, len);
    if (fitted < len) { BOOL pw = PrintWindow(h, mem, 2); printf("fallback printwindow=%d\n", pw); }
    SelectObject(mem, old);

    GdiplusStartupInput gsi;
    ULONG_PTR token = 0;
    GdiplusStartup(&token, &gsi, NULL);
    {
        Bitmap gb(bmp, NULL);
        CLSID clsid;
        if (GetEncoderClsid(L"image/png", &clsid) >= 0) gb.Save(argv[2], &clsid, NULL);
    }
    GdiplusShutdown(token);
    DeleteObject(bmp);
    DeleteDC(mem);
    ReleaseDC(NULL, screen);

    printf("%s: %d checks failed\n", fails ? "RESULT FAIL" : "RESULT OK", fails);
    return fails ? 1 : 0;
}
