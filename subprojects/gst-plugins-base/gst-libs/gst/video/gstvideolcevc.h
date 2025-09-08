/* GStreamer LCEVC meta
 *  Copyright (C) <2024> V-Nova International Limited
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

#ifndef __GST_VIDEO_LCEVC_H__
#define __GST_VIDEO_LCEVC_H__

#include <gst/gst.h>
#include <gst/video/video.h>

G_BEGIN_DECLS

/**
 * GstVideoLcevcFormat:
 * @GST_VIDEO_LCEVC_FORMAT_UNKNOWN: The format is not known
 * @GST_VIDEO_LCEVC_FORMAT_BYTE_STREAM: The format is Annex B
 * @GST_VIDEO_LCEVC_FORMAT_LVC1: The format is length prefix
 *
 * The different LCEVC format types.
 *
 * Since: 1.28
 */
typedef enum
{
  GST_VIDEO_LCEVC_FORMAT_UNKNOWN = 0,
  GST_VIDEO_LCEVC_FORMAT_BYTE_STREAM,
  GST_VIDEO_LCEVC_FORMAT_LVC1,
} GstVideoLcevcFormat;

GST_VIDEO_API
GstVideoLcevcFormat gst_video_lcevc_format_from_string (const gchar * format);

GST_VIDEO_API
const gchar * gst_video_lcevc_format_to_string (GstVideoLcevcFormat format);

/**
 * GST_VIDEO_LCEVC_META_API_TYPE:
 *
 * Gets the video LCEVC meta API info
 *
 * Since: 1.28
 */
#define GST_VIDEO_LCEVC_META_API_TYPE (gst_video_lcevc_meta_api_get_type())

/**
 * GST_VIDEO_LCEVC_META_INFO:
 *
 * Gets the video LCEVC meta info
 *
 * Since: 1.28
 */
#define GST_VIDEO_LCEVC_META_INFO  (gst_video_lcevc_meta_get_info())

/**
 * GST_CAPS_FEATURE_META_GST_VIDEO_LCEVC_META:
 *
 * The meta caps for #GstVideoLcevcMeta
 *
 * Since: 1.28
 */
#define GST_CAPS_FEATURE_META_GST_VIDEO_LCEVC_META "meta:GstVideoLcevcMeta"

typedef struct _GstVideoLcevcMeta GstVideoLcevcMeta;

/**
 * GstVideoLcevcMeta:
 * @meta: parent #GstMeta
 * @format: the format of the LCEVC data
 * @prefix_size: the prefix size of the LCEVC data
 * @enhancement_data: the LCEVC data
 *
 * Video LCEVC data for LCEVC codecs
 *
 * Since: 1.28
 */
struct _GstVideoLcevcMeta {
  GstMeta meta;

  GstVideoLcevcFormat format;
  gsize prefix_size;
  GstBuffer *enhancement_data;
};

GST_VIDEO_API
GType gst_video_lcevc_meta_api_get_type (void);

GST_VIDEO_API
const GstMetaInfo * gst_video_lcevc_meta_get_info (void);

GST_VIDEO_API
GstVideoLcevcMeta * gst_buffer_get_video_lcevc_meta (GstBuffer *buffer);

GST_VIDEO_API
GstVideoLcevcMeta * gst_buffer_add_video_lcevc_meta (GstBuffer *buffer,
    GstVideoLcevcFormat format, gsize prefix_size,
    GstBuffer *enhancement_data);

G_END_DECLS

#endif /* __GST_VIDEO_LCEVC_H__ */
