// shot.cpp - capture a window into a PNG without needing a visible desktop
// usage: shot.exe <output.png>
#include <windows.h>
#include <gdiplus.h>
#include <stdio.h>
#include <string>

#pragma comment(lib, "gdiplus.lib")

using namespace Gdiplus;

static int GetEncoderClsid(const WCHAR *format, CLSID *pClsid)
{
    UINT num = 0, size = 0;
    GetImageEncodersSize(&num, &size);
    if (size == 0) return -1;
    ImageCodecInfo *info = (ImageCodecInfo *)malloc(size);
    if (!info) return -1;
    GetImageEncoders(num, size, info);
    for (UINT i = 0; i < num; i++) {
        if (wcscmp(info[i].MimeType, format) == 0) { *pClsid = info[i].Clsid; free(info); return (int)i; }
    }
    free(info);
    return -1;
}

int wmain(int argc, wchar_t **argv)
{
    if (argc < 2) { wprintf(L"usage: shot.exe out.png\n"); return 1; }
    HWND h = FindWindowW(L"MarkNoteWnd", NULL);
    if (!h) { wprintf(L"window not found\n"); return 2; }

    RECT r;
    GetWindowRect(h, &r);
    int w = r.right - r.left, ht = r.bottom - r.top;

    HDC screen = GetDC(NULL);
    HDC mem = CreateCompatibleDC(screen);
    BITMAPINFO bi;
    ZeroMemory(&bi, sizeof(bi));
    bi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    bi.bmiHeader.biWidth = w;
    bi.bmiHeader.biHeight = -ht;
    bi.bmiHeader.biPlanes = 1;
    bi.bmiHeader.biBitCount = 32;
    bi.bmiHeader.biCompression = BI_RGB;
    void *bits = NULL;
    HBITMAP hbmp = CreateDIBSection(screen, &bi, DIB_RGB_COLORS, &bits, NULL, 0);
    HGDIOBJ old = SelectObject(mem, hbmp);
    PatBlt(mem, 0, 0, w, ht, WHITENESS);
    BOOL ok = PrintWindow(h, mem, 2 /*PW_RENDERFULLCONTENT*/);
    SelectObject(mem, old);
    ReleaseDC(NULL, screen);

    GdiplusStartupInput gsi;
    ULONG_PTR token = 0;
    GdiplusStartup(&token, &gsi, NULL);
    {
        Bitmap bmp(hbmp, NULL);
        CLSID clsid;
        if (GetEncoderClsid(L"image/png", &clsid) >= 0)
            bmp.Save(argv[1], &clsid, NULL);
    }
    GdiplusShutdown(token);
    DeleteObject(hbmp);
    DeleteDC(mem);
    wprintf(L"printwindow=%d size=%dx%d saved=%s\n", ok, w, ht, argv[1]);
    return 0;
}
