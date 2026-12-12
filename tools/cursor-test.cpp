// cl /W4 /WX /EHsc /MT tools\cursor-test.cpp user32.lib gdi32.lib
#include <windows.h>
#include <stdio.h>
#include <stdlib.h>
#include "../viogpu3d/cursor.h"

#define CHECK(expr) do { if (!(expr)) { fprintf(stderr, "line %d: %s\n", __LINE__, #expr); exit(1); } } while (0)

struct Shape
{
    struct { UINT Monochrome, Color, MaskedColor; } Flags;
    UINT Width, Height, Pitch;
    const void *pPixels;
};

static void Commands()
{
    CursorBinding cursor;
    UINT calls = 0;
    auto submit = [&](UINT id, bool changed, bool update, bool accepted)
    {
        UINT before = calls;
        CHECK(cursor.Present(id, changed, [&](bool bind, UINT resource)
        {
            ++calls;
            CHECK(bind == update && resource == id);
            return accepted;
        }) == accepted);
        CHECK(calls == before + 1);
    };
    auto hidden = [&]()
    {
        CHECK(cursor.Present(0, true, [](bool, UINT) { return false; }));
    };
    hidden();
    submit(7, false, true, false); // full queue
    submit(7, false, true, true);
    for (UINT i = 0; i < 10000; ++i)
        submit(7, false, false, true);
    submit(7, true, true, true); // changed shape, same resource
    submit(0, false, true, false);
    submit(0, false, true, true);
    hidden();
    submit(7, false, true, true);
    cursor.Reset();
    submit(8, false, true, true);
    puts("PASS bind, motion, replacement, hide, retry, show and reset");
}

static void Shapes()
{
    ULONG dst[64 * 64];
    // Two 9-pixel rows, separate AND/XOR planes with padding.
    BYTE masks[] = {0x30,0x80,0,0, 0xFF,0,0,0, 0x50,0,0,0, 0,0x80,0,0};
    Shape s = {{1,0,0},9,2,4,masks};
    CHECK(ConvertCursor<64>(dst, &s));
    CHECK(dst[0] == 0xff000000 && dst[1] == 0xffffffff);
    CHECK(dst[2] == 0xff000000 && dst[3] == 0xffffffff); // outlined inversion
    CHECK(dst[8] == 0 && dst[64] == 0 && dst[72] == 0xffffffff);
    s.Pitch = 1;
    CHECK(!ConvertCursor<64>(dst, &s));
    s.Width = 65;
    CHECK(!ConvertCursor<64>(dst, &s));
    s = {{0,1,0},1,1,4,nullptr};
    CHECK(!ConvertCursor<64>(dst, &s));
    ULONG color = 0x80112233;
    s.pPixels = &color;
    CHECK(ConvertCursor<64>(dst, &s));
    CHECK(dst[0] == color);
    for (UINT i = 1; i < 4096; ++i)
        CHECK(dst[i] == 0);
    ULONG masked[] = {0x00123456,0xff000000,0xff000000,0xffffffff};
    s = {{0,0,1},4,1,16,masked};
    CHECK(ConvertCursor<64>(dst, &s));
    CHECK(dst[0] == 0xff123456 && !dst[1] && dst[2] == 0xff000000 && dst[3] == 0xffffffff);
    s.Flags.Color = 1;
    CHECK(!ConvertCursor<64>(dst, &s));
    puts("PASS planes, pitch, outline, color, masked color, padding and invalid shapes");
}

