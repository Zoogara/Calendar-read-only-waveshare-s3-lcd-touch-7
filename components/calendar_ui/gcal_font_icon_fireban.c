/*******************************************************************************
 * Generated (via `npx lv_font_conv`), not hand-written - see the "Opts" line
 * below to regenerate. One glyph only: Material Design Icons' "fire-off" icon
 * (U+F1722; Pictogrammers, Apache-2.0), from materialdesignicons-webfont.ttf.
 * Used only by ui_clock_wx.c's weather clock, as a small "total fire ban"
 * marker beside the fire danger rating - reference the glyph directly by its
 * raw UTF-8 bytes ("\xF3\xB1\x9C\xA2", the 4-byte UTF-8 encoding of U+F1722).
 *
 * Size: 18 px
 * Bpp: 4
 * Opts: --no-compress --no-prefilter --bpp 4 --size 18 --font materialdesignicons-webfont.ttf -r 0xf1722 --format lvgl -o gcal_font_icon_fireban.c --lv-font-name gcal_font_icon_fireban --force-fast
 ******************************************************************************/

#include "lvgl.h"

#ifndef GCAL_FONT_ICON_FIREBAN
#define GCAL_FONT_ICON_FIREBAN 1
#endif

#if GCAL_FONT_ICON_FIREBAN

/*-----------------
 *    BITMAPS
 *----------------*/

/*Store the image of the glyphs*/
static LV_ATTRIBUTE_LARGE_CONST const uint8_t glyph_bitmap[] = {
    /* U+F1722 "󱜢" */
    0x2, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0,
    0x0, 0xeb, 0x0, 0x0, 0x0, 0x12, 0x0, 0x0,
    0x0, 0x3, 0xfb, 0x0, 0x0, 0x6f, 0x20, 0x0,
    0x0, 0x0, 0x3, 0xfb, 0x0, 0x5f, 0xf1, 0x0,
    0x0, 0x0, 0x0, 0x3, 0xfb, 0x5, 0xff, 0x50,
    0x0, 0x0, 0x0, 0x0, 0x3, 0xfb, 0x5, 0xfd,
    0x0, 0x0, 0x0, 0x0, 0x0, 0x28, 0xfb, 0x5,
    0xfd, 0x20, 0x0, 0x0, 0x0, 0xb, 0x48, 0xfb,
    0x5, 0xfe, 0x20, 0x0, 0x0, 0x1, 0xf7, 0x6f,
    0xfb, 0x5, 0xfb, 0x0, 0x0, 0x0, 0x3f, 0xe6,
    0xff, 0xfb, 0x5, 0xf1, 0x0, 0x0, 0x2, 0xff,
    0xff, 0xfa, 0xfb, 0x5, 0x30, 0x0, 0x0, 0xe,
    0xff, 0xfd, 0x13, 0xfb, 0x0, 0x0, 0x0, 0x0,
    0x7f, 0xff, 0x61, 0x6f, 0xfb, 0x0, 0x0, 0x0,
    0x0, 0xaf, 0xff, 0xff, 0xfd, 0xfb, 0x0, 0x0,
    0x0, 0x0, 0x5b, 0xef, 0xd8, 0x3, 0xfb, 0x0,
    0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x3, 0xf5,
    0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x1,
    0x0
};


/*---------------------
 *  GLYPH DESCRIPTION
 *--------------------*/

static const lv_font_fmt_txt_glyph_dsc_t glyph_dsc[] = {
    {.bitmap_index = 0, .adv_w = 0, .box_w = 0, .box_h = 0, .ofs_x = 0, .ofs_y = 0} /* id = 0 reserved */,
    {.bitmap_index = 0, .adv_w = 288, .box_w = 17, .box_h = 17, .ofs_x = 0, .ofs_y = -2}
};

/*---------------------
 *  CHARACTER MAPPING
 *--------------------*/



/*Collect the unicode lists and glyph_id offsets*/
static const lv_font_fmt_txt_cmap_t cmaps[] =
{
    {
        .range_start = 988962, .range_length = 1, .glyph_id_start = 1,
        .unicode_list = NULL, .glyph_id_ofs_list = NULL, .list_length = 0, .type = LV_FONT_FMT_TXT_CMAP_FORMAT0_TINY
    }
};



/*--------------------
 *  ALL CUSTOM DATA
 *--------------------*/

#if LVGL_VERSION_MAJOR == 8
/*Store all the custom data of the font*/
static  lv_font_fmt_txt_glyph_cache_t cache;
#endif

#if LVGL_VERSION_MAJOR >= 8
static const lv_font_fmt_txt_dsc_t font_dsc = {
#else
static lv_font_fmt_txt_dsc_t font_dsc = {
#endif
    .glyph_bitmap = glyph_bitmap,
    .glyph_dsc = glyph_dsc,
    .cmaps = cmaps,
    .kern_dsc = NULL,
    .kern_scale = 0,
    .cmap_num = 1,
    .bpp = 4,
    .kern_classes = 0,
    .bitmap_format = 0,
#if LVGL_VERSION_MAJOR == 8
    .cache = &cache
#endif
};



/*-----------------
 *  PUBLIC FONT
 *----------------*/

/*Initialize a public general font descriptor*/
#if LVGL_VERSION_MAJOR >= 8
const lv_font_t gcal_font_icon_fireban = {
#else
lv_font_t gcal_font_icon_fireban = {
#endif
    .get_glyph_dsc = lv_font_get_glyph_dsc_fmt_txt,    /*Function pointer to get glyph's data*/
    .get_glyph_bitmap = lv_font_get_bitmap_fmt_txt,    /*Function pointer to get glyph's bitmap*/
    .line_height = 17,          /*The maximum line height required by the font*/
    .base_line = 2,             /*Baseline measured from the bottom of the line*/
#if !(LVGL_VERSION_MAJOR == 6 && LVGL_VERSION_MINOR == 0)
    .subpx = LV_FONT_SUBPX_NONE,
#endif
#if LV_VERSION_CHECK(7, 4, 0) || LVGL_VERSION_MAJOR >= 8
    .underline_position = 0,
    .underline_thickness = 0,
#endif
    .dsc = &font_dsc,          /*The custom font data. Will be accessed by `get_glyph_bitmap/dsc` */
#if LV_VERSION_CHECK(8, 2, 0) || LVGL_VERSION_MAJOR >= 9
    .fallback = NULL,
#endif
    .user_data = NULL,
};



#endif /*#if GCAL_FONT_ICON_FIREBAN*/

