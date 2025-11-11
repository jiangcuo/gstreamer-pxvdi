/*******************************************************************************
 *
 * Copyright (C) 2023 NETINT Technologies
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
 *
 ******************************************************************************/

/**
* SECTION:element-niquadrascale
* @title: niquadrascale
*
* NETINT QUADRA VPU niquadrascale filter: provide up or down scaling to any picture size
*
* ## Example launch line
*|[
* gst-launch-1.0 filesrc location=/path/to/media/file ! decodebin ! niquadrahwupload ! niquadrascale width=1280 height=720 ! niquadrah265enc ! fakesink
* gst-launch-1.0 filesrc location=/path/to/h264/file ! parsebin ! niquadrah264dec xcoder-params='out=hw' ! niquadrascale width=1920 height=1080 ! niquadrah265enc ! fakesink
* ]|
*/

#ifdef HAVE_CONFIG_H
#include "config.h"
#endif

#include <gst/gst.h>
#include <gst/video/video.h>
#include <gst/base/gstbasetransform.h>

#include "niquadra.h"
#include "ni_device_api.h"
#include "gstniquadrahwframe.h"
#include "gstniquadrautils.h"
#include "gstniquadrabaseconvert.h"

enum
{
  PROP_0,
  PROP_FORMAT,
  PROP_P2P,
  PROP_FILTER_BLIT,
  PROP_AUTO_SELECT,
  PROP_FORCE_DIVISIBLE_BY,
  PROP_FORCE_ORIGINAL_ASPECT_RATIO,
  PROP_IN_COLOR_MATRIX,
  PROP_OUT_COLOR_MATRIX,
  PROP_LAST
};

typedef struct _GstNiQuadraScale
{
  GstNiQuadraBaseConvert parent;

  gchar *format_str;
  gboolean is_p2p;
  gboolean auto_select;
  gint force_divisible_by;
  gint force_ori_aspect_ratio;
  gchar *force_ori_aspect_ratio_str;
  gchar *in_color_matrix;
  gchar *out_color_matrix;

  ni_session_data_io_t api_dst_frame;
  ni_scaler_params_t params;
} GstNiQuadraScale;

typedef struct _GstNiQuadraScaleClass
{
  GstNiQuadraBaseConvertClass parent_class;
} GstNiQuadraScaleClass;

#define GST_TYPE_NIQUADRASCALE \
  (gst_niquadrascale_get_type())
#define GST_NIQUADRASCALE(obj) \
  (G_TYPE_CHECK_INSTANCE_CAST((obj),GST_TYPE_NIQUADRASCALE,GstNiQuadraScale))
#define GST_NIQUADRASCALE_CLASS(klass) \
  (G_TYPE_CHECK_CLASS_CAST((klass),GST_TYPE_NIQUADRASCALE,GstNiQuadraScale))
#define GST_IS_NIQUADRASCALE(obj) \
  (G_TYPE_CHECK_INSTANCE_TYPE((obj),GST_TYPE_NIQUADRASCALE))
#define GST_IS_NIQUADRASCALE_CLASS(klass) \
  (G_TYPE_CHECK_CLASS_TYPE((klass),GST_TYPE_NIQUADRASCALE))

#define gst_niquadrascale_parent_class parent_class

GType gst_niquadrascale_get_type (void);

G_DEFINE_TYPE (GstNiQuadraScale, gst_niquadrascale,
    GST_TYPE_NI_QUADRA_BASE_CONVERT);

static GstStaticPadTemplate src_factory = GST_STATIC_PAD_TEMPLATE ("src",
    GST_PAD_SRC,
    GST_PAD_ALWAYS,
    GST_STATIC_CAPS (GST_VIDEO_CAPS_MAKE
        ("{ I420, YUY2, UYVY, NV12, ARGB, RGBA, ABGR, BGRA, I420_10LE, P010_10LE, NV16, BGRx, NV12_10LE32, NI_QUAD_8_4L4 }"))
    );

