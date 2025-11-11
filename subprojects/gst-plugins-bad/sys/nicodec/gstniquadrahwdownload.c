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
* SECTION:element-niquadrahwdownload
* @title: niquadrahwdownload
*
* NETINT QUADRA VPU download filter: download hardware frame (HW frame) from QUADRA VPU,
* and outputs software frame (SW frame)
*
* ## Example launch line
*|[
* gst-launch-1.0 videotestsrc ! niquadrahwupload ! niquadrahwdownload ! videoconvert ! autovideosink
* gst-launch-1.0 filesrc location=/path/to/h264/file ! parsebin ! niquadrah264dec xcoder-params="out=hw" ! niquadrahwdownload ! niquadrah265enc ! fakesink
* ]|
*/

#ifdef HAVE_CONFIG_H
#  include "config.h"
#endif

#include <gst/gst.h>
#include <gst/video/video.h>
#include "niquadra.h"
#include "ni_device_api.h"
#include "gstniquadrahwframe.h"
#include "gstniquadrautils.h"

typedef struct _GstNiQuadraHWDownload
{
  GstElement element;

  GstPad *sinkpad, *srcpad;

  gint width, height;
  gboolean pass_mode;

  GstVideoInfo info;

  int last_width, last_height;
} GstNiQuadraHWDownload;

typedef struct _GstNiQuadraHWDownloadClass
{
  GstElementClass parent_class;
} GstNiQuadraHWDownloadClass;

#define GST_TYPE_NIQUADRAHWDOWNLOAD \
  (gst_niquadrahwdownload_get_type())
#define GST_NIQUADRAHWDOWNLOAD(obj) \
  (G_TYPE_CHECK_INSTANCE_CAST((obj),GST_TYPE_NIQUADRAHWDOWNLOAD,GstNiQuadraHWDownload))
#define GST_NIQUADRAHWDOWNLOAD_CLASS(klass) \
  (G_TYPE_CHECK_CLASS_CAST((klass),GST_TYPE_NIQUADRAHWDOWNLOAD,GstNiQuadraHWDownload))
#define GST_IS_NIQUADRAHWDOWNLOAD(obj) \
  (G_TYPE_CHECK_INSTANCE_TYPE((obj),GST_TYPE_NIQUADRAHWDOWNLOAD))
#define GST_IS_NIQUADRAHWDOWNLOAD_CLASS(klass) \
  (G_TYPE_CHECK_CLASS_TYPE((klass),GST_TYPE_NIQUADRAHWDOWNLOAD))

GType gst_niquadrahwdownload_get_type (void);

G_DEFINE_TYPE (GstNiQuadraHWDownload, gst_niquadrahwdownload, GST_TYPE_ELEMENT);

static GstStaticPadTemplate src_factory = GST_STATIC_PAD_TEMPLATE ("src",
    GST_PAD_SRC,
    GST_PAD_ALWAYS,
    GST_STATIC_CAPS (GST_VIDEO_CAPS_MAKE
        ("{ I420, YUY2, UYVY, NV12, ARGB, RGBA, ABGR, BGRA, I420_10LE, P010_10LE, NV16, BGRx, NV12_10LE32 }"))
    );

static GstStaticPadTemplate sink_factory = GST_STATIC_PAD_TEMPLATE ("sink",
    GST_PAD_SINK,
    GST_PAD_ALWAYS,
    GST_STATIC_CAPS (GST_VIDEO_CAPS_MAKE
        ("{ I420, YUY2, UYVY, NV12, ARGB, RGBA, ABGR, BGRA, I420_10LE, P010_10LE, NV16, BGRx, NV12_10LE32 }"))
    );

static GstFlowReturn gst_niquadra_hw_download_chain (GstPad * pad,
    GstObject * parent, GstBuffer * inbuf);

static gboolean
gst_niquadra_hw_download_sink_setcaps (GstPad * pad, GstObject * parent,
    GstCaps * caps)
{
  GstNiQuadraHWDownload *filter = GST_NIQUADRAHWDOWNLOAD (parent);
  GstStructure *structure = gst_caps_get_structure (caps, 0);
  GstCaps *src_caps;
  gboolean ret;

  if (!gst_structure_get_int (structure, "width", &filter->width))
    return FALSE;
  if (!gst_structure_get_int (structure, "height", &filter->height))
    return FALSE;

  if (!gst_video_info_from_caps (&filter->info, caps))
    return FALSE;

  src_caps = gst_caps_copy (caps);
  GstStructure *str = gst_caps_get_structure (src_caps, 0);
  if (gst_structure_has_field (str, "hw_pix_fmt")) {
    gst_structure_remove_field (str, "hw_pix_fmt");
    filter->pass_mode = FALSE;
  } else {
    filter->pass_mode = TRUE;
  }

  ret = gst_pad_set_caps (filter->srcpad, src_caps);
  gst_caps_unref (src_caps);

  return ret;
}

static gboolean
gst_niquadra_hw_download_sink_event (GstPad * pad, GstObject * parent,
    GstEvent * event)
{
  GstNiQuadraHWDownload *filter = GST_NIQUADRAHWDOWNLOAD (parent);
  gboolean ret = FALSE;

  switch (GST_EVENT_TYPE (event)) {
    case GST_EVENT_CAPS:
    {
      GstCaps *caps;

      gst_event_parse_caps (event, &caps);
      ret = gst_niquadra_hw_download_sink_setcaps (pad, parent, caps);
      gst_event_unref (event);
      break;
    }
    default:
    {
      ret = gst_pad_push_event (filter->srcpad, event);
      break;
    }
  }

  return ret;
}

