/* nt10_ros_bridge.c — connect the full ReactOS win32ss tree to the NT10
 * private kernel.  NT10 keeps its own PE10 kernel, boot chain, scheduler, MM,
 * I/O manager and native syscall table; this file is the explicit, narrow
 * bridge that invokes real ReactOS Win32k/GDI engine entry points from NT10.
 *
 * Round 33 adds ReactOS FreeType glyph rendering for the embedded ASCII font
 * subset (nt10_ros_font_ascii_ttf) so NT10 GDI text output consumes the real
 * ReactOS FreeType rasterizer instead of the old 1bpp bitmap table whenever a
 * glyph is available, with the bitmap table kept as fallback.
 */
#include "nt10.h"
#include "ros_win32ss/nt10_ros_bridge.h"
#include <ft2build.h>
#include FT_FREETYPE_H

#pragma clang attribute push(__attribute__((minsize)), apply_to=function)

extern int NtGdiInit(void);
extern int InitFontSupport(void);
extern int EngMulDiv(int iMultiplicand, int iMultiplier, int iDivisor);
extern FT_Library g_FreeTypeLibrary;
extern const unsigned char nt10_ros_font_ascii_ttf[];
extern const unsigned int nt10_ros_font_ascii_ttf_len;

static volatile u32 g_ros_bridge_status;
static volatile u32 g_ros_bridge_calls;
static FT_Face g_ros_face;
static int g_ros_face_px;
static volatile u32 g_ros_ft_glyphs;

u32 nt10_ros_win32ss_bridge_init(void)
{
    u32 st;
    if (g_ros_bridge_status) return g_ros_bridge_status;
    st = 1u;
    g_ros_bridge_calls++;
    if (NtGdiInit()) st |= 2u;
    /* ReactOS GDI engine math: 17*23/5 = 78.2 -> rounded 78 */
    if (EngMulDiv(17, 23, 5) == 78 && EngMulDiv(-17, 23, 5) == -78)
        st |= 4u;
    /* Initialize ReactOS FreeType font support on NT10 pool/registry/IO. */
    if (InitFontSupport()) st |= 8u;
    g_ros_bridge_status = st;
    return st;
}

u32 nt10_ros_win32ss_bridge_status(void)
{
    if (!g_ros_bridge_status) return nt10_ros_win32ss_bridge_init();
    return g_ros_bridge_status;
}

u32 nt10_ros_win32ss_bridge_calls(void)
{
    return g_ros_bridge_calls;
}

int nt10_ros_win32ss_eng_muldiv(int a, int b, int c)
{
    g_ros_bridge_calls++;
    return EngMulDiv(a, b, c);
}

int nt10_ros_win32ss_ft_glyph(unsigned int codepoint, int pixel_size,
                              nt10_ros_ft_glyph_t *out)
{
    FT_UInt gi;
    FT_GlyphSlot slot;
    if (!out) return 0;
    if (!(nt10_ros_win32ss_bridge_init() & 8u)) return 0;
    if (!g_FreeTypeLibrary) return 0;
    if (!g_ros_face) {
        if (FT_New_Memory_Face(g_FreeTypeLibrary, nt10_ros_font_ascii_ttf,
                               (FT_Long)nt10_ros_font_ascii_ttf_len, 0,
                               &g_ros_face) != 0) {
            g_ros_face = NULL;
            return 0;
        }
        g_ros_face_px = 0;
    }
    if (pixel_size < 4) pixel_size = 4;
    if (pixel_size > 64) pixel_size = 64;
    if (g_ros_face_px != pixel_size) {
        if (FT_Set_Pixel_Sizes(g_ros_face, 0, (FT_UInt)pixel_size) != 0) {
            g_ros_face_px = 0;
            return 0;
        }
        g_ros_face_px = pixel_size;
    }
    gi = FT_Get_Char_Index(g_ros_face, codepoint);
    if (!gi && codepoint != (unsigned int)' ') return 0;
    if (FT_Load_Glyph(g_ros_face, gi,
                      FT_LOAD_RENDER) != 0)
        return 0;
    slot = g_ros_face->glyph;
    if (!slot || slot->format != FT_GLYPH_FORMAT_BITMAP ||
        slot->bitmap.pixel_mode != FT_PIXEL_MODE_GRAY)
        return 0;
    out->width = (int)slot->bitmap.width;
    out->height = (int)slot->bitmap.rows;
    out->left = (int)slot->bitmap_left;
    out->top = (int)slot->bitmap_top;
    out->advance = (int)((slot->advance.x + 32) >> 6);
    out->pitch = (int)slot->bitmap.pitch;
    out->ascender = (int)((g_ros_face->size->metrics.ascender + 32) >> 6);
    out->buffer = slot->bitmap.buffer;
    g_ros_ft_glyphs++;
    return 1;
}

u32 nt10_ros_win32ss_ft_glyph_count(void)
{
    return g_ros_ft_glyphs;
}

#pragma clang attribute pop