static GstStaticPadTemplate sink_factory = GST_STATIC_PAD_TEMPLATE ("sink",
    GST_PAD_SINK,
    GST_PAD_ALWAYS,
    GST_STATIC_CAPS (GST_VIDEO_CAPS_MAKE
        ("{ I420, YUY2, UYVY, NV12, ARGB, RGBA, ABGR, BGRA, I420_10LE, P010_10LE, NV16, BGRx, NV12_10LE32, NI_QUAD_8_4L4 }"))
    );

static void
gst_niquadrascale_get_property (GObject * object, guint prop_id,
    GValue * value, GParamSpec * pspec)
{
  g_return_if_fail (GST_IS_NIQUADRASCALE (object));
  GstNiQuadraScale *self = GST_NIQUADRASCALE (object);

  switch (prop_id) {
    case PROP_FORMAT:
      g_value_take_string (value, g_strdup (self->format_str));
      break;
    case PROP_P2P:
      g_value_set_boolean (value, self->is_p2p);
      break;
    case PROP_FILTER_BLIT:
      g_value_set_int (value, self->params.filterblit);
      break;
    case PROP_AUTO_SELECT:
      g_value_set_boolean (value, self->auto_select);
      break;
    case PROP_FORCE_DIVISIBLE_BY:
      g_value_set_int (value, self->force_divisible_by);
      break;
    case PROP_FORCE_ORIGINAL_ASPECT_RATIO:
      g_value_take_string (value, g_strdup (self->force_ori_aspect_ratio_str));
      break;
    case PROP_IN_COLOR_MATRIX:
      g_value_take_string (value, g_strdup (self->in_color_matrix));
      break;
    case PROP_OUT_COLOR_MATRIX:
      g_value_take_string (value, g_strdup (self->out_color_matrix));
      break;
    default:
      G_OBJECT_WARN_INVALID_PROPERTY_ID (self, prop_id, pspec);
  }
}

static void
gst_niquadrascale_set_property (GObject * object, guint prop_id,
    const GValue * value, GParamSpec * pspec)
{
  GstNiQuadraScale *self;

  g_return_if_fail (GST_IS_NIQUADRASCALE (object));
  self = GST_NIQUADRASCALE (object);

  switch (prop_id) {
    case PROP_FORMAT:
      g_free (self->format_str);
      self->format_str = g_strdup (g_value_get_string (value));
      break;
    case PROP_P2P:
      self->is_p2p = g_value_get_boolean (value);
      break;
    case PROP_FILTER_BLIT:
      self->params.filterblit = g_value_get_int (value);
      break;
    case PROP_AUTO_SELECT:
      self->auto_select = g_value_get_boolean (value);
      break;
    case PROP_FORCE_DIVISIBLE_BY:
      self->force_divisible_by = g_value_get_int (value);
      break;
    case PROP_FORCE_ORIGINAL_ASPECT_RATIO:
      g_free (self->force_ori_aspect_ratio_str);
      self->force_ori_aspect_ratio_str = g_strdup (g_value_get_string (value));
      if (!strcmp (self->force_ori_aspect_ratio_str, "disable")) {
        self->force_ori_aspect_ratio = 0;
      } else if (!strcmp (self->force_ori_aspect_ratio_str, "decrease")) {
        self->force_ori_aspect_ratio = 1;
      } else if (!strcmp (self->force_ori_aspect_ratio_str, "increase")) {
        self->force_ori_aspect_ratio = 2;
      }
      break;
    case PROP_IN_COLOR_MATRIX:
      g_free (self->in_color_matrix);
      self->in_color_matrix = g_strdup (g_value_get_string (value));
      break;
    case PROP_OUT_COLOR_MATRIX:
      g_free (self->out_color_matrix);
      self->out_color_matrix = g_strdup (g_value_get_string (value));
      break;
    default:
      G_OBJECT_WARN_INVALID_PROPERTY_ID (self, prop_id, pspec);
  }
}

