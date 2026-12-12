#pragma once

// MOVE_CURSOR only changes the position. Use UPDATE_CURSOR with resource
// zero to hide, and rebind the image on the first visible position.
// Commit visibility only after the command has entered the virtqueue.
class CursorBinding
{
    bool bound = false;

  public:
    void Reset()
    {
        bound = false;
    }

    template <typename Submit>
    bool Present(unsigned int resource, bool newShape, Submit submit)
    {
        if (!bound && !resource)
        {
            return true;
        }
        const bool update = newShape || !bound || !resource;
        if (!submit(update, resource))
        {
            return false;
        }
        bound = resource != 0;
        return true;
    }
};

// A WDDM monochrome pointer consists of two equally sized, MSB-first
// planes. AND=1/XOR=1 inverts the screen, approximated like MaskedColor.
constexpr unsigned int CursorInvert = 0x80000000U;

inline unsigned int MonoCursorPixel(const unsigned char *andRow, const unsigned char *xorRow, unsigned int x)
{
    const unsigned int mask = 0x80U >> (x & 7);
    const bool invert = (xorRow[x / 8] & mask) != 0;
    if (andRow[x / 8] & mask)
    {
        return invert ? CursorInvert : 0;
    }
    return invert ? 0xFFFFFFFFU : 0xFF000000U;
}

// The test uses the same converter with a user-mode description of the
// WDDM input. Windows types and memcpy are available in both builds.
template <UINT Side, typename Shape>
inline bool ConvertCursor(PULONG dst, const Shape *pSetPointerShape)
{
    UINT width = pSetPointerShape->Width;
    UINT height = pSetPointerShape->Height;

    const auto flags = pSetPointerShape->Flags;
    const UINT pitch = pSetPointerShape->Pitch;
    if (!dst || !pSetPointerShape->pPixels || !width || !height || width > Side || height > Side ||
        flags.Monochrome + flags.Color + flags.MaskedColor != 1 ||
        pitch < (flags.Monochrome ? (width + 7) / 8 : width * 4))
    {
        return false;
    }

    // The whole 64x64 image is transferred, so clear what a smaller shape
    // does not cover.
    memset(dst, 0, Side * Side * 4);

    bool inverted = false;
    for (UINT y = 0; y < height; y++)
    {
        const BYTE *src = (const BYTE *)pSetPointerShape->pPixels + (SIZE_T)y * pitch;
        PULONG row = dst + y * Side;
        for (UINT x = 0; x < width; x++)
        {
            if (flags.Monochrome)
            {
                row[x] = MonoCursorPixel(src, src + (SIZE_T)height * pitch, x);
                if (row[x] == CursorInvert)
                {
                    inverted = true;
                }
                continue;
            }
            ULONG px;
            memcpy(&px, src + x * sizeof(px), sizeof(px));
            if (flags.Color)
            {
                // A8R8G8B8 with per-pixel alpha: B8G8R8A8 in memory order,
                // which is the resource's format.
                row[x] = px;
            }
            else if ((px >> 24) == 0)
            {
                // MaskedColor, mask 0: the RGB value replaces the screen.
                row[x] = 0xFF000000UL | (px & 0x00FFFFFFUL);
            }
            else if ((px & 0x00FFFFFFUL) == 0)
            {
                // Mask 0xFF, XOR with 0: the screen shows through.
                row[x] = 0;
            }
            else
            {
                // Mask 0xFF, XOR with a colour: the host cursor is plain
                // ARGB and cannot invert the screen.
                row[x] = CursorInvert;
                inverted = true;
            }
        }
    }

    if (inverted)
    {
        // Same approximation as QEMU's cursor_set_mono: draw inverting pixels
        // white and outline them in black, so an XOR pointer such as the text
        // I-beam stays visible on both light and dark backgrounds.
        for (UINT y = 0; y < Side; y++)
        {
            for (UINT x = 0; x < Side; x++)
            {
                UINT i = y * Side + x;
                if (dst[i] == 0 && ((x > 0 && dst[i - 1] == CursorInvert) ||
                                    (x + 1 < Side && dst[i + 1] == CursorInvert) ||
                                    (y > 0 && dst[i - Side] == CursorInvert) ||
                                    (y + 1 < Side && dst[i + Side] == CursorInvert)))
                {
                    dst[i] = 0xFF000000UL;
                }
            }
        }
        for (UINT i = 0; i < Side * Side; i++)
        {
            if (dst[i] == CursorInvert)
            {
                dst[i] = 0xFFFFFFFFUL;
            }
        }
    }
    return true;
}
