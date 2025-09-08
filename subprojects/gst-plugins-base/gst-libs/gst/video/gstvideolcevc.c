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
#ifdef HAVE_CONFIG_H
#include "config.h"
#endif

#include "gstvideolcevc.h"

typedef struct
{
  GstVideoLcevcFormat format;
  const gchar *name;
} VideoLcevcFormatInfo;

static const VideoLcevcFormatInfo formats[] = {
  {GST_VIDEO_LCEVC_FORMAT_UNKNOWN, "unknown"},
  {GST_VIDEO_LCEVC_FORMAT_BYTE_STREAM, "byte-stream"},
  {GST_VIDEO_LCEVC_FORMAT_LVC1, "lvc1"},
};

/**
 * gst_video_lcevc_format_from_string:
 * @format: a format string
 *
 * Convert the @format string to its #GstVideoLcevcFormat.
 *
 * Returns: the #GstVideoLcevcFormat for @format or
 * GST_VIDEO_LCEVC_FORMAT_UNKNOWN when the string is not a known format.
 *
 * Since: 1.28
 */
GstVideoLcevcFormat
gst_video_lcevc_format_from_string (const gchar * format)
{
  guint i;

  g_return_val_if_fail (format != NULL, GST_VIDEO_LCEVC_FORMAT_UNKNOWN);

  for (i = 0; i < G_N_ELEMENTS (formats); i++) {
    if (strcmp (formats[i].name, format) == 0)
      return formats[i].format;
  }

  return GST_VIDEO_LCEVC_FORMAT_UNKNOWN;
}

/**
 * gst_video_lcevc_format_to_string:
 * @format: a #GstVideoLcevcFormat format
 *
 * Returns a string containing a descriptive name for the #GstVideoLcevcFormat.
 *
 * Returns: the name corresponding to @format
 *
 * Since: 1.28
 */
const gchar *
gst_video_lcevc_format_to_string (GstVideoLcevcFormat format)
{
  g_return_val_if_fail ((gint) format < G_N_ELEMENTS (formats), NULL);

  /* In case glib checks are disabled */
  if ((gint) format >= G_N_ELEMENTS (formats))
    return NULL;

  return formats[format].name;
}

/**
 * SECTION:gstvideolcevcmeta
 * @title: GstMeta for Video LCEVC
 * @short_description: Video LCEVC related GstMeta
 *
 */

#define GST_CAT_DEFAULT videolcevcmeta_debug
GST_DEBUG_CATEGORY_STATIC (GST_CAT_DEFAULT);

static gboolean
gst_video_lcevc_meta_init (GstMeta * meta, gpointer params, GstBuffer * buffer)
{
  GstVideoLcevcMeta *emeta = (GstVideoLcevcMeta *) meta;

  emeta->format = GST_VIDEO_LCEVC_FORMAT_UNKNOWN;
  emeta->prefix_size = 0;
  emeta->enhancement_data = NULL;

  return TRUE;
}

static void
gst_video_lcevc_meta_free (GstMeta * meta, GstBuffer * buffer)
{
  GstVideoLcevcMeta *emeta = (GstVideoLcevcMeta *) meta;

  g_clear_pointer (&emeta->enhancement_data, gst_buffer_unref);
}

static gboolean
gst_video_lcevc_meta_transform (GstBuffer * dest, GstMeta * meta,
    GstBuffer * buffer, GQuark type, gpointer data)
{
  GstVideoLcevcMeta *dmeta, *smeta;

  smeta = (GstVideoLcevcMeta *) meta;

  if (GST_META_TRANSFORM_IS_COPY (type)) {
    GstMetaTransformCopy *copy = data;

    if (!copy->region) {
      /* only copy if the complete data is copied as well */
      dmeta = (GstVideoLcevcMeta *) gst_buffer_add_meta (dest,
          GST_VIDEO_LCEVC_META_INFO, NULL);

      if (!dmeta)
        return FALSE;

      GST_TRACE ("copying lcevc metadata");
      dmeta->format = smeta->format;
      dmeta->prefix_size = smeta->prefix_size;

      g_clear_pointer (&dmeta->enhancement_data, gst_buffer_unref);
      dmeta->enhancement_data = gst_buffer_copy (smeta->enhancement_data);
    }
  } else {
    /* return FALSE, if transform type is not supported */
    return FALSE;
  }
  return TRUE;
}