static void
gst_niquadrascale_finalize (GObject * obj)
{
  GstNiQuadraScale *self = GST_NIQUADRASCALE (obj);
  GstBaseTransform *base = GST_BASE_TRANSFORM (self);
  GstNiQuadraBaseConvert *parent = GST_NI_QUADRA_BASE_CONVERT (obj);

  if (self->api_dst_frame.data.frame.p_buffer) {
    ni_frame_buffer_free (&self->api_dst_frame.data.frame);
  }

  if (parent->initialized) {
    if (parent->api_ctx.session_id != NI_INVALID_SESSION_ID) {
      GST_DEBUG_OBJECT (base, "libxcoder scale free context");
      ni_device_session_close (&parent->api_ctx, 1, NI_DEVICE_TYPE_SCALER);
    }

    ni_session_context_t *p_ctx = &parent->api_ctx;
    if (p_ctx) {
      if (p_ctx->device_handle != NI_INVALID_DEVICE_HANDLE) {
        ni_device_close (p_ctx->device_handle);
        p_ctx->device_handle = NI_INVALID_DEVICE_HANDLE;
      }
      if (p_ctx->blk_io_handle != NI_INVALID_DEVICE_HANDLE) {
        ni_device_close (p_ctx->blk_io_handle);
        p_ctx->blk_io_handle = NI_INVALID_DEVICE_HANDLE;
      }
    }
    ni_device_session_context_clear (&parent->api_ctx);

    parent->initialized = FALSE;
  }

  if (self->format_str) {
    g_free (self->format_str);
    self->format_str = NULL;
  }

  if (self->force_ori_aspect_ratio_str) {
    g_free (self->force_ori_aspect_ratio_str);
    self->force_ori_aspect_ratio_str = NULL;
  }

  if (self->in_color_matrix) {
    g_free (self->in_color_matrix);
    self->in_color_matrix = NULL;
  }

  if (self->out_color_matrix) {
    g_free (self->out_color_matrix);
    self->out_color_matrix = NULL;
  }

  G_OBJECT_CLASS (gst_niquadrascale_parent_class)->finalize (obj);
}

typedef struct _GstForamtNameMap
{
  const gchar *format_str;
  const gchar *format_alias;
} GstForamtNameMap;

static const GstForamtNameMap format_name_list[] = {
  {"yuv420p", "I420"},
  {"yuyv422", "YUY2"},
  {"uyvy422", "UYVY"},
  {"nv12", "NV12"},
  {"argb", "ARGB"},
  {"rgba", "RGBA"},
  {"abgr", "ABGR"},
  {"bgra", "BGRA"},
  {"yuv420p10le", "I420_10LE"},
  {"nv16", "NV16"},
  {"bgr0", "BGR"},
  {"p010le", "P010_10LE"},
  {"bgrp", "BGRP"},
};

static const gchar *
get_pixfmt_name_from_string (gchar * fmt)
{
  const gchar *pixfmt = NULL;
  guint i;

  for (i = 0; i < G_N_ELEMENTS (format_name_list); i++)
    if (!strcmp (fmt, format_name_list[i].format_str))
      pixfmt = format_name_list[i].format_alias;

  return pixfmt;
}

