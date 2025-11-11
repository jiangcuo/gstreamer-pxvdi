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
* SECTION:element-niquadrah264dec
* @title: niquadrah264dec
*
* NETINT QUADRA VPU H.264 video decoder
*
* ## Example launch line
* ```
* gst-launch-1.0 filesrc location=/path/to/H264/file ! parsebin ! niquadrah264dec ! videoconvert ! autovideosink
* ```
*
*/

#include "gstniquadrah264dec.h"

GST_DEBUG_CATEGORY_EXTERN (gst_niquadrah264dec_debug);
#define GST_CAT_DEFAULT gst_niquadrah264dec_debug

static GstStaticPadTemplate sink_factory = GST_STATIC_PAD_TEMPLATE ("sink",
    GST_PAD_SINK,
    GST_PAD_ALWAYS,
    GST_STATIC_CAPS ("video/x-h264, "
        "width = (int) [ 144, 8192 ], height = (int) [ 144, 8192 ], "
        "stream-format = (string) byte-stream , alignment = (string) au")
    );

#define gst_niquadrah264dec_parent_class parent_class
G_DEFINE_TYPE (GstNiquadraH264Dec, gst_niquadrah264dec, GST_TYPE_NIQUADRADEC);

enum
{
  PROP_USER_DATA_SEI_PASSTHRU = GST_NIQUADRA_DEC_PROP_MAX,
  PROP_CUSTOM_SEI_PASSTHRU,
  PROP_LOW_DELAY,
};

#define PROP_CUSTOM_SEI_PASSTHRU_DEFAULT -1

static gboolean
gst_niquadrah264dec_configure (GstNiquadraDec * decoder)
{
  GstNiquadraH264Dec *h264dec = GST_NIQUADRAH264DEC (decoder);
  decoder->enable_user_data_sei_passthru = h264dec->user_data_sei_passthru;
  decoder->custom_sei_type = h264dec->custom_sei_passthru;
  decoder->low_delay = h264dec->low_delay;
  decoder->codec_format = NI_CODEC_FORMAT_H264;
  return TRUE;
}

static void
gst_niquadradec_h264_set_property (GObject * object, guint prop_id,
    const GValue * value, GParamSpec * pspec)
{
  GstNiquadraH264Dec *thiz = GST_NIQUADRAH264DEC (object);

  if (gst_niquadradec_set_common_property (object, prop_id, value, pspec))
    return;

  GST_OBJECT_LOCK (thiz);

  switch (prop_id) {
    case PROP_USER_DATA_SEI_PASSTHRU:
      thiz->user_data_sei_passthru = g_value_get_boolean (value);
      break;
    case PROP_CUSTOM_SEI_PASSTHRU:
      thiz->custom_sei_passthru = g_value_get_int (value);
      break;
    case PROP_LOW_DELAY:
      thiz->low_delay = g_value_get_boolean (value);
      break;
    default:
      G_OBJECT_WARN_INVALID_PROPERTY_ID (object, prop_id, pspec);
      break;
  }
  GST_OBJECT_UNLOCK (thiz);
}

static void
gst_niquadradec_h264_get_property (GObject * object, guint prop_id,
    GValue * value, GParamSpec * pspec)
{
  GstNiquadraH264Dec *thiz = GST_NIQUADRAH264DEC (object);

  if (gst_niquadradec_get_common_property (object, prop_id, value, pspec))
    return;

  GST_OBJECT_LOCK (thiz);
  switch (prop_id) {
    case PROP_USER_DATA_SEI_PASSTHRU:
      g_value_set_boolean (value, thiz->user_data_sei_passthru);
      break;
    case PROP_CUSTOM_SEI_PASSTHRU:
      g_value_set_int (value, thiz->custom_sei_passthru);
      break;
    case PROP_LOW_DELAY:
      g_value_set_boolean (value, thiz->low_delay);
      break;
    default:
      G_OBJECT_WARN_INVALID_PROPERTY_ID (object, prop_id, pspec);
      break;
  }
  GST_OBJECT_UNLOCK (thiz);
}

static void
gst_niquadrah264dec_class_init (GstNiquadraH264DecClass * klass)
{
  GObjectClass *gobject_class;
  GstElementClass *element_class;
  GstNiquadraDecClass *decoder_class;

  gobject_class = G_OBJECT_CLASS (klass);
  element_class = GST_ELEMENT_CLASS (klass);
  decoder_class = GST_NIQUADRADEC_CLASS (klass);

  gobject_class->set_property = gst_niquadradec_h264_set_property;
  gobject_class->get_property = gst_niquadradec_h264_get_property;

  decoder_class->configure = GST_DEBUG_FUNCPTR (gst_niquadrah264dec_configure);

  gst_niquadradec_install_common_properties (decoder_class);

  g_object_class_install_property (gobject_class, PROP_USER_DATA_SEI_PASSTHRU,
      g_param_spec_boolean ("user-data-sei-passthru",
          "USER-DATA-SEI-PASSTHRU",
          "Enable user data unregistered SEI passthrough.",
          FALSE, G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS));

  g_object_class_install_property (gobject_class, PROP_CUSTOM_SEI_PASSTHRU,
      g_param_spec_int ("custom-sei-passthru",
          "CUSTOM-SEI-PASSTHRU",
          "Specify a custom SEI type to passthrough.", -1,
          254,
          PROP_CUSTOM_SEI_PASSTHRU_DEFAULT,
          G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS));

  g_object_class_install_property (gobject_class, PROP_LOW_DELAY,
      g_param_spec_boolean ("low-delay",
          "LOW-DELAY",
          "Enable low delay decoding mode for 1 in, 1 out decoding sequence. set 1 \"\n"
          "     \"to enable low delay mode. Should be used only for streams that are in \"\n"
          "     \"sequence",
          FALSE, G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS));

  gst_element_class_set_static_metadata (element_class,
      "NETINT Quadra H264 decoder",
      "Codec/Decoder/Video/Hardware",
      "H264 video encoder based on NetInt libxcoder SDK",
      "Simon Shi <simon.shi@netint.cn>");

  gst_element_class_add_static_pad_template (element_class, &sink_factory);
}

static void
gst_niquadrah264dec_init (GstNiquadraH264Dec * thiz)
{
  thiz->user_data_sei_passthru = FALSE;
  thiz->custom_sei_passthru = -1;
  thiz->low_delay = FALSE;
}