// Draw the same Windows cursor over black and white. Together the two
// images distinguish black, white, transparent and destination inversion.
static void Compare(HCURSOR pointer, const char *label)
{
    ICONINFO icon = {};
    CHECK(pointer && GetIconInfo(pointer, &icon));
    BITMAP bm = {};
    CHECK(GetObject(icon.hbmMask, sizeof(bm), &bm));
    if (icon.hbmColor)
    {
        CHECK(GetObject(icon.hbmColor, sizeof(bm), &bm));
        CHECK(bm.bmWidth > 0 && bm.bmWidth <= 64 && bm.bmHeight > 0 && bm.bmHeight <= 64);
        BITMAPINFO info = {};
        info.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
        info.bmiHeader.biWidth = bm.bmWidth;
        info.bmiHeader.biHeight = -bm.bmHeight;
        info.bmiHeader.biPlanes = 1;
        info.bmiHeader.biBitCount = 32;
        ULONG pixels[4096], dst[4096];
        HDC dc = CreateCompatibleDC(nullptr);
        CHECK(dc);
        CHECK(GetDIBits(dc, icon.hbmColor, 0, bm.bmHeight, pixels, &info, DIB_RGB_COLORS) == bm.bmHeight);
        DeleteDC(dc);
        DeleteObject(icon.hbmColor);
        DeleteObject(icon.hbmMask);
        Shape color = {{0,1,0},(UINT)bm.bmWidth,(UINT)bm.bmHeight,(UINT)bm.bmWidth*4,pixels};
        CHECK(ConvertCursor<64>(dst, &color));
        for (int y = 0; y < bm.bmHeight; ++y)
            CHECK(!memcmp(dst + y*64, pixels + y*bm.bmWidth, bm.bmWidth*4));
        printf("PASS %s: %ld color pixels preserved\n", label, bm.bmWidth * bm.bmHeight);
        return;
    }
    CHECK(bm.bmWidth > 0 && bm.bmWidth <= 64 && bm.bmHeight > 0 && bm.bmHeight <= 128);
    int w = bm.bmWidth, h = bm.bmHeight / 2;
    HDC dc = CreateCompatibleDC(nullptr);
    CHECK(dc);
    struct { BITMAPINFOHEADER header; RGBQUAD palette[2]; } mask = {};
    mask.header.biSize = sizeof(BITMAPINFOHEADER);
    mask.header.biWidth = w;
    mask.header.biHeight = -2 * h;
    mask.header.biPlanes = 1;
    mask.header.biBitCount = 1;
    BYTE bits[128 * 8] = {};
    CHECK(GetDIBits(dc, icon.hbmMask, 0, 2*h, bits, (BITMAPINFO *)&mask, DIB_RGB_COLORS) == 2*h);
    DeleteObject(icon.hbmMask);
    Shape s = {{1,0,0},(UINT)w,(UINT)h,(UINT)((w+31)/32*4),bits};
    ULONG dst[4096];
    CHECK(ConvertCursor<64>(dst, &s));
    BITMAPINFO info = {};
    info.bmiHeader = mask.header;
    info.bmiHeader.biHeight = -h;
    info.bmiHeader.biBitCount = 32;
    ULONG *pixels = nullptr;
    HBITMAP image = CreateDIBSection(dc, &info, DIB_RGB_COLORS, (void **)&pixels, nullptr, 0);
    CHECK(image);
    HGDIOBJ old = SelectObject(dc, image);
    ULONG black[4096];
    for (int bg = 0; bg < 2; ++bg)
    {
        memset(pixels, bg ? 255 : 0, w*h*4);
        CHECK(DrawIconEx(dc, 0, 0, pointer, w, h, 0, nullptr, DI_NORMAL));
        GdiFlush();
        if (!bg)
            memcpy(black, pixels, w*h*4);
    }
    int inverted = 0;
    for (int i = 0; i < w*h; ++i)
    {
        const ULONG a = black[i] & 0xffffff, b = pixels[i] & 0xffffff;
        UINT x = i % w, y = i / w;
        auto row = bits + y*s.Pitch;
        ULONG raw = MonoCursorPixel(row, row + h*s.Pitch, x);
        ULONG expected = a == b ? (0xff000000 | a) : a ? CursorInvert : 0;
        CHECK(raw == expected);
        if (raw == CursorInvert)
            ++inverted;
        if (raw)
            CHECK(dst[y*64+x] == (raw == CursorInvert ? 0xffffffff : raw));
    }
    printf("PASS %s: %d pixels, %d inverted\n", label, w*h, inverted);
    SelectObject(dc, old);
    DeleteObject(image);
    DeleteDC(dc);
}

int main()
{
    Commands();
    Shapes();
    BYTE andMask[128], xorMask[128];
    for (int i = 0; i < 128; ++i)
    {
        andMask[i] = (BYTE)(i * 31);
        xorMask[i] = (BYTE)(i * 17);
    }
    HCURSOR custom = CreateCursor(nullptr, 0, 0, 32, 32, andMask, xorMask);
    Compare(custom, "generated");
    DestroyCursor(custom);
    Compare(LoadCursor(nullptr, IDC_ARROW), "arrow");
    Compare(LoadCursor(nullptr, IDC_IBEAM), "I-beam");
    Compare(LoadCursor(nullptr, IDC_CROSS), "crosshair");
}