static GstCaps *
gst_niquadrascale_fixate_caps (GstBaseTransform * base,
    GstPadDirection direction, GstCaps * caps, GstCaps * othercaps)
{
  GstNiQuadraScale *self = GST_NIQUADRASCALE (base);
  GstNiQuadraBaseConvert *parent = GST_NI_QUADRA_BASE_CONVERT (base);
  GstCaps *format;

  GST_DEBUG_OBJECT (base,
      "trying to fixate othercaps %" GST_PTR_FORMAT " based on caps %"
      GST_PTR_FORMAT, othercaps, caps);

  if (self->api_dst_frame.data.frame.p_buffer) {
    ni_frame_buffer_free (&self->api_dst_frame.data.frame);
  }

  if (parent->initialized) {
    if (parent->api_ctx.session_id != NI_INVALID_SESSION_ID) {
      GST_DEBUG_OBJECT (base, "libxcoder scale free context");
      ni_device_session_close (&parent->api_ctx, 1, NI_DEVICE_TYPE_SCALER);
    }

    ni_session_context_t *p_ctx = &parent->api_ctx;
    if (p_ctx) {
      if (p_ctx->device_handle != NI_INVALID_DEVICE_HANDLE) {
        ni_device_close (p_ctx->device_handle);
        p_ctx->device_handle = NI_INVALID_DEVICE_HANDLE;
      }
      if (p_ctx->blk_io_handle != NI_INVALID_DEVICE_HANDLE) {
        ni_device_close (p_ctx->blk_io_handle);
        p_ctx->blk_io_handle = NI_INVALID_DEVICE_HANDLE;
      }
    }
    ni_device_session_context_clear (&parent->api_ctx);

    parent->initialized = FALSE;
  }

  othercaps = remove_structures_from_caps (othercaps, "video/x-raw", 1);

  if (direction == GST_PAD_SINK) {
    GstStructure *outs;
    const gchar *out_format;
    gint w = 0, h = 0;
    gboolean is_downstream_configured = FALSE;

    outs = gst_caps_get_structure (othercaps, 0);
    if ((gst_structure_get_int (outs, "width", &w)) ||
        (gst_structure_get_int (outs, "height", &h)) ||
        (out_format = gst_structure_get_string (outs, "format"))) {
      is_downstream_configured = TRUE;
    }

    if (!is_downstream_configured) {
      GstStructure *ins;
      const gchar *in_format;
      gint in_w, in_h;
      gint out_w, out_h;

      ins = gst_caps_get_structure (caps, 0);
      in_format = gst_structure_get_string (ins, "format");
      gst_structure_get_int (ins, "width", &in_w);
      gst_structure_get_int (ins, "height", &in_h);

      if (parent->width) {
        parent->width = NI_ALIGN (parent->width, 2);
        out_w = parent->width;
      } else {
        out_w = in_w;
      }

      if (parent->height) {
        parent->height = NI_ALIGN (parent->height, 2);
        out_h = parent->height;
      } else {
        out_h = in_h;
      }

      if (self->force_ori_aspect_ratio) {
        gint tmp_w = gst_rescale (out_h, in_w, in_h);
        gint tmp_h = gst_rescale (out_w, in_h, in_w);

        if (self->force_ori_aspect_ratio == 1) {
          out_w = ni_min (tmp_w, out_w);
          out_h = ni_min (tmp_h, out_h);
          if (self->force_divisible_by > 1) {
            out_w = out_w / self->force_divisible_by * self->force_divisible_by;
            out_h = out_h / self->force_divisible_by * self->force_divisible_by;
          }
        } else {
          out_w = ni_max (tmp_w, out_w);
          out_h = ni_max (tmp_h, out_h);
          if (self->force_divisible_by > 1) {
            out_w = (out_w + self->force_divisible_by -
                1) / self->force_divisible_by * self->force_divisible_by;
            out_h = (out_h + self->force_divisible_by -
                1) / self->force_divisible_by * self->force_divisible_by;
          }
        }
      }

      gst_structure_set (outs, "width", G_TYPE_INT, out_w, NULL);
      gst_structure_set (outs, "height", G_TYPE_INT, out_h, NULL);

      if (self->format_str) {
        if (0 == strcmp (self->format_str, "auto")) {
          gst_structure_set (outs, "format", G_TYPE_STRING, in_format, NULL);
        } else {
          const gchar *out_format =
              get_pixfmt_name_from_string (self->format_str);
          if (out_format) {
            gst_structure_set (outs, "format", G_TYPE_STRING, out_format, NULL);
          }
        }
      } else {
        gst_structure_set (outs, "format", G_TYPE_STRING, in_format, NULL);
      }
    }
  }

  format = GST_NI_QUADRA_BASE_CONVERT_CLASS
      (parent_class)->get_fixed_format (base, direction, caps, othercaps);
  if (gst_caps_is_empty (format)) {
    GST_ERROR_OBJECT (base, "Could not convert formats");
    return format;
  }

  othercaps = GST_NI_QUADRA_BASE_CONVERT_CLASS
      (parent_class)->fixate_size (base, direction, caps, othercaps);
  if (gst_caps_get_size (othercaps) == 1) {
    gint i;
    const gchar *format_fields[] = { "format", "colorimetry", "chroma-site" };
    GstStructure *format_struct = gst_caps_get_structure (format, 0);
    GstStructure *fixated_struct;

    othercaps = gst_caps_make_writable (othercaps);
    fixated_struct = gst_caps_get_structure (othercaps, 0);

    for (i = 0; i < G_N_ELEMENTS (format_fields); i++) {
      if (gst_structure_has_field (format_struct, format_fields[i])) {
        gst_structure_set (fixated_struct, format_fields[i], G_TYPE_STRING,
            gst_structure_get_string (format_struct, format_fields[i]), NULL);
      } else {
        gst_structure_remove_field (fixated_struct, format_fields[i]);
      }
    }

    if (direction == GST_PAD_SINK) {
      if (gst_structure_has_field (fixated_struct, "format")) {
        const gchar *color;
        gchar *colorimetry_str;
        GstVideoColorimetry colorimetry;
        GstVideoFormat fmt =
            gst_video_format_from_string (gst_structure_get_string
            (fixated_struct, "format"));
        switch (fmt) {
          case GST_VIDEO_FORMAT_RGB:
          case GST_VIDEO_FORMAT_RGBA:
          case GST_VIDEO_FORMAT_ARGB:
          case GST_VIDEO_FORMAT_ABGR:
          case GST_VIDEO_FORMAT_GBRA:
          case GST_VIDEO_FORMAT_BGRx:
            color = gst_structure_get_string (fixated_struct, "colorimetry");
            gst_video_colorimetry_from_string (&colorimetry, color);

            colorimetry.matrix = GST_VIDEO_COLOR_MATRIX_RGB;
            colorimetry_str = gst_video_colorimetry_to_string (&colorimetry);
            if (colorimetry_str != NULL) {
              gst_structure_set (fixated_struct, "colorimetry", G_TYPE_STRING,
                  colorimetry_str, NULL);
              g_free (colorimetry_str);
            }
            break;

          default:
            break;
        }
      }

      if (gst_structure_has_field (fixated_struct, "colorimetry")) {
        const gchar *color;
        gchar *colorimetry_str;
        GstVideoColorimetry colorimetry;
        if ((color = gst_structure_get_string (fixated_struct, "colorimetry"))) {
          gst_video_colorimetry_from_string (&colorimetry, color);
        }

        if (colorimetry.range != GST_VIDEO_COLOR_RANGE_16_235) {
          GST_DEBUG_OBJECT (base,
              "WARNING: Full color range input, limited color output");
          colorimetry.range = GST_VIDEO_COLOR_RANGE_16_235;
          colorimetry_str = gst_video_colorimetry_to_string (&colorimetry);
          if (colorimetry_str != NULL) {
            gst_structure_set (fixated_struct, "colorimetry", G_TYPE_STRING,
                colorimetry_str, NULL);
            g_free (colorimetry_str);
          }
        }
      }

      if (self->out_color_matrix) {
        GstVideoColorimetry colorimetry;
        if (!gst_video_colorimetry_from_string (&colorimetry,
                self->out_color_matrix)) {
          GST_ERROR_OBJECT (base, "gst_video_colorimetry_from_string failed");
        } else {
          gst_structure_set (fixated_struct, "colorimetry", G_TYPE_STRING,
              self->out_color_matrix, NULL);
        }
      }
    }
  }
  gst_caps_unref (format);

  return othercaps;
}