/**
 * gst_video_lcevc_meta_api_get_type:
 *
 * Gets the #GType of the LCEVC meta API.
 *
 * Returns: the #GType of the LCEVC meta API.
 *
 * Since: 1.28
 */
GType
gst_video_lcevc_meta_api_get_type (void)
{
  static GType type = 0;
  static const gchar *tags[] = { "video", NULL };

  if (g_once_init_enter (&type)) {
    GType _type = gst_meta_api_type_register ("GstVideoLcevcMetaAPI", tags);
    g_once_init_leave (&type, _type);
  }
  return type;
}

/**
 * gst_video_lcevc_meta_get_info:
 *
 * Gets the #GstMetaInfo of the LCEVC meta.
 *
 * Returns: (transfer none) : the #GstVideoLcevcMeta of the LCEVC meta.
 *
 * Since: 1.28
 */
const GstMetaInfo *
gst_video_lcevc_meta_get_info (void)
{
  static const GstMetaInfo *lcevc_meta_info = NULL;

  if (g_once_init_enter ((GstMetaInfo **) & lcevc_meta_info)) {
    GST_DEBUG_CATEGORY_INIT (videolcevcmeta_debug, "videolcevcmeta", 0,
        "Video LCEVC Metadata");

    const GstMetaInfo *meta = gst_meta_register (GST_VIDEO_LCEVC_META_API_TYPE,
        "GstVideoLcevcMeta",
        sizeof (GstVideoLcevcMeta),
        (GstMetaInitFunction) gst_video_lcevc_meta_init,
        (GstMetaFreeFunction) gst_video_lcevc_meta_free,
        gst_video_lcevc_meta_transform);
    g_once_init_leave ((GstMetaInfo **) & lcevc_meta_info,
        (GstMetaInfo *) meta);
  }
  return lcevc_meta_info;
}

/**
 * gst_buffer_get_video_lcevc_meta:
 * @buffer: a #GstBuffer
 *
 * Find the #GstVideoLcevcMeta on @buffer with the lowest @id.
 *
 * Buffers can contain multiple #GstVideoLcevcMeta metadata items when dealing
 * with multiview buffers.
 *
 * Returns: (transfer none) (nullable): the #GstVideoLcevcMeta with lowest id
 * (usually 0) or %NULL when there is no such metadata on @buffer.
 *
 * Since: 1.28
 */
GstVideoLcevcMeta *
gst_buffer_get_video_lcevc_meta (GstBuffer * buffer)
{
  gpointer state = NULL;
  GstMeta *meta;
  const GstMetaInfo *info = GST_VIDEO_LCEVC_META_INFO;

  while ((meta = gst_buffer_iterate_meta (buffer, &state))) {
    if (meta->info->api == info->api) {
      GstVideoLcevcMeta *vmeta = (GstVideoLcevcMeta *) meta;
      return vmeta;
    }
  }
  return NULL;
}

/**
 * gst_buffer_add_video_lcevc_meta:
 * @buffer: a #GstBuffer
 * @format: the format of the LCEVC enhancement data
 * @prefix_size: the prefix size of the LCEVC enhancement data
 * @enhancement_data: (transfer none): the parsed LCEVC enhancement data
 *
 * Attaches GstVideoLcevcMeta metadata to @buffer.
 *
 * Returns: (transfer none): the #GstVideoLcevcMeta on @buffer.
 *
 * Since: 1.28
 */
GstVideoLcevcMeta *
gst_buffer_add_video_lcevc_meta (GstBuffer * buffer,
    GstVideoLcevcFormat format, gsize prefix_size, GstBuffer * enhancement_data)
{
  GstVideoLcevcMeta *meta;

  meta = (GstVideoLcevcMeta *) gst_buffer_add_meta (buffer,
      GST_VIDEO_LCEVC_META_INFO, NULL);
  if (!meta)
    return NULL;

  meta->format = format;
  meta->prefix_size = prefix_size;
  g_clear_pointer (&meta->enhancement_data, gst_buffer_unref);
  meta->enhancement_data = gst_buffer_ref (enhancement_data);

  return meta;
}