static void
gst_niquadrahwdownload_init (GstNiQuadraHWDownload * filter)
{
  filter->sinkpad = gst_pad_new_from_static_template (&sink_factory, "sink");
  gst_pad_set_event_function (filter->sinkpad,
      gst_niquadra_hw_download_sink_event);
  gst_pad_set_chain_function (filter->sinkpad, gst_niquadra_hw_download_chain);
  gst_element_add_pad (GST_ELEMENT (filter), filter->sinkpad);

  filter->srcpad = gst_pad_new_from_static_template (&src_factory, "src");
  gst_element_add_pad (GST_ELEMENT (filter), filter->srcpad);

  gst_video_info_init (&filter->info);
  filter->last_width = -1;
  filter->last_height = -1;
  filter->pass_mode = FALSE;
}

static void
gst_niquadrahwdownload_dispose (GObject * obj)
{
  G_OBJECT_CLASS (gst_niquadrahwdownload_parent_class)->dispose (obj);
}

static GstFlowReturn
gst_niquadra_hw_download_chain (GstPad * pad, GstObject * parent,
    GstBuffer * inbuf)
{
  GstNiQuadraHWDownload *filter = GST_NIQUADRAHWDOWNLOAD (parent);
  GstBuffer *outbuf = NULL;
  GstFlowReturn flow_ret = GST_FLOW_OK;
  ni_session_data_io_t o_output;
  ni_session_data_io_t *p_session_data = &o_output;
  ni_session_context_t *p_session;
  int retval = 0;

  // If input frame is hwframe, don't need to upload it.
  if (filter->pass_mode) {
    flow_ret = gst_pad_push (filter->srcpad, inbuf);
    return flow_ret;
  }

  memset (&o_output, 0, sizeof (ni_session_data_io_t));

  outbuf = gst_buffer_new_and_alloc (filter->info.size);
  if (outbuf == NULL) {
    gst_buffer_unref (inbuf);
    return GST_FLOW_ERROR;
  }
  gst_buffer_memset (outbuf, 0, 0, filter->info.size);


  GstNiHWFrameMeta *hwFrameMeta =
      (GstNiHWFrameMeta *) gst_buffer_get_meta (inbuf,
      GST_NI_HWFRAME_META_API_TYPE);
  if (hwFrameMeta == NULL) {
    GST_ERROR_OBJECT (filter,
        "Impossible to convert between the formats supported by the filter");
    gst_buffer_unref (inbuf);
    g_free (outbuf);
    return GST_FLOW_ERROR;
  }

  niFrameSurface1_t *frameSurface1;
  frameSurface1 = hwFrameMeta->p_frame_ctx->ni_surface;
  p_session = hwFrameMeta->p_frame_ctx->p_session;

  GstVideoFrame vframe;
  gst_video_frame_map (&vframe, &filter->info, outbuf, GST_MAP_WRITE);

  ni_pix_fmt_t pix_fmt =
      convertGstVideoFormatToNIPix (vframe.info.finfo->format);

  retval = ni_frame_buffer_alloc_dl (&(p_session_data->data.frame),
      filter->width, filter->height, pix_fmt);
  if (retval != NI_RETCODE_SUCCESS) {
    GST_ERROR_OBJECT (filter, "Alloc hw error\n");
    gst_buffer_unref (inbuf);
    g_free (outbuf);
    return GST_FLOW_ERROR;
  }

  p_session->is_auto_dl = false;
  retval = ni_device_session_hwdl (p_session, p_session_data, frameSurface1);
  if (retval <= 0) {
    GST_ERROR_OBJECT (filter, "failed to retrieve frame\n");
    gst_buffer_unref (inbuf);
    g_free (outbuf);
    ni_frame_buffer_free (&o_output.data.frame);
    return GST_FLOW_ERROR;
  }

  copy_ni_to_gst_frame (&p_session_data->data.frame, &vframe, pix_fmt);
  ni_frame_buffer_free (&p_session_data->data.frame);
  gst_video_frame_unmap (&vframe);

  outbuf = gst_buffer_make_writable (outbuf);
  gst_buffer_copy_into (outbuf, inbuf,
      GST_BUFFER_COPY_TIMESTAMPS | GST_BUFFER_COPY_META, 0, -1);
  gst_buffer_unref (inbuf);
  flow_ret = gst_pad_push (filter->srcpad, outbuf);

  return flow_ret;
}

static void
gst_niquadrahwdownload_class_init (GstNiQuadraHWDownloadClass * klass)
{
  GObjectClass *gobject_class = (GObjectClass *) klass;
  GstElementClass *element_class = GST_ELEMENT_CLASS (klass);

  gst_element_class_add_static_pad_template (element_class, &src_factory);
  gst_element_class_add_static_pad_template (element_class, &sink_factory);

  gst_element_class_set_static_metadata (element_class,
      "NETINT Quadra HWDOWNLOAD filter", "Filter/Effect/Video/HWDownload",
      "Download Netint Quadra HW AVFrame to SW",
      "Simon Shi<simon.shi@netint.cn>");

  gobject_class->dispose = gst_niquadrahwdownload_dispose;
}

gboolean
gst_niquadrahwdownload_register (GstPlugin * plugin)
{
  return gst_element_register (plugin, "niquadrahwdownload",
      GST_RANK_NONE, GST_TYPE_NIQUADRAHWDOWNLOAD);
}