static GstFlowReturn
gst_niquadrascale_transform (GstBaseTransform * trans,
    GstBuffer * inbuf, GstBuffer * outbuf)
{
  GstNiQuadraScale *self = GST_NIQUADRASCALE (trans);
  GstNiQuadraBaseConvert *parent = GST_NI_QUADRA_BASE_CONVERT (trans);
  ni_session_data_io_t *p_session_data = &self->api_dst_frame;
  GstNiHWFrameMeta *hwFrameMeta = NULL;
  niFrameSurface1_t *frameSurface1 = NULL;
  niFrameSurface1_t *new_frame_surface = NULL;
  int gc620_pixfmt;
  ni_pix_fmt_t niPixFmt;
  int options = 0;
  int pool_size = parent->hwframe_pool_size;
  int retval = 0;

  if (parent->is_skip) {
    return GST_FLOW_OK;
  }

  memset (p_session_data, 0, sizeof (ni_session_data_io_t));

  hwFrameMeta = (GstNiHWFrameMeta *) gst_buffer_get_meta (inbuf,
      GST_NI_HWFRAME_META_API_TYPE);
  if (hwFrameMeta == NULL) {
    GST_ERROR_OBJECT (trans,
        "Impossible to convert between the formats supported by the filter");
    return GST_FLOW_ERROR;
  }

  frameSurface1 = hwFrameMeta->p_frame_ctx->ni_surface;

  if (!parent->initialized) {
    ni_device_session_context_init (&parent->api_ctx);
    parent->api_ctx.session_id = NI_INVALID_SESSION_ID;
    parent->api_ctx.device_handle = NI_INVALID_DEVICE_HANDLE;
    parent->api_ctx.blk_io_handle = NI_INVALID_DEVICE_HANDLE;
    parent->api_ctx.hw_id = hwFrameMeta->p_frame_ctx->dev_idx;
    parent->api_ctx.device_type = NI_DEVICE_TYPE_SCALER;
    parent->api_ctx.scaler_operation = NI_SCALER_OPCODE_SCALE;
    parent->api_ctx.keep_alive_timeout = parent->keep_alive_timeout;
    parent->api_ctx.isP2P = self->is_p2p;

    retval = ni_device_session_open (&parent->api_ctx, NI_DEVICE_TYPE_SCALER);
    if (retval < 0) {
      GST_ERROR_OBJECT (trans, "Open scale session error");
      ni_device_session_close (&parent->api_ctx, 1, NI_DEVICE_TYPE_SCALER);
      ni_device_session_context_clear (&parent->api_ctx);
      return GST_FLOW_ERROR;
    } else {
      GST_DEBUG_OBJECT (trans, "XCoder %s.%d (inst: %d) opened successfully",
          parent->api_ctx.dev_xcoder_name, parent->api_ctx.hw_id,
          parent->api_ctx.session_id);
    }

    if (self->auto_select) {
      if (parent->out_width <= 540 || parent->out_height <= 540) {
        self->params.filterblit = 1;
      } else {
        self->params.filterblit = 2;
      }
    }

    if (self->params.filterblit) {
      retval = ni_scaler_set_params (&parent->api_ctx, &(self->params));
      if (retval < 0) {
        GST_ERROR_OBJECT (trans, "Scale set filterblit fail");
        return GST_FLOW_ERROR;
      }
    }

    memset (&self->api_dst_frame, 0, sizeof (ni_session_data_io_t));

    options = NI_SCALER_FLAG_IO | NI_SCALER_FLAG_PC;
    if (parent->api_ctx.isP2P) {
      options |= NI_SCALER_FLAG_P2;
    }

    if (parent->api_ctx.isP2P) {
      pool_size = 1;
    }

    niPixFmt = convertGstVideoFormatToNIPix (parent->out_fmt);
    gc620_pixfmt = convertNIPixToGC620Format (niPixFmt);

    /* Allocate a pool of frames by the scaler */
    /* *INDENT-OFF* */
    retval = ni_device_alloc_frame (&parent->api_ctx,
        NI_ALIGN (parent->out_width, 2),
        NI_ALIGN (parent->out_height, 2),
        gc620_pixfmt,
        options,
        0,                      // rec width
        0,                      // rec height
        0,                      // rec X pos
        0,                      // rec Y pos
        pool_size,              // rgba color/pool size
        0,                      // frame index
        NI_DEVICE_TYPE_SCALER);
    /* *INDENT-ON* */
    if (retval < 0) {
      GST_ERROR_OBJECT (trans, "Init frame pool error");
      ni_device_session_context_clear (&parent->api_ctx);
      return GST_FLOW_ERROR;
    }

    parent->initialized = TRUE;
  }

  retval = ni_frame_buffer_alloc_hwenc (&p_session_data->data.frame,
      parent->out_width, parent->out_height, 0);
  if (retval != NI_RETCODE_SUCCESS) {
    GST_ERROR_OBJECT (trans, "Can't assign input frame %d", retval);
    return GST_FLOW_ERROR;
  }

  niPixFmt = convertGstVideoFormatToNIPix (parent->in_fmt);
  gc620_pixfmt = convertNIPixToGC620Format (niPixFmt);

  options = 0;
  options |= (frameSurface1->encoding_type == 2) ? NI_SCALER_FLAG_CMP : 0;
  if (self->in_color_matrix && (strcmp (self->in_color_matrix, "bt2020") == 0)) {
    options |= NI_SCALER_FLAG_CS;
  }

  /*
   * Allocate device input frame. This call won't actually allocate a frame,
   * but sends the incoming hardware frame index to the scaler manager
   */
  /* *INDENT-OFF* */
  retval = ni_device_alloc_frame (&parent->api_ctx,
      NI_ALIGN (parent->in_width, 2),
      NI_ALIGN (parent->in_height, 2),
      gc620_pixfmt,
      options,
      0,
      0,
      0,
      0,
      0,
      frameSurface1->ui16FrameIdx,
      NI_DEVICE_TYPE_SCALER);
  /* *INDENT-ON* */
  if (retval != NI_RETCODE_SUCCESS) {
    GST_ERROR_OBJECT (trans, "Can't allocate device output frame %d", retval);
    return GST_FLOW_ERROR;
  }

  niPixFmt = convertGstVideoFormatToNIPix (parent->out_fmt);
  gc620_pixfmt = convertNIPixToGC620Format (niPixFmt);
  options = NI_SCALER_FLAG_IO;
  if (self->out_color_matrix && strcmp (self->out_color_matrix, "bt2020") == 0) {
    options |= NI_SCALER_FLAG_CS;
  }

  /* Allocate hardware device destination frame. This acquires a frame from the pool */
  retval = ni_device_alloc_frame (&parent->api_ctx,
      NI_ALIGN (parent->out_width, 2),
      NI_ALIGN (parent->out_height, 2),
      gc620_pixfmt, options, 0, 0, 0, 0, 0, -1, NI_DEVICE_TYPE_SCALER);
  if (retval != NI_RETCODE_SUCCESS) {
    GST_ERROR_OBJECT (trans, "Can't allocate device output frame %d", retval);
    return GST_FLOW_ERROR;
  }

  /* Set the new frame index */
  retval = ni_device_session_read_hwdesc (&parent->api_ctx, p_session_data,
      NI_DEVICE_TYPE_SCALER);
  if (retval != NI_RETCODE_SUCCESS) {
    GST_ERROR_OBJECT (trans, "Can't acquire output frame %d", retval);
    return GST_FLOW_ERROR;
  }

  new_frame_surface =
      (niFrameSurface1_t *) p_session_data->data.frame.p_data[3];
  new_frame_surface->dma_buf_fd = 0;
  new_frame_surface->ui32nodeAddress = 0;
  new_frame_surface->ui16width = parent->out_width;
  new_frame_surface->ui16height = parent->out_height;

  gst_set_bit_depth_and_encoding_type (&new_frame_surface->bit_depth,
      &new_frame_surface->encoding_type, parent->out_fmt);

  GstNiFrameContext *hwFrame =
      gst_ni_hw_frame_context_new (&parent->api_ctx, new_frame_surface,
      parent->api_ctx.hw_id);
  gst_buffer_add_ni_hwframe_meta (outbuf, hwFrame);
  gst_ni_hw_frame_context_unref (hwFrame);
  ni_frame_buffer_free (&p_session_data->data.frame);

  return GST_FLOW_OK;
}

