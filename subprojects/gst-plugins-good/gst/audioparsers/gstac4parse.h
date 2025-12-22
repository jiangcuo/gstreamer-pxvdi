/* GStreamer AC4 parser
 * Copyright (C) 2025, Fluendo S.A.
 *     @author: Pablo García Sancho <pgarcia@fluendo.com>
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

#ifndef __GST_AC4_PARSE_H__
#define __GST_AC4_PARSE_H__

#include <gst/gst.h>
#include <gst/base/gstbaseparse.h>

G_BEGIN_DECLS

#define GST_TYPE_AC4_PARSE \
  (gst_ac4_parse_get_type())
#define GST_AC4_PARSE(obj) \
  (G_TYPE_CHECK_INSTANCE_CAST((obj), GST_TYPE_AC4_PARSE, GstAc4Parse))
#define GST_AC4_PARSE_CLASS(klass) \
  (G_TYPE_CHECK_CLASS_CAST((klass), GST_TYPE_AC4_PARSE, GstAc4ParseClass))
#define GST_IS_AC4_PARSE(obj) \
  (G_TYPE_CHECK_INSTANCE_TYPE((obj), GST_TYPE_AC4_PARSE))
#define GST_IS_AC4_PARSE_CLASS(klass) \
  (G_TYPE_CHECK_CLASS_TYPE((klass), GST_TYPE_AC4_PARSE))

typedef struct _GstAc4Parse GstAc4Parse;
typedef struct _GstAc4ParseClass GstAc4ParseClass;

enum {
  GST_AC4_PARSE_ALIGN_NONE,
  GST_AC4_PARSE_ALIGN_FRAME,
  GST_AC4_PARSE_ALIGN_IEC61937,
};

typedef struct {
  guint rate;
  guint framerate_numerator;
  guint framerate_denominator;
  guint bitstream_version;
  gboolean source_change;
} GstAc4FrameInfo;

/**
 * GstAc4Parse:
 *
 * The opaque GstAc4Parse object
 */
struct _GstAc4Parse {
  GstBaseParse baseparse;

  gint                  alignment;
  gint                  sample_rate;
  gint                  frame_rate_numerator;
  gint                  frame_rate_denominator;
  gint                  sequence_counter_prev;
  gint                  bitstream_version;
};

/**
 * GstAc4ParseClass:
 * @parent_class: Element parent class.
 *
 * The opaque GstAc4ParseClass data structure.
 */
struct _GstAc4ParseClass {
  GstBaseParseClass baseparse_class;
};

GType gst_ac4_parse_get_type (void);

#endif /* __GST_AC4_PARSE_H__ */
