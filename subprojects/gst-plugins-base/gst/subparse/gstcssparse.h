/* GStreamer CSS parser
 * Copyright (c) 2025 Collabora Ltd.
 *
 * This library is free software; you can redistribute it and/or
 * modify it under the terms of the GNU Library General Public
 * License as published by the Free Software Foundation; either
 * version 2 of the License, or (at your option) any later version.
 *
 * This library is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the GNU
 * Library General Public License for more details.
 *
 * You should have received a copy of the GNU Library General Public
 * License along with this library; if not, write to the
 * Free Software Foundation, Inc., 51 Franklin St, Fifth Floor,
 * Boston, MA 02110-1301, USA.
 */

#ifndef __GST_CSS_PARSE_H__
#define __GST_CSS_PARSE_H__
#ifdef HAVE_LIBCSS

#include <gst/gst.h>
#include <libcss/libcss.h>

G_BEGIN_DECLS

typedef struct GstCssParse_ {
  css_stylesheet *stylesheet;
  css_select_ctx *select_ctx;
  css_fixed text_indent;
  css_unit text_indent_unit;
  gchar *current_cue_id;
  gint video_width;
  gint video_height;
  css_color color;
  css_color background_color;
  css_fixed font_size;
  css_unit font_size_unit;
  lwc_string *font_family;
  uint8_t font_weight;
  gchar *align; /* CSS text-align */
  gchar *position;
  gchar *area;
  css_fixed padding;
  css_unit padding_unit;
  gchar *border;
  gfloat region_width;
  gint region_lines;
  gfloat regionanchor_x;
  gfloat regionanchor_y;
  gfloat viewportanchor_x;
  gfloat viewportanchor_y;
  gchar *region_scroll;
  gchar *cue_align;
  gchar *line;
} GstCssParse;


void
gst_cssparse_init(GstCssParse *cssparse);

void
gst_cssparse_reinit(GstCssParse *cssparse);

css_error
gst_cssparse_parse(GstCssParse *cssparse, const gchar *css_data);

void gst_cssparse_set_cue_id(GstCssParse *cssparse, const gchar *cue_id);

/**
 * gst_cssparse_to_pango_markup:
 * @cssparse: The GstCssParse struct containing parsed CSS properties.
 * @text: The subtitle text to wrap in Pango markup.
 *
 * Converts the CSS properties in @cssparse to Pango markup, wrapping @text.
 * Returns a newly allocated string that must be freed with g_free().
 *
 * Returns: A Pango markup string, or NULL on error.
 */
gchar *
gst_cssparse_to_pango_markup(GstCssParse *cssparse, const gchar *text);

void
gst_cssparse_free(GstCssParse *cssparse);

G_END_DECLS


#endif
#endif