static void
gst_niquadrascale_class_init (GstNiQuadraScaleClass * klass)
{
  GObjectClass *gobject_class = G_OBJECT_CLASS (klass);
  GstElementClass *element_class = GST_ELEMENT_CLASS (klass);
  GstBaseTransformClass *trans_class = GST_BASE_TRANSFORM_CLASS (klass);

  gobject_class->set_property = gst_niquadrascale_set_property;
  gobject_class->get_property = gst_niquadrascale_get_property;
  gobject_class->finalize = gst_niquadrascale_finalize;

  g_object_class_install_property (gobject_class, PROP_FORMAT,
      g_param_spec_string ("format", "Format",
          "Pixel format of the image output",
          NULL,
          G_PARAM_CONSTRUCT | G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS));
  g_object_class_install_property (gobject_class, PROP_P2P,
      g_param_spec_boolean ("is-p2p", "Is-p2p",
          "enable p2p transfer",
          FALSE,
          G_PARAM_CONSTRUCT | G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS));
  g_object_class_install_property (gobject_class, PROP_FILTER_BLIT,
      g_param_spec_int ("filterblit", "Filter_blit",
          "filterblit enable", 0, 2, 0,
          G_PARAM_CONSTRUCT | G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS));
  g_object_class_install_property (gobject_class, PROP_AUTO_SELECT,
      g_param_spec_boolean ("autoselect", "AutoSelect",
          "auto select filterblit mode according to resolution",
          FALSE,
          G_PARAM_CONSTRUCT | G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS));
  g_object_class_install_property (gobject_class, PROP_FORCE_DIVISIBLE_BY,
      g_param_spec_int ("divisible-by", "divisible_by",
          "enforce that the output resolution is divisible by a defined integer when force_original_aspect_ratio is used",
          1, 256, 1,
          G_PARAM_CONSTRUCT | G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS));
  g_object_class_install_property (gobject_class,
      PROP_FORCE_ORIGINAL_ASPECT_RATIO,
      g_param_spec_string ("original-aspect-ratio",
          "Force_original_aspect_ratio",
          "Enable decreasing or increasing output video width or height keep the original aspect ratio",
          "disable",
          G_PARAM_CONSTRUCT | G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS));
  g_object_class_install_property (gobject_class, PROP_IN_COLOR_MATRIX,
      g_param_spec_string ("in-color-matrix",
          "In-Color-Matrix",
          "set input YCbCr type (bt709, bt2020)",
          NULL,
          G_PARAM_CONSTRUCT | G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS));
  g_object_class_install_property (gobject_class,
      PROP_OUT_COLOR_MATRIX,
      g_param_spec_string ("out-color-matrix",
          "Out-Color-Matrix",
          "set output YCbCr type (bt709, bt2020)",
          NULL,
          G_PARAM_CONSTRUCT | G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS));

  gst_element_class_add_static_pad_template (element_class, &src_factory);
  gst_element_class_add_static_pad_template (element_class, &sink_factory);

  gst_element_class_set_static_metadata (element_class,
      "NETINT Quadra SCALE filter", "Filter/Effect/Video/NIScale",
      "Scale Netint Quadra", "Minglong Zhang<Minglong.Zhang@netint.cn>");

  trans_class->fixate_caps = gst_niquadrascale_fixate_caps;
  trans_class->transform = gst_niquadrascale_transform;
}

static void
gst_niquadrascale_init (GstNiQuadraScale * self)
{
  self->is_p2p = FALSE;
  self->auto_select = FALSE;
  self->params.filterblit = 0;
  self->force_ori_aspect_ratio = 0;
}

gboolean
gst_niquadrascale_register (GstPlugin * plugin)
{
  return gst_element_register (plugin, "niquadrascale",
      GST_RANK_NONE, GST_TYPE_NIQUADRASCALE);
}
