/* GStreamer
 * Copyright (C) <1999> Erik Walthinsen <omega@cse.ogi.edu>
 * Copyright (C) <2003> David Schleef <ds@schleef.org>
 * Copyright (C) <2006> Julien Moutte <julien@moutte.net>
 * Copyright (C) <2006> Zeeshan Ali <zeeshan.ali@nokia.com>
 * Copyright (C) <2006-2008> Tim-Philipp Müller <tim centricular net>
 * Copyright (C) <2009> Young-Ho Cha <ganadist@gmail.com>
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
#include <config.h>
#endif

#include <gst/video/video.h>
#include <gst/video/gstvideometa.h>

#include "gstbasetextoverlay.h"
#include "gsttextoverlay.h"
#include "gsttimeoverlay.h"
#include "gstclockoverlay.h"
#include "gsttextrender.h"
#include <string.h>
#include <math.h>

/* FIXME:
 *  - use proper strides and offset for I420
 *  - if text is wider than the video picture, it does not get
 *    clipped properly during blitting (if wrapping is disabled)
 */

#define DEFAULT_PROP_TEXT 	""
#define DEFAULT_PROP_SHADING	FALSE
#define DEFAULT_PROP_VALIGNMENT	GST_BASE_TEXT_OVERLAY_VALIGN_BASELINE
#define DEFAULT_PROP_HALIGNMENT	GST_BASE_TEXT_OVERLAY_HALIGN_CENTER
#define DEFAULT_PROP_XPAD	25
#define DEFAULT_PROP_YPAD	25
#define DEFAULT_PROP_DELTAX	0
#define DEFAULT_PROP_DELTAY	0
#define DEFAULT_PROP_XPOS       0.5
#define DEFAULT_PROP_YPOS       0.5
#define DEFAULT_PROP_WRAP_MODE  GST_BASE_TEXT_OVERLAY_WRAP_MODE_WORD_CHAR
#define DEFAULT_PROP_FONT_DESC	""
#define DEFAULT_PROP_SILENT	FALSE
#define DEFAULT_PROP_LINE_ALIGNMENT GST_BASE_TEXT_OVERLAY_LINE_ALIGN_CENTER
#define DEFAULT_PROP_WAIT_TEXT	TRUE
#define DEFAULT_PROP_AUTO_ADJUST_SIZE TRUE
#define DEFAULT_PROP_VERTICAL_RENDER  FALSE
#define DEFAULT_PROP_SCALE_MODE GST_BASE_TEXT_OVERLAY_SCALE_MODE_NONE
#define DEFAULT_PROP_SCALE_PAR_N 1
#define DEFAULT_PROP_SCALE_PAR_D 1
#define DEFAULT_PROP_DRAW_SHADOW TRUE
#define DEFAULT_PROP_DRAW_OUTLINE TRUE
#define DEFAULT_PROP_COLOR      0xffffffff
#define DEFAULT_PROP_OUTLINE_COLOR 0xff000000
#define DEFAULT_PROP_SHADING_VALUE    80
#define DEFAULT_PROP_TEXT_X 0
#define DEFAULT_PROP_TEXT_Y 0
#define DEFAULT_PROP_TEXT_WIDTH 1
#define DEFAULT_PROP_TEXT_HEIGHT 1
#define DEFAULT_PROP_ALT_RENDER FALSE

#define MINIMUM_OUTLINE_OFFSET 1.0
#define DEFAULT_SCALE_BASIS    640

enum
{
  PROP_0,
  PROP_TEXT,
  PROP_SHADING,
  PROP_SHADING_VALUE,
  PROP_HALIGNMENT,
  PROP_VALIGNMENT,
  PROP_XPAD,
  PROP_YPAD,
  PROP_DELTAX,
  PROP_DELTAY,
  PROP_XPOS,
  PROP_YPOS,
  PROP_X_ABSOLUTE,
  PROP_Y_ABSOLUTE,
  PROP_WRAP_MODE,
  PROP_FONT_DESC,
  PROP_SILENT,
  PROP_LINE_ALIGNMENT,
  PROP_WAIT_TEXT,
  PROP_AUTO_ADJUST_SIZE,
  PROP_VERTICAL_RENDER,
  PROP_SCALE_MODE,
  PROP_SCALE_PAR,
  PROP_COLOR,
  PROP_DRAW_SHADOW,
  PROP_DRAW_OUTLINE,
  PROP_OUTLINE_COLOR,
  PROP_TEXT_X,
  PROP_TEXT_Y,
  PROP_TEXT_WIDTH,
  PROP_TEXT_HEIGHT,
  PROP_ALT_RENDER,
  PROP_LAST
};

GST_DEBUG_CATEGORY_STATIC (base_text_overlay_debug);
#define GST_CAT_DEFAULT base_text_overlay_debug

#define VIDEO_FORMATS GST_VIDEO_OVERLAY_COMPOSITION_BLEND_FORMATS

#define BASE_TEXT_OVERLAY_CAPS GST_VIDEO_CAPS_MAKE (VIDEO_FORMATS)

#define BASE_TEXT_OVERLAY_ALL_CAPS BASE_TEXT_OVERLAY_CAPS ";" \
    GST_VIDEO_CAPS_MAKE_WITH_FEATURES ("ANY", GST_VIDEO_FORMATS_ALL)

static GstStaticCaps sw_template_caps =
GST_STATIC_CAPS (BASE_TEXT_OVERLAY_CAPS);

static GstStaticPadTemplate src_template_factory =
GST_STATIC_PAD_TEMPLATE ("src",
    GST_PAD_SRC,
    GST_PAD_ALWAYS,
    GST_STATIC_CAPS (BASE_TEXT_OVERLAY_ALL_CAPS)
    );

static GstStaticPadTemplate video_sink_template_factory =
GST_STATIC_PAD_TEMPLATE ("video_sink",
    GST_PAD_SINK,
    GST_PAD_ALWAYS,
    GST_STATIC_CAPS (BASE_TEXT_OVERLAY_ALL_CAPS)
    );

#define GST_TYPE_BASE_TEXT_OVERLAY_VALIGN (gst_base_text_overlay_valign_get_type())
static GType
gst_base_text_overlay_valign_get_type (void)
{
  static GType base_text_overlay_valign_type = 0;
  static const GEnumValue base_text_overlay_valign[] = {
    {GST_BASE_TEXT_OVERLAY_VALIGN_BASELINE, "baseline", "baseline"},
    {GST_BASE_TEXT_OVERLAY_VALIGN_BOTTOM, "bottom", "bottom"},
    {GST_BASE_TEXT_OVERLAY_VALIGN_TOP, "top", "top"},
    {GST_BASE_TEXT_OVERLAY_VALIGN_POS, "position",
        "Absolute position clamped to canvas"},
    {GST_BASE_TEXT_OVERLAY_VALIGN_CENTER, "center", "center"},
    {GST_BASE_TEXT_OVERLAY_VALIGN_ABSOLUTE, "absolute", "Absolute position"},
    {0, NULL, NULL},
  };

  if (!base_text_overlay_valign_type) {
    base_text_overlay_valign_type =
        g_enum_register_static ("GstBaseTextOverlayVAlign",
        base_text_overlay_valign);
  }
  return base_text_overlay_valign_type;
}

#define GST_TYPE_BASE_TEXT_OVERLAY_HALIGN (gst_base_text_overlay_halign_get_type())
static GType
gst_base_text_overlay_halign_get_type (void)
{
  static GType base_text_overlay_halign_type = 0;
  static const GEnumValue base_text_overlay_halign[] = {
    {GST_BASE_TEXT_OVERLAY_HALIGN_LEFT, "left", "left"},
    {GST_BASE_TEXT_OVERLAY_HALIGN_CENTER, "center", "center"},
    {GST_BASE_TEXT_OVERLAY_HALIGN_RIGHT, "right", "right"},
    {GST_BASE_TEXT_OVERLAY_HALIGN_POS, "position",
        "Absolute position clamped to canvas"},
    {GST_BASE_TEXT_OVERLAY_HALIGN_ABSOLUTE, "absolute", "Absolute position"},
    {0, NULL, NULL},
  };

  if (!base_text_overlay_halign_type) {
    base_text_overlay_halign_type =
        g_enum_register_static ("GstBaseTextOverlayHAlign",
        base_text_overlay_halign);
  }
  return base_text_overlay_halign_type;
}


#define GST_TYPE_BASE_TEXT_OVERLAY_WRAP_MODE (gst_base_text_overlay_wrap_mode_get_type())
static GType
gst_base_text_overlay_wrap_mode_get_type (void)
{
  static GType base_text_overlay_wrap_mode_type = 0;
  static const GEnumValue base_text_overlay_wrap_mode[] = {
    {GST_BASE_TEXT_OVERLAY_WRAP_MODE_NONE, "none", "none"},
    {GST_BASE_TEXT_OVERLAY_WRAP_MODE_WORD, "word", "word"},
    {GST_BASE_TEXT_OVERLAY_WRAP_MODE_CHAR, "char", "char"},
    {GST_BASE_TEXT_OVERLAY_WRAP_MODE_WORD_CHAR, "wordchar", "wordchar"},
    {0, NULL, NULL},
  };

  if (!base_text_overlay_wrap_mode_type) {
    base_text_overlay_wrap_mode_type =
        g_enum_register_static ("GstBaseTextOverlayWrapMode",
        base_text_overlay_wrap_mode);
  }
  return base_text_overlay_wrap_mode_type;
}

#define GST_TYPE_BASE_TEXT_OVERLAY_LINE_ALIGN (gst_base_text_overlay_line_align_get_type())
static GType
gst_base_text_overlay_line_align_get_type (void)
{
  static GType base_text_overlay_line_align_type = 0;
  static const GEnumValue base_text_overlay_line_align[] = {
    {GST_BASE_TEXT_OVERLAY_LINE_ALIGN_LEFT, "left", "left"},
    {GST_BASE_TEXT_OVERLAY_LINE_ALIGN_CENTER, "center", "center"},
    {GST_BASE_TEXT_OVERLAY_LINE_ALIGN_RIGHT, "right", "right"},
    {0, NULL, NULL}
  };

  if (!base_text_overlay_line_align_type) {
    base_text_overlay_line_align_type =
        g_enum_register_static ("GstBaseTextOverlayLineAlign",
        base_text_overlay_line_align);
  }
  return base_text_overlay_line_align_type;
}

#define GST_TYPE_BASE_TEXT_OVERLAY_SCALE_MODE (gst_base_text_overlay_scale_mode_get_type())
static GType
gst_base_text_overlay_scale_mode_get_type (void)
{
  static GType base_text_overlay_scale_mode_type = 0;
  static const GEnumValue base_text_overlay_scale_mode[] = {
    {GST_BASE_TEXT_OVERLAY_SCALE_MODE_NONE, "none", "none"},
    {GST_BASE_TEXT_OVERLAY_SCALE_MODE_PAR, "par", "par"},
    {GST_BASE_TEXT_OVERLAY_SCALE_MODE_DISPLAY, "display", "display"},
    {GST_BASE_TEXT_OVERLAY_SCALE_MODE_USER, "user", "user"},
    {0, NULL, NULL}
  };

  if (!base_text_overlay_scale_mode_type) {
    base_text_overlay_scale_mode_type =
        g_enum_register_static ("GstBaseTextOverlayScaleMode",
        base_text_overlay_scale_mode);
  }
  return base_text_overlay_scale_mode_type;
}

#define GST_BASE_TEXT_OVERLAY_GET_LOCK(ov) (&GST_BASE_TEXT_OVERLAY (ov)->lock)
#define GST_BASE_TEXT_OVERLAY_GET_COND(ov) (&GST_BASE_TEXT_OVERLAY (ov)->cond)
#define GST_BASE_TEXT_OVERLAY_LOCK(ov)     (g_mutex_lock (GST_BASE_TEXT_OVERLAY_GET_LOCK (ov)))
#define GST_BASE_TEXT_OVERLAY_UNLOCK(ov)   (g_mutex_unlock (GST_BASE_TEXT_OVERLAY_GET_LOCK (ov)))
#define GST_BASE_TEXT_OVERLAY_WAIT(ov)     (g_cond_wait (GST_BASE_TEXT_OVERLAY_GET_COND (ov), GST_BASE_TEXT_OVERLAY_GET_LOCK (ov)))
#define GST_BASE_TEXT_OVERLAY_SIGNAL(ov)   (g_cond_signal (GST_BASE_TEXT_OVERLAY_GET_COND (ov)))
#define GST_BASE_TEXT_OVERLAY_BROADCAST(ov)(g_cond_broadcast (GST_BASE_TEXT_OVERLAY_GET_COND (ov)))

static GstElementClass *parent_class = NULL;
static void gst_base_text_overlay_class_init (GstBaseTextOverlayClass * klass);
static void gst_base_text_overlay_init (GstBaseTextOverlay * overlay,
    GstBaseTextOverlayClass * klass);

static GstStateChangeReturn gst_base_text_overlay_change_state (GstElement *
    element, GstStateChange transition);

static GstCaps *gst_base_text_overlay_get_videosink_caps (GstPad * pad,
    GstBaseTextOverlay * overlay, GstCaps * filter);
static GstCaps *gst_base_text_overlay_get_src_caps (GstPad * pad,
    GstBaseTextOverlay * overlay, GstCaps * filter);
static gboolean gst_base_text_overlay_setcaps (GstBaseTextOverlay * overlay,
    GstCaps * caps);
static gboolean gst_base_text_overlay_setcaps_txt (GstBaseTextOverlay * overlay,
    GstCaps * caps);
static gboolean gst_base_text_overlay_src_event (GstPad * pad,
    GstObject * parent, GstEvent * event);
static gboolean gst_base_text_overlay_src_query (GstPad * pad,
    GstObject * parent, GstQuery * query);

static gboolean gst_base_text_overlay_video_event (GstPad * pad,
    GstObject * parent, GstEvent * event);
static gboolean gst_base_text_overlay_video_query (GstPad * pad,
    GstObject * parent, GstQuery * query);
static GstFlowReturn gst_base_text_overlay_video_chain (GstPad * pad,
    GstObject * parent, GstBuffer * buffer);

static gboolean gst_base_text_overlay_text_event (GstPad * pad,
    GstObject * parent, GstEvent * event);
static GstFlowReturn gst_base_text_overlay_text_chain (GstPad * pad,
    GstObject * parent, GstBuffer * buffer);
static GstPadLinkReturn gst_base_text_overlay_text_pad_link (GstPad * pad,
    GstObject * parent, GstPad * peer);
static void gst_base_text_overlay_text_pad_unlink (GstPad * pad,
    GstObject * parent);
static void gst_base_text_overlay_pop_text (GstBaseTextOverlay * overlay);

static void gst_base_text_overlay_finalize (GObject * object);
static void gst_base_text_overlay_set_property (GObject * object, guint prop_id,
    const GValue * value, GParamSpec * pspec);
static void gst_base_text_overlay_get_property (GObject * object, guint prop_id,
    GValue * value, GParamSpec * pspec);

static void
gst_base_text_overlay_adjust_values_with_fontdesc (GstBaseTextOverlay * overlay,
    PangoFontDescription * desc);
static gboolean gst_base_text_overlay_can_handle_caps (GstCaps * incaps);

static void
gst_base_text_overlay_update_render_size (GstBaseTextOverlay * overlay);

GType
gst_base_text_overlay_get_type (void)
{
  static GType type = 0;

  if (g_once_init_enter ((gsize *) & type)) {
    static const GTypeInfo info = {
      sizeof (GstBaseTextOverlayClass),
      (GBaseInitFunc) NULL,
      NULL,
      (GClassInitFunc) gst_base_text_overlay_class_init,
      NULL,
      NULL,
      sizeof (GstBaseTextOverlay),
      0,
      (GInstanceInitFunc) gst_base_text_overlay_init,
    };

    g_once_init_leave ((gsize *) & type,
        g_type_register_static (GST_TYPE_ELEMENT, "GstBaseTextOverlay", &info,
            0));
  }

  return type;
}

static gchar *
gst_base_text_overlay_get_text (GstBaseTextOverlay * overlay,
    GstBuffer * video_frame)
{
  return g_strdup (overlay->default_text);
}

static void
gst_base_text_overlay_class_init (GstBaseTextOverlayClass * klass)
{
  GObjectClass *gobject_class;
  GstElementClass *gstelement_class;

  GST_DEBUG_CATEGORY_INIT (base_text_overlay_debug, "basetextoverlay", 0,
      "Base Text Overlay");

  gobject_class = (GObjectClass *) klass;
  gstelement_class = (GstElementClass *) klass;

  parent_class = g_type_class_peek_parent (klass);

  gobject_class->finalize = gst_base_text_overlay_finalize;
  gobject_class->set_property = gst_base_text_overlay_set_property;
  gobject_class->get_property = gst_base_text_overlay_get_property;

  gst_element_class_add_static_pad_template (gstelement_class,
      &src_template_factory);
  gst_element_class_add_static_pad_template (gstelement_class,
      &video_sink_template_factory);

  gstelement_class->change_state =
      GST_DEBUG_FUNCPTR (gst_base_text_overlay_change_state);

  klass->get_text = gst_base_text_overlay_get_text;

  g_object_class_install_property (G_OBJECT_CLASS (klass), PROP_TEXT,
      g_param_spec_string ("text", "text",
          "Text to be display.", DEFAULT_PROP_TEXT,
          G_PARAM_READWRITE | GST_PARAM_CONTROLLABLE | G_PARAM_STATIC_STRINGS));
  g_object_class_install_property (G_OBJECT_CLASS (klass), PROP_SHADING,
      g_param_spec_boolean ("shaded-background", "shaded background",
          "Whether to shade the background under the text area",
          DEFAULT_PROP_SHADING, G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS));
  g_object_class_install_property (G_OBJECT_CLASS (klass), PROP_SHADING_VALUE,
      g_param_spec_uint ("shading-value", "background shading value",
          "Shading value to apply if shaded-background is true", 1, 255,
          DEFAULT_PROP_SHADING_VALUE,
          G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS |
          GST_PARAM_DOC_SHOW_DEFAULT));
  g_object_class_install_property (G_OBJECT_CLASS (klass), PROP_VALIGNMENT,
      g_param_spec_enum ("valignment", "vertical alignment",
          "Vertical alignment of the text", GST_TYPE_BASE_TEXT_OVERLAY_VALIGN,
          DEFAULT_PROP_VALIGNMENT, G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS));
  g_object_class_install_property (G_OBJECT_CLASS (klass), PROP_HALIGNMENT,
      g_param_spec_enum ("halignment", "horizontal alignment",
          "Horizontal alignment of the text", GST_TYPE_BASE_TEXT_OVERLAY_HALIGN,
          DEFAULT_PROP_HALIGNMENT,
          G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS |
          GST_PARAM_DOC_SHOW_DEFAULT));
  g_object_class_install_property (G_OBJECT_CLASS (klass), PROP_XPAD,
      g_param_spec_int ("xpad", "horizontal paddding",
          "Horizontal paddding when using left/right alignment", 0, G_MAXINT,
          DEFAULT_PROP_XPAD, G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS));
  g_object_class_install_property (G_OBJECT_CLASS (klass), PROP_YPAD,
      g_param_spec_int ("ypad", "vertical padding",
          "Vertical padding when using top/bottom alignment", 0, G_MAXINT,
          DEFAULT_PROP_YPAD, G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS));
  g_object_class_install_property (G_OBJECT_CLASS (klass), PROP_DELTAX,
      g_param_spec_int ("deltax", "X position modifier",
          "Shift X position to the left or to the right. Unit is pixels.",
          G_MININT, G_MAXINT, DEFAULT_PROP_DELTAX,
          GST_PARAM_CONTROLLABLE | G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS));
  g_object_class_install_property (G_OBJECT_CLASS (klass), PROP_DELTAY,
      g_param_spec_int ("deltay", "Y position modifier",
          "Shift Y position up or down. Unit is pixels.", G_MININT, G_MAXINT,
          DEFAULT_PROP_DELTAY,
          GST_PARAM_CONTROLLABLE | G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS));

  /**
   * GstBaseTextOverlay:text-x:
   *
   * Resulting X position of font rendering.
   */
  g_object_class_install_property (G_OBJECT_CLASS (klass), PROP_TEXT_X,
      g_param_spec_int ("text-x", "horizontal position.",
          "Resulting X position of font rendering.", -G_MAXINT,
          G_MAXINT, DEFAULT_PROP_TEXT_X,
          G_PARAM_READABLE | G_PARAM_STATIC_STRINGS));

  /**
   * GstBaseTextOverlay:text-y:
   *
   * Resulting Y position of font rendering.
   */
  g_object_class_install_property (G_OBJECT_CLASS (klass), PROP_TEXT_Y,
      g_param_spec_int ("text-y", "vertical position",
          "Resulting Y position of font rendering.", -G_MAXINT,
          G_MAXINT, DEFAULT_PROP_TEXT_Y,
          G_PARAM_READABLE | G_PARAM_STATIC_STRINGS));

  /**
   * GstBaseTextOverlay:text-width:
   *
   * Resulting width of font rendering.
   */
  g_object_class_install_property (G_OBJECT_CLASS (klass), PROP_TEXT_WIDTH,
      g_param_spec_uint ("text-width", "width",
          "Resulting width of font rendering",
          0, G_MAXINT, DEFAULT_PROP_TEXT_WIDTH,
          G_PARAM_READABLE | G_PARAM_STATIC_STRINGS));

  /**
   * GstBaseTextOverlay:text-height:
   *
   * Resulting height of font rendering.
   */
  g_object_class_install_property (G_OBJECT_CLASS (klass), PROP_TEXT_HEIGHT,
      g_param_spec_uint ("text-height", "height",
          "Resulting height of font rendering", 0,
          G_MAXINT, DEFAULT_PROP_TEXT_HEIGHT,
          G_PARAM_READABLE | G_PARAM_STATIC_STRINGS));

  /**
   * GstBaseTextOverlay:xpos:
   *
   * Horizontal position of the rendered text when using positioned alignment.
   */
  g_object_class_install_property (G_OBJECT_CLASS (klass), PROP_XPOS,
      g_param_spec_double ("xpos", "horizontal position",
          "Horizontal position when using clamped position alignment", 0, 1.0,
          DEFAULT_PROP_XPOS,
          G_PARAM_READWRITE | GST_PARAM_CONTROLLABLE | G_PARAM_STATIC_STRINGS));
  /**
   * GstBaseTextOverlay:ypos:
   *
   * Vertical position of the rendered text when using positioned alignment.
   */
  g_object_class_install_property (G_OBJECT_CLASS (klass), PROP_YPOS,
      g_param_spec_double ("ypos", "vertical position",
          "Vertical position when using clamped position alignment", 0, 1.0,
          DEFAULT_PROP_YPOS,
          G_PARAM_READWRITE | GST_PARAM_CONTROLLABLE | G_PARAM_STATIC_STRINGS));

  /**
   * GstBaseTextOverlay:x-absolute:
   *
   * Horizontal position of the rendered text when using absolute alignment.
   *
   * Maps the text area to be exactly inside of video canvas for [0, 0] - [1, 1]:
   *
   * [0, 0]: Top-Lefts of video and text are aligned
   * [0.5, 0.5]: Centers are aligned
   * [1, 1]: Bottom-Rights are aligned
   *
   * Values beyond [0, 0] - [1, 1] place the text outside of the video canvas.
   *
   * Since: 1.8
   */
  g_object_class_install_property (G_OBJECT_CLASS (klass), PROP_X_ABSOLUTE,
      g_param_spec_double ("x-absolute", "horizontal position",
          "Horizontal position when using absolute alignment", -G_MAXDOUBLE,
          G_MAXDOUBLE, DEFAULT_PROP_XPOS,
          G_PARAM_READWRITE | GST_PARAM_CONTROLLABLE | G_PARAM_STATIC_STRINGS));
  /**
   * GstBaseTextOverlay:y-absolute:
   *
   * See x-absolute.
   *
   * Vertical position of the rendered text when using absolute alignment.
   *
   * Since: 1.8
   */
  g_object_class_install_property (G_OBJECT_CLASS (klass), PROP_Y_ABSOLUTE,
      g_param_spec_double ("y-absolute", "vertical position",
          "Vertical position when using absolute alignment", -G_MAXDOUBLE,
          G_MAXDOUBLE, DEFAULT_PROP_YPOS,
          G_PARAM_READWRITE | GST_PARAM_CONTROLLABLE | G_PARAM_STATIC_STRINGS));

  g_object_class_install_property (G_OBJECT_CLASS (klass), PROP_WRAP_MODE,
      g_param_spec_enum ("wrap-mode", "wrap mode",
          "Whether to wrap the text and if so how.",
          GST_TYPE_BASE_TEXT_OVERLAY_WRAP_MODE, DEFAULT_PROP_WRAP_MODE,
          G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS));
  g_object_class_install_property (G_OBJECT_CLASS (klass), PROP_FONT_DESC,
      g_param_spec_string ("font-desc", "font description",
          "Pango font description of font to be used for rendering. "
          "See documentation of pango_font_description_from_string "
          "for syntax.", DEFAULT_PROP_FONT_DESC,
          G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS));
  /**
   * GstBaseTextOverlay:color:
   *
   * Color of the rendered text.
   */
  g_object_class_install_property (G_OBJECT_CLASS (klass), PROP_COLOR,
      g_param_spec_uint ("color", "Color",
          "Color to use for text (big-endian ARGB).", 0, G_MAXUINT32,
          DEFAULT_PROP_COLOR,
          G_PARAM_READWRITE | GST_PARAM_CONTROLLABLE | G_PARAM_STATIC_STRINGS));
  /**
   * GstTextOverlay:outline-color:
   *
   * Color of the outline of the rendered text.
   */
  g_object_class_install_property (G_OBJECT_CLASS (klass), PROP_OUTLINE_COLOR,
      g_param_spec_uint ("outline-color", "Text Outline Color",
          "Color to use for outline the text (big-endian ARGB).", 0,
          G_MAXUINT32, DEFAULT_PROP_OUTLINE_COLOR,
          G_PARAM_READWRITE | GST_PARAM_CONTROLLABLE | G_PARAM_STATIC_STRINGS));

  /**
   * GstBaseTextOverlay:line-alignment:
   *
   * Alignment of text lines relative to each other (for multi-line text)
   */
  g_object_class_install_property (G_OBJECT_CLASS (klass), PROP_LINE_ALIGNMENT,
      g_param_spec_enum ("line-alignment", "line alignment",
          "Alignment of text lines relative to each other.",
          GST_TYPE_BASE_TEXT_OVERLAY_LINE_ALIGN, DEFAULT_PROP_LINE_ALIGNMENT,
          G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS));
  /**
   * GstBaseTextOverlay:silent:
   *
   * If set, no text is rendered. Useful to switch off text rendering
   * temporarily without removing the textoverlay element from the pipeline.
   */
  /* FIXME 0.11: rename to "visible" or "text-visible" or "render-text" */
  g_object_class_install_property (G_OBJECT_CLASS (klass), PROP_SILENT,
      g_param_spec_boolean ("silent", "silent",
          "Whether to render the text string",
          DEFAULT_PROP_SILENT,
          G_PARAM_READWRITE | GST_PARAM_CONTROLLABLE | G_PARAM_STATIC_STRINGS));
  /**
   * GstBaseTextOverlay:draw-shadow:
   *
   * If set, a text shadow is drawn.
   *
   * Since: 1.6
   */
  g_object_class_install_property (G_OBJECT_CLASS (klass), PROP_DRAW_SHADOW,
      g_param_spec_boolean ("draw-shadow", "draw-shadow",
          "Whether to draw shadow",
          DEFAULT_PROP_DRAW_SHADOW,
          G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS));
  /**
   * GstBaseTextOverlay:draw-outline:
   *
   * If set, an outline is drawn.
   *
   * Since: 1.6
   */
  g_object_class_install_property (G_OBJECT_CLASS (klass), PROP_DRAW_OUTLINE,
      g_param_spec_boolean ("draw-outline", "draw-outline",
          "Whether to draw outline",
          DEFAULT_PROP_DRAW_OUTLINE,
          G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS));
  /**
   * GstBaseTextOverlay:wait-text:
   *
   * If set, the video will block until a subtitle is received on the text pad.
   * If video and subtitles are sent in sync, like from the same demuxer, this
   * property should be set.
   */
  g_object_class_install_property (G_OBJECT_CLASS (klass), PROP_WAIT_TEXT,
      g_param_spec_boolean ("wait-text", "Wait Text",
          "Whether to wait for subtitles",
          DEFAULT_PROP_WAIT_TEXT, G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS));

  g_object_class_install_property (G_OBJECT_CLASS (klass),
      PROP_AUTO_ADJUST_SIZE, g_param_spec_boolean ("auto-resize", "auto resize",
          "Automatically adjust font size to screen-size.",
          DEFAULT_PROP_AUTO_ADJUST_SIZE,
          G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS));

  g_object_class_install_property (G_OBJECT_CLASS (klass), PROP_VERTICAL_RENDER,
      g_param_spec_boolean ("vertical-render", "vertical render",
          "Vertical Render.", DEFAULT_PROP_VERTICAL_RENDER,
          G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS));

  /**
   * GstBaseTextOverlay:scale-mode:
   *
   * Scale text to compensate for and avoid distortion by subsequent video scaling
   *
   * Since: 1.14
   */
  g_object_class_install_property (G_OBJECT_CLASS (klass), PROP_SCALE_MODE,
      g_param_spec_enum ("scale-mode", "scale mode",
          "Scale text to compensate for and avoid distortion by subsequent video scaling.",
          GST_TYPE_BASE_TEXT_OVERLAY_SCALE_MODE, DEFAULT_PROP_SCALE_MODE,
          G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS));

  /**
   * GstBaseTextOverlay:scale-pixel-aspect-ratio:
   *
   * Video scaling pixel-aspect-ratio to compensate for in user scale-mode.
   *
   * Since: 1.14
   */
  g_object_class_install_property (G_OBJECT_CLASS (klass), PROP_SCALE_PAR,
      gst_param_spec_fraction ("scale-pixel-aspect-ratio",
          "scale pixel aspect ratio",
          "Pixel aspect ratio of video scale to compensate for in user scale-mode",
          1, 100, 100, 1, DEFAULT_PROP_SCALE_PAR_N, DEFAULT_PROP_SCALE_PAR_D,
          G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS));

  /**
   * GstBaseTextOverlay:response-time-compensation:
   *
   * Compensate for display response time by doing a second text render in
   * a slightly different (sequential and non-overlapping) place every frame.
   *
   * On all current displays, after a pixel is told to show a different color
   * value, there is a "response time" after which the transition from the
   * previous color to the new color is complete. On some displays this can
   * take tens of milliseconds to complete, causing the previous frame's text
   * render to overlap with the current frame's text render.
   *
   * This makes text renders that have the same position but change contents
   * every frame impossible to use on displays with bad response times, such
   * as when using clockoverlay and timeoverlay.
   *
   * Note that this is different from display lag/latency, which is an
   * inherent property of the display and cannot be compensated for.
   *
   * Since: 1.26
   */
  g_object_class_install_property (G_OBJECT_CLASS (klass), PROP_ALT_RENDER,
      g_param_spec_boolean ("response-time-compensation",
          "Display Response Time Compensation",
          "Render twice in a moving pattern to mitigate display response time "
          "causing ghosting", DEFAULT_PROP_ALT_RENDER, G_PARAM_READWRITE
          | G_PARAM_STATIC_STRINGS));

  gst_type_mark_as_plugin_api (GST_TYPE_BASE_TEXT_OVERLAY_HALIGN, 0);
  gst_type_mark_as_plugin_api (GST_TYPE_BASE_TEXT_OVERLAY_VALIGN, 0);
  gst_type_mark_as_plugin_api (GST_TYPE_BASE_TEXT_OVERLAY_LINE_ALIGN, 0);
  gst_type_mark_as_plugin_api (GST_TYPE_BASE_TEXT_OVERLAY_SCALE_MODE, 0);
  gst_type_mark_as_plugin_api (GST_TYPE_BASE_TEXT_OVERLAY_WRAP_MODE, 0);
  gst_type_mark_as_plugin_api (GST_TYPE_BASE_TEXT_OVERLAY, 0);
}


static void
    gst_base_text_overlay_web_vtt_attributes_init
    (GstBaseTextOverlayWebVTTAttributes * attrs)
{
  attrs->cue_align = NULL;
  attrs->align = NULL;
  attrs->vertical = NULL;       /* Initialize vertical field */
  attrs->region_width = 100.0;
  attrs->region_lines = 3;
  attrs->regionanchor_x = 0.0;
  attrs->regionanchor_y = 0.0;
  attrs->viewportanchor_x = 0.0;
  attrs->viewportanchor_y = 0.0;
  attrs->scroll = g_strdup ("none");
  attrs->valid = FALSE;
}

static void
    gst_base_text_overlay_web_vtt_attributes_clear
    (GstBaseTextOverlayWebVTTAttributes * attrs)
{
  g_free (attrs->cue_align);
  g_free (attrs->align);
  g_free (attrs->vertical);     /* Free vertical field */
  g_free (attrs->scroll);
  attrs->cue_align = NULL;
  attrs->align = NULL;
  attrs->vertical = NULL;
  attrs->scroll = NULL;
  attrs->valid = FALSE;
}


static void
gst_base_text_overlay_text_span_clear (GstBaseTextOverlayTextSpan * span)
{
  gst_base_text_overlay_web_vtt_attributes_clear (&span->attrs);
  g_free (span->pango_markup);
  if (span->text_image) {
    gst_buffer_unref (span->text_image);
    span->text_image = NULL;
  }
  span->start_time = GST_CLOCK_TIME_NONE;       /* Clear start_time */
  span->need_render = FALSE;    /* Reset need_render */
  g_free (span);
}

static gboolean
gst_base_text_overlay_parse_vtt_comment (GstBaseTextOverlay * overlay,
    const gchar * comment, GstBaseTextOverlayWebVTTAttributes * attrs)
{
  gchar **tokens, **token;
  gboolean valid = FALSE;

  GST_DEBUG_OBJECT (overlay, "Parsing VTT comment: '%s'", comment);

  gst_base_text_overlay_web_vtt_attributes_clear (attrs);

  if (!g_str_has_prefix (comment, "<!--vtt")
      || !g_str_has_suffix (comment, "-->")) {
    GST_WARNING_OBJECT (overlay, "Invalid VTT comment format: '%s'", comment);
    return FALSE;
  }

  gchar *content = g_strndup (comment + 7, strlen (comment) - 10);
  tokens = g_strsplit (content, " ", -1);
  g_free (content);

  for (token = tokens; *token; token++) {
    gchar **kv = g_strsplit (*token, "=", 2);
    if (g_strv_length (kv) != 2) {
      GST_LOG_OBJECT (overlay, "Skipping invalid attribute: '%s'", *token);
      g_strfreev (kv);
      continue;
    }

    gchar *value = g_strstrip (g_strdup (kv[1]));
    if (value[0] == '"' && value[strlen (value) - 1] == '"') {
      value[strlen (value) - 1] = '\0';
      memmove (value, value + 1, strlen (value));
    }

    if (g_strcmp0 (kv[0], "align") == 0) {
      attrs->align = g_strdup (value);
      valid = TRUE;
      GST_DEBUG_OBJECT (overlay, "Parsed align: '%s'", attrs->align);
    } else if (g_strcmp0 (kv[0], "cue_align") == 0) {
      attrs->cue_align = g_strdup (value);
      valid = TRUE;
      GST_DEBUG_OBJECT (overlay, "Parsed cue_align: '%s'", attrs->cue_align);
    } else if (g_strcmp0 (kv[0], "width") == 0) {
      if (g_str_has_suffix (value, "%")) {
        attrs->region_width = g_ascii_strtod (value, NULL);
        valid = TRUE;
        GST_DEBUG_OBJECT (overlay, "Parsed width: %.1f%%", attrs->region_width);
      }
    } else if (g_strcmp0 (kv[0], "lines") == 0) {
      attrs->region_lines = atoi (value);
      valid = TRUE;
      GST_DEBUG_OBJECT (overlay, "Parsed lines: %d", attrs->region_lines);
    } else if (g_strcmp0 (kv[0], "regionanchor") == 0) {
      gchar **coords = g_strsplit (value, ",", 2);
      if (g_strv_length (coords) == 2) {
        attrs->regionanchor_x = g_ascii_strtod (coords[0], NULL);
        attrs->regionanchor_y = g_ascii_strtod (coords[1], NULL);
        valid = TRUE;
        GST_DEBUG_OBJECT (overlay, "Parsed regionanchor: %.1f%%,%.1f%%",
            attrs->regionanchor_x, attrs->regionanchor_y);
      }
      g_strfreev (coords);
    } else if (g_strcmp0 (kv[0], "viewportanchor") == 0) {
      gchar **coords = g_strsplit (value, ",", 2);
      if (g_strv_length (coords) == 2) {
        attrs->viewportanchor_x = g_ascii_strtod (coords[0], NULL);
        attrs->viewportanchor_y = g_ascii_strtod (coords[1], NULL);
        valid = TRUE;
        GST_DEBUG_OBJECT (overlay, "Parsed viewportanchor: %.1f%%,%.1f%%",
            attrs->viewportanchor_x, attrs->viewportanchor_y);
      }
      g_strfreev (coords);
    } else if (g_strcmp0 (kv[0], "scroll") == 0) {
      attrs->scroll = g_strdup (value);
      valid = TRUE;
      GST_DEBUG_OBJECT (overlay, "Parsed scroll: '%s'", attrs->scroll);
    } else if (g_strcmp0 (kv[0], "cue_id") == 0) {
      attrs->cue_id = g_strdup (value);
      valid = TRUE;
      GST_DEBUG_OBJECT (overlay, "Parsed cue_id: '%s'", attrs->cue_id);
    } else if (g_strcmp0 (kv[0], "counter") == 0) {
      attrs->counter = atoi (value);
      valid = TRUE;
      GST_DEBUG_OBJECT (overlay, "Parsed counter: %u", attrs->counter);
    } else if (g_strcmp0 (kv[0], "end_time") == 0) {
      attrs->end_time = g_ascii_strtoull (value, NULL, 10);
      valid = TRUE;
      GST_DEBUG_OBJECT (overlay, "Parsed end_time: %" GST_TIME_FORMAT,
          GST_TIME_ARGS (attrs->end_time));
    } else if (g_strcmp0 (kv[0], "vertical") == 0) {
      attrs->vertical = g_strdup (value);
      valid = TRUE;
      GST_DEBUG_OBJECT (overlay, "Parsed vertical: '%s'", attrs->vertical);
      /* Set vertical-render property based on vertical setting */
      if (g_strcmp0 (value, "rl") == 0 || g_strcmp0 (value, "lr") == 0) {
        GST_DEBUG_OBJECT (overlay, "Enabling vertical-render for vertical=%s",
            value);
        overlay->use_vertical_render = TRUE;
      } else {
        GST_DEBUG_OBJECT (overlay, "Disabling vertical-render for vertical=%s",
            value);
        overlay->use_vertical_render = FALSE;
      }
    } else {
      GST_LOG_OBJECT (overlay, "Ignoring unknown attribute: %s=%s", kv[0],
          value);
    }

    g_free (value);
    g_strfreev (kv);
  }

  g_strfreev (tokens);
  attrs->valid = valid;
  return valid;
}

/* Modified finalize to clean up new fields */
static void
gst_base_text_overlay_finalize (GObject * object)
{
  GstBaseTextOverlay *overlay = GST_BASE_TEXT_OVERLAY (object);

  g_free (overlay->default_text);
  g_list_free_full (overlay->text_spans,
      (GDestroyNotify) gst_base_text_overlay_text_span_clear);
  g_list_free_full (overlay->prev_text_spans,
      (GDestroyNotify) gst_base_text_overlay_text_span_clear);

  if (overlay->span_compositions) {
    g_hash_table_destroy (overlay->span_compositions);
    overlay->span_compositions = NULL;
  }

  if (overlay->text_image) {
    gst_buffer_unref (overlay->text_image);
    overlay->text_image = NULL;
  }

  if (overlay->layout) {
    g_object_unref (overlay->layout);
    overlay->layout = NULL;
  }

  if (overlay->text_buffer) {
    gst_buffer_unref (overlay->text_buffer);
    overlay->text_buffer = NULL;
  }

  if (overlay->pango_context) {
    g_object_unref (overlay->pango_context);
    overlay->pango_context = NULL;
  }

  overlay->scroll_offset_y = 0.0;
  overlay->scroll_speed = 0.0;
  overlay->last_frame_time = GST_CLOCK_TIME_NONE;

  g_mutex_clear (&overlay->lock);
  g_cond_clear (&overlay->cond);

  G_OBJECT_CLASS (parent_class)->finalize (object);
}

static GstBaseTextOverlayTextSpan *
gst_base_text_overlay_text_span_copy (GstBaseTextOverlayTextSpan * span,
    gpointer user_data)
{
  if (!span || !span->pango_markup || !span->attrs.cue_id || !span->attrs.valid) {
    GST_WARNING
        ("Invalid span in copy: span=%p, pango_markup=%p, cue_id=%p, valid=%d",
        span, span ? span->pango_markup : NULL,
        span ? span->attrs.cue_id : NULL, span ? span->attrs.valid : 0);
    return NULL;
  }

  GstBaseTextOverlayTextSpan *copy = g_new0 (GstBaseTextOverlayTextSpan, 1);
  copy->pango_markup = g_strdup (span->pango_markup);
  copy->text_image =
      span->text_image ? gst_buffer_ref (span->text_image) : NULL;
  copy->ink_rect = span->ink_rect;
  copy->logical_rect = span->logical_rect;
  copy->text_width = span->text_width;
  copy->text_height = span->text_height;
  copy->text_x = span->text_x;
  copy->text_y = span->text_y;
  copy->start_time = span->start_time;
  copy->need_render = span->need_render;

  /* Copy WebVTT attributes */
  copy->attrs.cue_align = g_strdup (span->attrs.cue_align);
  copy->attrs.align = g_strdup (span->attrs.align);
  copy->attrs.vertical = g_strdup (span->attrs.vertical);
  copy->attrs.region_width = span->attrs.region_width;
  copy->attrs.region_lines = span->attrs.region_lines;
  copy->attrs.regionanchor_x = span->attrs.regionanchor_x;
  copy->attrs.regionanchor_y = span->attrs.regionanchor_y;
  copy->attrs.viewportanchor_x = span->attrs.viewportanchor_x;
  copy->attrs.viewportanchor_y = span->attrs.viewportanchor_y;
  copy->attrs.scroll = g_strdup (span->attrs.scroll);
  copy->attrs.cue_id = g_strdup (span->attrs.cue_id);
  copy->attrs.counter = span->attrs.counter;
  copy->attrs.valid = span->attrs.valid;

  GST_DEBUG ("Copied span: ID=%s, markup=%p, valid=%d",
      GST_STR_NULL (copy->attrs.cue_id), copy->pango_markup, copy->attrs.valid);
  return copy;
}

/* Modified initialization to include new fields */
static void
gst_base_text_overlay_init (GstBaseTextOverlay * overlay,
    GstBaseTextOverlayClass * klass)
{
  GstPadTemplate *template;
  PangoFontDescription *desc;
  PangoFontMap *fontmap;

  fontmap = pango_cairo_font_map_new ();
  overlay->pango_context =
      pango_font_map_create_context (PANGO_FONT_MAP (fontmap));
  g_object_unref (fontmap);
  pango_context_set_base_gravity (overlay->pango_context, PANGO_GRAVITY_SOUTH);

  /* video sink */
  template = gst_static_pad_template_get (&video_sink_template_factory);
  overlay->video_sinkpad = gst_pad_new_from_template (template, "video_sink");
  gst_object_unref (template);
  gst_pad_set_event_function (overlay->video_sinkpad,
      GST_DEBUG_FUNCPTR (gst_base_text_overlay_video_event));
  gst_pad_set_chain_function (overlay->video_sinkpad,
      GST_DEBUG_FUNCPTR (gst_base_text_overlay_video_chain));
  gst_pad_set_query_function (overlay->video_sinkpad,
      GST_DEBUG_FUNCPTR (gst_base_text_overlay_video_query));
  GST_PAD_SET_PROXY_ALLOCATION (overlay->video_sinkpad);
  gst_element_add_pad (GST_ELEMENT (overlay), overlay->video_sinkpad);

  template =
      gst_element_class_get_pad_template (GST_ELEMENT_CLASS (klass),
      "text_sink");
  if (template) {
    /* text sink */
    overlay->text_sinkpad = gst_pad_new_from_template (template, "text_sink");

    gst_pad_set_event_function (overlay->text_sinkpad,
        GST_DEBUG_FUNCPTR (gst_base_text_overlay_text_event));
    gst_pad_set_chain_function (overlay->text_sinkpad,
        GST_DEBUG_FUNCPTR (gst_base_text_overlay_text_chain));
    gst_pad_set_link_function (overlay->text_sinkpad,
        GST_DEBUG_FUNCPTR (gst_base_text_overlay_text_pad_link));
    gst_pad_set_unlink_function (overlay->text_sinkpad,
        GST_DEBUG_FUNCPTR (gst_base_text_overlay_text_pad_unlink));
    gst_element_add_pad (GST_ELEMENT (overlay), overlay->text_sinkpad);
  }

  /* (video) source */
  template = gst_static_pad_template_get (&src_template_factory);
  overlay->srcpad = gst_pad_new_from_template (template, "src");
  gst_object_unref (template);
  gst_pad_set_event_function (overlay->srcpad,
      GST_DEBUG_FUNCPTR (gst_base_text_overlay_src_event));
  gst_pad_set_query_function (overlay->srcpad,
      GST_DEBUG_FUNCPTR (gst_base_text_overlay_src_query));
  gst_element_add_pad (GST_ELEMENT (overlay), overlay->srcpad);

  overlay->layout = pango_layout_new (overlay->pango_context);
  desc = pango_context_get_font_description (overlay->pango_context);
  gst_base_text_overlay_adjust_values_with_fontdesc (overlay, desc);

  overlay->color = DEFAULT_PROP_COLOR;
  overlay->outline_color = DEFAULT_PROP_OUTLINE_COLOR;
  overlay->halign = DEFAULT_PROP_HALIGNMENT;
  overlay->valign = DEFAULT_PROP_VALIGNMENT;
  overlay->xpad = DEFAULT_PROP_XPAD;
  overlay->ypad = DEFAULT_PROP_YPAD;
  overlay->deltax = DEFAULT_PROP_DELTAX;
  overlay->deltay = DEFAULT_PROP_DELTAY;
  overlay->xpos = DEFAULT_PROP_XPOS;
  overlay->ypos = DEFAULT_PROP_YPOS;

  overlay->wrap_mode = DEFAULT_PROP_WRAP_MODE;

  overlay->want_shading = DEFAULT_PROP_SHADING;
  overlay->shading_value = DEFAULT_PROP_SHADING_VALUE;
  overlay->silent = DEFAULT_PROP_SILENT;
  overlay->draw_shadow = DEFAULT_PROP_DRAW_SHADOW;
  overlay->draw_outline = DEFAULT_PROP_DRAW_OUTLINE;
  overlay->wait_text = DEFAULT_PROP_WAIT_TEXT;
  overlay->auto_adjust_size = DEFAULT_PROP_AUTO_ADJUST_SIZE;

  overlay->default_text = g_strdup (DEFAULT_PROP_TEXT);
  overlay->need_render = TRUE;
  overlay->text_image = NULL;
  overlay->use_vertical_render = DEFAULT_PROP_VERTICAL_RENDER;
  overlay->scale_mode = DEFAULT_PROP_SCALE_MODE;
  overlay->scale_par_n = DEFAULT_PROP_SCALE_PAR_N;
  overlay->scale_par_d = DEFAULT_PROP_SCALE_PAR_D;
  overlay->alt_render = DEFAULT_PROP_ALT_RENDER;

  overlay->line_align = DEFAULT_PROP_LINE_ALIGNMENT;
  pango_layout_set_alignment (overlay->layout,
      (PangoAlignment) overlay->line_align);

  overlay->text_buffer = NULL;
  overlay->text_buffer_running_time = GST_CLOCK_TIME_NONE;
  overlay->text_buffer_running_time_end = GST_CLOCK_TIME_NONE;
  overlay->text_linked = FALSE;

  overlay->composition = NULL;
  overlay->span_compositions = g_hash_table_new_full (g_str_hash, g_str_equal,
      g_free, (GDestroyNotify) gst_video_overlay_composition_unref);

  overlay->width = 1;
  overlay->height = 1;

  overlay->window_width = 1;
  overlay->window_height = 1;

  overlay->text_width = DEFAULT_PROP_TEXT_WIDTH;
  overlay->text_height = DEFAULT_PROP_TEXT_HEIGHT;

  overlay->text_x = DEFAULT_PROP_TEXT_X;
  overlay->text_y = DEFAULT_PROP_TEXT_Y;

  overlay->render_width = 1;
  overlay->render_height = 1;
  overlay->render_scale = 1.0l;

  g_mutex_init (&overlay->lock);
  g_cond_init (&overlay->cond);
  gst_segment_init (&overlay->segment, GST_FORMAT_TIME);

  overlay->text_spans = NULL;
  overlay->prev_text_spans = NULL;

  overlay->scroll_offset_y = 0.0;
  overlay->scroll_speed = 50.0; /* Default speed: 50 pixels per second */
  overlay->last_frame_time = GST_CLOCK_TIME_NONE;
}

static void
gst_base_text_overlay_set_wrap_mode (GstBaseTextOverlay * overlay, gint width)
{
  if (overlay->wrap_mode == GST_BASE_TEXT_OVERLAY_WRAP_MODE_NONE) {
    GST_DEBUG_OBJECT (overlay, "Set wrap mode NONE");
    pango_layout_set_width (overlay->layout, -1);
  } else {
    width = width * PANGO_SCALE;

    GST_DEBUG_OBJECT (overlay, "Set layout width %d", width);
    GST_DEBUG_OBJECT (overlay, "Set wrap mode    %d", overlay->wrap_mode);
    pango_layout_set_width (overlay->layout, width);
  }

  pango_layout_set_wrap (overlay->layout, (PangoWrapMode) overlay->wrap_mode);
}

static gboolean
gst_base_text_overlay_setcaps_txt (GstBaseTextOverlay * overlay, GstCaps * caps)
{
  GstStructure *structure;
  const gchar *format;

  structure = gst_caps_get_structure (caps, 0);
  format = gst_structure_get_string (structure, "format");
  overlay->have_pango_markup = (strcmp (format, "pango-markup") == 0);

  return TRUE;
}

/* only negotiate/query video overlay composition support for now */
static gboolean
gst_base_text_overlay_negotiate (GstBaseTextOverlay * overlay, GstCaps * caps)
{
  gboolean upstream_has_meta = FALSE;
  gboolean caps_has_meta = FALSE;
  gboolean alloc_has_meta = FALSE;
  gboolean attach = FALSE;
  gboolean ret = TRUE;
  guint width, height;
  GstCapsFeatures *f;
  GstCaps *overlay_caps;
  GstQuery *query;
  guint alloc_index;

  GST_DEBUG_OBJECT (overlay, "performing negotiation");

  /* Clear any pending reconfigure to avoid negotiating twice */
  gst_pad_check_reconfigure (overlay->srcpad);

  if (!caps)
    caps = gst_pad_get_current_caps (overlay->video_sinkpad);
  else
    gst_caps_ref (caps);

  if (!caps || gst_caps_is_empty (caps))
    goto no_format;

  /* Check if upstream caps have meta */
  if ((f = gst_caps_get_features (caps, 0))) {
    upstream_has_meta = gst_caps_features_contains (f,
        GST_CAPS_FEATURE_META_GST_VIDEO_OVERLAY_COMPOSITION);
  }

  /* Initialize dimensions */
  width = overlay->width;
  height = overlay->height;

  if (upstream_has_meta) {
    overlay_caps = gst_caps_ref (caps);
  } else {
    GstCaps *peercaps;

    /* BaseTransform requires caps for the allocation query to work */
    overlay_caps = gst_caps_copy (caps);
    f = gst_caps_get_features (overlay_caps, 0);
    gst_caps_features_add (f,
        GST_CAPS_FEATURE_META_GST_VIDEO_OVERLAY_COMPOSITION);

    /* Then check if downstream accept overlay composition in caps */
    /* FIXME: We should probably check if downstream *prefers* the
     * overlay meta, and only enforce usage of it if we can't handle
     * the format ourselves and thus would have to drop the overlays.
     * Otherwise we should prefer what downstream wants here.
     */
    peercaps = gst_pad_peer_query_caps (overlay->srcpad, overlay_caps);
    caps_has_meta = !gst_caps_is_empty (peercaps);
    gst_caps_unref (peercaps);

    GST_DEBUG_OBJECT (overlay, "caps have overlay meta %d", caps_has_meta);
  }

  if (upstream_has_meta || caps_has_meta) {
    /* Send caps immediately, it's needed by GstBaseTransform to get a reply
     * from allocation query */
    ret = gst_pad_set_caps (overlay->srcpad, overlay_caps);

    /* First check if the allocation meta has compositon */
    query = gst_query_new_allocation (overlay_caps, FALSE);

    if (!gst_pad_peer_query (overlay->srcpad, query)) {
      /* no problem, we use the query defaults */
      GST_DEBUG_OBJECT (overlay, "ALLOCATION query failed");

      /* In case we were flushing, mark reconfigure and fail this method,
       * will make it retry */
      if (overlay->video_flushing)
        ret = FALSE;
    }

    alloc_has_meta = gst_query_find_allocation_meta (query,
        GST_VIDEO_OVERLAY_COMPOSITION_META_API_TYPE, &alloc_index);

    GST_DEBUG_OBJECT (overlay, "sink alloc has overlay meta %d",
        alloc_has_meta);

    if (alloc_has_meta) {
      const GstStructure *params;

      gst_query_parse_nth_allocation_meta (query, alloc_index, &params);
      if (params) {
        if (gst_structure_get (params, "width", G_TYPE_UINT, &width,
                "height", G_TYPE_UINT, &height, NULL)) {
          GST_DEBUG_OBJECT (overlay, "received window size: %dx%d", width,
              height);
          g_assert (width != 0 && height != 0);
        }
      }
    }

    gst_query_unref (query);
  }

  /* Update render size if needed */
  overlay->window_width = width;
  overlay->window_height = height;
  gst_base_text_overlay_update_render_size (overlay);

  /* For backward compatibility, we will prefer blitting if downstream
   * allocation does not support the meta. In other case we will prefer
   * attaching, and will fail the negotiation in the unlikely case we are
   * force to blit, but format isn't supported. */

  if (upstream_has_meta) {
    attach = TRUE;
  } else if (caps_has_meta) {
    if (alloc_has_meta) {
      attach = TRUE;
    } else {
      /* Don't attach unless we cannot handle the format */
      attach = !gst_base_text_overlay_can_handle_caps (caps);
    }
  } else {
    ret = gst_base_text_overlay_can_handle_caps (caps);
  }

  /* If we attach, then pick the overlay caps */
  if (attach) {
    GST_DEBUG_OBJECT (overlay, "Using caps %" GST_PTR_FORMAT, overlay_caps);
    /* Caps where already sent */
  } else if (ret) {
    GST_DEBUG_OBJECT (overlay, "Using caps %" GST_PTR_FORMAT, caps);
    ret = gst_pad_set_caps (overlay->srcpad, caps);
  }

  overlay->attach_compo_to_buffer = attach;

  if (!ret) {
    GST_DEBUG_OBJECT (overlay, "negotiation failed, schedule reconfigure");
    gst_pad_mark_reconfigure (overlay->srcpad);
  }

  gst_caps_unref (overlay_caps);
  gst_caps_unref (caps);

  return ret;

no_format:
  {
    if (caps)
      gst_caps_unref (caps);
    gst_pad_mark_reconfigure (overlay->srcpad);
    return FALSE;
  }
}

static gboolean
gst_base_text_overlay_can_handle_caps (GstCaps * incaps)
{
  gboolean ret;
  GstCaps *caps;

  caps = gst_static_caps_get (&sw_template_caps);
  ret = gst_caps_is_subset (incaps, caps);
  gst_caps_unref (caps);

  return ret;
}

static gboolean
gst_base_text_overlay_setcaps (GstBaseTextOverlay * overlay, GstCaps * caps)
{
  GstVideoInfo info;
  GstCaps *prev_caps;
  gboolean ret = FALSE;

  prev_caps = gst_pad_get_current_caps (overlay->video_sinkpad);
  if (prev_caps && gst_caps_is_equal (prev_caps, caps)) {
    GST_DEBUG_OBJECT (overlay, "Caps didn't change, ignoring");
    gst_clear_caps (&prev_caps);
    return TRUE;
  }

  gst_clear_caps (&prev_caps);

  if (!gst_video_info_from_caps (&info, caps))
    goto invalid_caps;

  /* Render again if size have changed */
  if (GST_VIDEO_INFO_WIDTH (&info) != GST_VIDEO_INFO_WIDTH (&overlay->info) ||
      GST_VIDEO_INFO_HEIGHT (&info) != GST_VIDEO_INFO_HEIGHT (&overlay->info))
    overlay->need_render = TRUE;

  overlay->info = info;
  overlay->format = GST_VIDEO_INFO_FORMAT (&info);
  overlay->width = GST_VIDEO_INFO_WIDTH (&info);
  overlay->height = GST_VIDEO_INFO_HEIGHT (&info);

  ret = gst_base_text_overlay_negotiate (overlay, caps);

  GST_BASE_TEXT_OVERLAY_LOCK (overlay);

  if (!overlay->attach_compo_to_buffer &&
      !gst_base_text_overlay_can_handle_caps (caps)) {
    GST_DEBUG_OBJECT (overlay, "unsupported caps %" GST_PTR_FORMAT, caps);
    ret = FALSE;
  }
  GST_BASE_TEXT_OVERLAY_UNLOCK (overlay);

  return ret;

  /* ERRORS */
invalid_caps:
  {
    GST_DEBUG_OBJECT (overlay, "could not parse caps");
    return FALSE;
  }
}

static void
gst_base_text_overlay_set_property (GObject * object, guint prop_id,
    const GValue * value, GParamSpec * pspec)
{
  GstBaseTextOverlay *overlay = GST_BASE_TEXT_OVERLAY (object);

  GST_BASE_TEXT_OVERLAY_LOCK (overlay);
  switch (prop_id) {
    case PROP_TEXT:
      g_free (overlay->default_text);
      overlay->default_text = g_value_dup_string (value);
      break;
    case PROP_SHADING:
      overlay->want_shading = g_value_get_boolean (value);
      break;
    case PROP_XPAD:
      overlay->xpad = g_value_get_int (value);
      break;
    case PROP_YPAD:
      overlay->ypad = g_value_get_int (value);
      break;
    case PROP_DELTAX:
      overlay->deltax = g_value_get_int (value);
      break;
    case PROP_DELTAY:
      overlay->deltay = g_value_get_int (value);
      break;
    case PROP_XPOS:
      overlay->xpos = g_value_get_double (value);
      break;
    case PROP_YPOS:
      overlay->ypos = g_value_get_double (value);
      break;
    case PROP_X_ABSOLUTE:
      overlay->xpos = g_value_get_double (value);
      break;
    case PROP_Y_ABSOLUTE:
      overlay->ypos = g_value_get_double (value);
      break;
    case PROP_VALIGNMENT:
      overlay->valign = g_value_get_enum (value);
      break;
    case PROP_HALIGNMENT:
      overlay->halign = g_value_get_enum (value);
      break;
    case PROP_WRAP_MODE:
      overlay->wrap_mode = g_value_get_enum (value);
      break;
    case PROP_FONT_DESC:
    {
      PangoFontDescription *desc;
      const gchar *fontdesc_str;

      fontdesc_str = g_value_get_string (value);
      desc = pango_font_description_from_string (fontdesc_str);
      if (desc) {
        GST_LOG_OBJECT (overlay, "font description set: %s", fontdesc_str);
        pango_layout_set_font_description (overlay->layout, desc);
        gst_base_text_overlay_adjust_values_with_fontdesc (overlay, desc);
        pango_font_description_free (desc);
      } else {
        GST_WARNING_OBJECT (overlay, "font description parse failed: %s",
            fontdesc_str);
      }
      break;
    }
    case PROP_COLOR:
      overlay->color = g_value_get_uint (value);
      break;
    case PROP_OUTLINE_COLOR:
      overlay->outline_color = g_value_get_uint (value);
      break;
    case PROP_SILENT:
      overlay->silent = g_value_get_boolean (value);
      break;
    case PROP_DRAW_SHADOW:
      overlay->draw_shadow = g_value_get_boolean (value);
      break;
    case PROP_DRAW_OUTLINE:
      overlay->draw_outline = g_value_get_boolean (value);
      break;
    case PROP_LINE_ALIGNMENT:
      overlay->line_align = g_value_get_enum (value);
      pango_layout_set_alignment (overlay->layout,
          (PangoAlignment) overlay->line_align);
      break;
    case PROP_WAIT_TEXT:
      overlay->wait_text = g_value_get_boolean (value);
      break;
    case PROP_AUTO_ADJUST_SIZE:
      overlay->auto_adjust_size = g_value_get_boolean (value);
      break;
    case PROP_VERTICAL_RENDER:
      overlay->use_vertical_render = g_value_get_boolean (value);
      if (overlay->use_vertical_render) {
        overlay->valign = GST_BASE_TEXT_OVERLAY_VALIGN_TOP;
        overlay->halign = GST_BASE_TEXT_OVERLAY_HALIGN_RIGHT;
        overlay->line_align = GST_BASE_TEXT_OVERLAY_LINE_ALIGN_LEFT;
        pango_layout_set_alignment (overlay->layout,
            (PangoAlignment) overlay->line_align);
      }
      break;
    case PROP_SCALE_MODE:
      overlay->scale_mode = g_value_get_enum (value);
      break;
    case PROP_SCALE_PAR:
      overlay->scale_par_n = gst_value_get_fraction_numerator (value);
      overlay->scale_par_d = gst_value_get_fraction_denominator (value);
      break;
    case PROP_SHADING_VALUE:
      overlay->shading_value = g_value_get_uint (value);
      break;
    case PROP_ALT_RENDER:
      overlay->alt_render = g_value_get_boolean (value);
      break;
    default:
      G_OBJECT_WARN_INVALID_PROPERTY_ID (object, prop_id, pspec);
      break;
  }

  overlay->need_render = TRUE;
  GST_BASE_TEXT_OVERLAY_UNLOCK (overlay);
}

static void
gst_base_text_overlay_get_property (GObject * object, guint prop_id,
    GValue * value, GParamSpec * pspec)
{
  GstBaseTextOverlay *overlay = GST_BASE_TEXT_OVERLAY (object);

  GST_BASE_TEXT_OVERLAY_LOCK (overlay);
  switch (prop_id) {
    case PROP_TEXT:
      g_value_set_string (value, overlay->default_text);
      break;
    case PROP_SHADING:
      g_value_set_boolean (value, overlay->want_shading);
      break;
    case PROP_XPAD:
      g_value_set_int (value, overlay->xpad);
      break;
    case PROP_YPAD:
      g_value_set_int (value, overlay->ypad);
      break;
    case PROP_DELTAX:
      g_value_set_int (value, overlay->deltax);
      break;
    case PROP_DELTAY:
      g_value_set_int (value, overlay->deltay);
      break;
    case PROP_XPOS:
      g_value_set_double (value, overlay->xpos);
      break;
    case PROP_YPOS:
      g_value_set_double (value, overlay->ypos);
      break;
    case PROP_X_ABSOLUTE:
      g_value_set_double (value, overlay->xpos);
      break;
    case PROP_Y_ABSOLUTE:
      g_value_set_double (value, overlay->ypos);
      break;
    case PROP_VALIGNMENT:
      g_value_set_enum (value, overlay->valign);
      break;
    case PROP_HALIGNMENT:
      g_value_set_enum (value, overlay->halign);
      break;
    case PROP_WRAP_MODE:
      g_value_set_enum (value, overlay->wrap_mode);
      break;
    case PROP_SILENT:
      g_value_set_boolean (value, overlay->silent);
      break;
    case PROP_DRAW_SHADOW:
      g_value_set_boolean (value, overlay->draw_shadow);
      break;
    case PROP_DRAW_OUTLINE:
      g_value_set_boolean (value, overlay->draw_outline);
      break;
    case PROP_LINE_ALIGNMENT:
      g_value_set_enum (value, overlay->line_align);
      break;
    case PROP_WAIT_TEXT:
      g_value_set_boolean (value, overlay->wait_text);
      break;
    case PROP_AUTO_ADJUST_SIZE:
      g_value_set_boolean (value, overlay->auto_adjust_size);
      break;
    case PROP_VERTICAL_RENDER:
      g_value_set_boolean (value, overlay->use_vertical_render);
      break;
    case PROP_SCALE_MODE:
      g_value_set_enum (value, overlay->scale_mode);
      break;
    case PROP_SCALE_PAR:
      gst_value_set_fraction (value, overlay->scale_par_n,
          overlay->scale_par_d);
      break;
    case PROP_COLOR:
      g_value_set_uint (value, overlay->color);
      break;
    case PROP_OUTLINE_COLOR:
      g_value_set_uint (value, overlay->outline_color);
      break;
    case PROP_SHADING_VALUE:
      g_value_set_uint (value, overlay->shading_value);
      break;
    case PROP_ALT_RENDER:
      g_value_set_boolean (value, overlay->alt_render);
      break;
    case PROP_FONT_DESC:
    {
      const PangoFontDescription *desc;

      desc = pango_layout_get_font_description (overlay->layout);
      if (!desc)
        g_value_set_string (value, "");
      else {
        g_value_take_string (value, pango_font_description_to_string (desc));
      }
      break;
    }
    case PROP_TEXT_X:
      g_value_set_int (value, overlay->text_x);
      break;
    case PROP_TEXT_Y:
      g_value_set_int (value, overlay->text_y);
      break;
    case PROP_TEXT_WIDTH:
      g_value_set_uint (value, overlay->text_width);
      break;
    case PROP_TEXT_HEIGHT:
      g_value_set_uint (value, overlay->text_height);
      break;
    default:
      G_OBJECT_WARN_INVALID_PROPERTY_ID (object, prop_id, pspec);
      break;
  }

  overlay->need_render = TRUE;
  GST_BASE_TEXT_OVERLAY_UNLOCK (overlay);
}

static gboolean
gst_base_text_overlay_src_query (GstPad * pad, GstObject * parent,
    GstQuery * query)
{
  gboolean ret = FALSE;
  GstBaseTextOverlay *overlay;

  overlay = GST_BASE_TEXT_OVERLAY (parent);

  switch (GST_QUERY_TYPE (query)) {
    case GST_QUERY_CAPS:
    {
      GstCaps *filter, *caps;

      gst_query_parse_caps (query, &filter);
      caps = gst_base_text_overlay_get_src_caps (pad, overlay, filter);
      gst_query_set_caps_result (query, caps);
      gst_caps_unref (caps);
      ret = TRUE;
      break;
    }
    default:
      ret = gst_pad_query_default (pad, parent, query);
      break;
  }

  return ret;
}

static void
gst_base_text_overlay_update_render_size (GstBaseTextOverlay * overlay)
{
  gdouble video_aspect = (gdouble) overlay->width / (gdouble) overlay->height;
  gdouble window_aspect = (gdouble) overlay->window_width /
      (gdouble) overlay->window_height;

  guint text_buffer_width = 0;
  guint text_buffer_height = 0;

  if (video_aspect >= window_aspect) {
    text_buffer_width = overlay->window_width;
    text_buffer_height = window_aspect * overlay->window_height / video_aspect;
  } else if (video_aspect < window_aspect) {
    text_buffer_width = video_aspect * overlay->window_width / window_aspect;
    text_buffer_height = overlay->window_height;
  }

  if ((overlay->render_width == text_buffer_width) &&
      (overlay->render_height == text_buffer_height))
    return;

  overlay->need_render = TRUE;
  overlay->render_width = text_buffer_width;
  overlay->render_height = text_buffer_height;
  overlay->render_scale = (gdouble) overlay->render_width /
      (gdouble) overlay->width;

  GST_DEBUG_OBJECT (overlay,
      "updating render dimensions %dx%d from stream %dx%d, window %dx%d "
      "and render scale %f", overlay->render_width, overlay->render_height,
      overlay->width, overlay->height, overlay->window_width,
      overlay->window_height, overlay->render_scale);
}

static gboolean
gst_base_text_overlay_src_event (GstPad * pad, GstObject * parent,
    GstEvent * event)
{
  GstBaseTextOverlay *overlay;
  gboolean ret;

  overlay = GST_BASE_TEXT_OVERLAY (parent);

  if (overlay->text_linked) {
    gst_event_ref (event);
    ret = gst_pad_push_event (overlay->video_sinkpad, event);
    gst_pad_push_event (overlay->text_sinkpad, event);
  } else {
    ret = gst_pad_push_event (overlay->video_sinkpad, event);
  }

  return ret;
}

/* gst_base_text_overlay_add_feature_and_intersect:
 *
 * Creates a new #GstCaps containing the (given caps +
 * given caps feature) + (given caps intersected by the
 * given filter).
 *
 * Returns: the new #GstCaps
 */
static GstCaps *
gst_base_text_overlay_add_feature_and_intersect (GstCaps * caps,
    const gchar * feature, GstCaps * filter)
{
  int i, caps_size;
  GstCaps *new_caps;

  new_caps = gst_caps_copy (caps);

  caps_size = gst_caps_get_size (new_caps);
  for (i = 0; i < caps_size; i++) {
    GstCapsFeatures *features = gst_caps_get_features (new_caps, i);

    if (!gst_caps_features_is_any (features)) {
      gst_caps_features_add (features, feature);
    }
  }

  gst_caps_append (new_caps, gst_caps_intersect_full (caps,
          filter, GST_CAPS_INTERSECT_FIRST));

  return new_caps;
}

/* gst_base_text_overlay_intersect_by_feature:
 *
 * Creates a new #GstCaps based on the following filtering rule.
 *
 * For each individual caps contained in given caps, if the
 * caps uses the given caps feature, keep a version of the caps
 * with the feature and an another one without. Otherwise, intersect
 * the caps with the given filter.
 *
 * Returns: the new #GstCaps
 */
static GstCaps *
gst_base_text_overlay_intersect_by_feature (GstCaps * caps,
    const gchar * feature, GstCaps * filter)
{
  int i, caps_size;
  GstCaps *new_caps;

  new_caps = gst_caps_new_empty ();

  caps_size = gst_caps_get_size (caps);
  for (i = 0; i < caps_size; i++) {
    GstStructure *caps_structure = gst_caps_get_structure (caps, i);
    GstCapsFeatures *caps_features =
        gst_caps_features_copy (gst_caps_get_features (caps, i));
    GstCaps *filtered_caps;
    GstCaps *simple_caps =
        gst_caps_new_full (gst_structure_copy (caps_structure), NULL);
    gst_caps_set_features (simple_caps, 0, caps_features);

    if (gst_caps_features_contains (caps_features, feature)) {
      gst_caps_append (new_caps, gst_caps_copy (simple_caps));

      gst_caps_features_remove (caps_features, feature);
      filtered_caps = gst_caps_ref (simple_caps);
    } else {
      filtered_caps = gst_caps_intersect_full (simple_caps, filter,
          GST_CAPS_INTERSECT_FIRST);
    }

    gst_caps_unref (simple_caps);
    gst_caps_append (new_caps, filtered_caps);
  }

  return new_caps;
}

static GstCaps *
gst_base_text_overlay_get_videosink_caps (GstPad * pad,
    GstBaseTextOverlay * overlay, GstCaps * filter)
{
  GstPad *srcpad = overlay->srcpad;
  GstCaps *peer_caps = NULL, *caps = NULL, *overlay_filter = NULL;

  if (filter) {
    /* filter caps + composition feature + filter caps
     * filtered by the software caps. */
    GstCaps *sw_caps = gst_static_caps_get (&sw_template_caps);
    overlay_filter = gst_base_text_overlay_add_feature_and_intersect (filter,
        GST_CAPS_FEATURE_META_GST_VIDEO_OVERLAY_COMPOSITION, sw_caps);
    gst_caps_unref (sw_caps);

    GST_DEBUG_OBJECT (overlay, "overlay filter %" GST_PTR_FORMAT,
        overlay_filter);
  }

  peer_caps = gst_pad_peer_query_caps (srcpad, overlay_filter);

  if (overlay_filter)
    gst_caps_unref (overlay_filter);

  if (peer_caps) {

    GST_DEBUG_OBJECT (pad, "peer caps  %" GST_PTR_FORMAT, peer_caps);

    if (gst_caps_is_any (peer_caps)) {
      /* if peer returns ANY caps, return filtered src pad template caps */
      GstCaps *tcaps = gst_pad_get_pad_template_caps (srcpad);
      caps = gst_caps_copy (tcaps);
      gst_caps_unref (tcaps);
    } else {

      /* duplicate caps which contains the composition into one version with
       * the meta and one without. Filter the other caps by the software caps */
      GstCaps *sw_caps = gst_static_caps_get (&sw_template_caps);
      caps = gst_base_text_overlay_intersect_by_feature (peer_caps,
          GST_CAPS_FEATURE_META_GST_VIDEO_OVERLAY_COMPOSITION, sw_caps);
      gst_caps_unref (sw_caps);
    }

    gst_caps_unref (peer_caps);

  } else {
    /* no peer, our padtemplate is enough then */
    caps = gst_pad_get_pad_template_caps (pad);
  }

  if (filter) {
    GstCaps *intersection = gst_caps_intersect_full (filter, caps,
        GST_CAPS_INTERSECT_FIRST);
    gst_caps_unref (caps);
    caps = intersection;
  }

  GST_DEBUG_OBJECT (overlay, "returning  %" GST_PTR_FORMAT, caps);

  return caps;
}

static GstCaps *
gst_base_text_overlay_get_src_caps (GstPad * pad, GstBaseTextOverlay * overlay,
    GstCaps * filter)
{
  GstPad *sinkpad = overlay->video_sinkpad;
  GstCaps *peer_caps = NULL, *caps = NULL, *overlay_filter = NULL;

  if (filter) {
    /* duplicate filter caps which contains the composition into one version
     * with the meta and one without. Filter the other caps by the software
     * caps */
    GstCaps *sw_caps = gst_static_caps_get (&sw_template_caps);
    overlay_filter =
        gst_base_text_overlay_intersect_by_feature (filter,
        GST_CAPS_FEATURE_META_GST_VIDEO_OVERLAY_COMPOSITION, sw_caps);
    gst_caps_unref (sw_caps);
  }

  peer_caps = gst_pad_peer_query_caps (sinkpad, overlay_filter);

  if (overlay_filter)
    gst_caps_unref (overlay_filter);

  if (peer_caps) {

    GST_DEBUG_OBJECT (pad, "peer caps  %" GST_PTR_FORMAT, peer_caps);

    if (gst_caps_is_any (peer_caps)) {

      /* if peer returns ANY caps, return filtered sink pad template caps */
      GstCaps *tcaps = gst_pad_get_pad_template_caps (sinkpad);
      caps = gst_caps_copy (tcaps);
      gst_caps_unref (tcaps);

    } else {

      /* return upstream caps + composition feature + upstream caps
       * filtered by the software caps. */
      GstCaps *sw_caps = gst_static_caps_get (&sw_template_caps);
      caps = gst_base_text_overlay_add_feature_and_intersect (peer_caps,
          GST_CAPS_FEATURE_META_GST_VIDEO_OVERLAY_COMPOSITION, sw_caps);
      gst_caps_unref (sw_caps);
    }

    gst_caps_unref (peer_caps);

  } else {
    /* no peer, our padtemplate is enough then */
    caps = gst_pad_get_pad_template_caps (pad);
  }

  if (filter) {
    GstCaps *intersection;

    intersection =
        gst_caps_intersect_full (filter, caps, GST_CAPS_INTERSECT_FIRST);
    gst_caps_unref (caps);
    caps = intersection;
  }
  GST_DEBUG_OBJECT (overlay, "returning  %" GST_PTR_FORMAT, caps);

  return caps;
}

static void
gst_base_text_overlay_adjust_values_with_fontdesc (GstBaseTextOverlay * overlay,
    PangoFontDescription * desc)
{
  gint font_size = pango_font_description_get_size (desc) / PANGO_SCALE;
  overlay->shadow_offset = (double) (font_size) / 13.0;
  overlay->outline_offset = (double) (font_size) / 15.0;
  if (overlay->outline_offset < MINIMUM_OUTLINE_OFFSET)
    overlay->outline_offset = MINIMUM_OUTLINE_OFFSET;
}


static void
gst_base_text_overlay_get_pos (GstBaseTextOverlay * overlay,
    GstBaseTextOverlayTextSpan * span, gint * xpos, gint * ypos,
    GstClockTime current_time)
{
  gint width, height;
  GstBaseTextOverlayWebVTTAttributes *attrs = &span->attrs;
  GST_DEBUG_OBJECT (overlay,
      "Calculating position for span with cue_id=%s, scroll=%s, valid=%d, align=%s, cue_align=%s, start_time=%"
      GST_TIME_FORMAT, GST_STR_NULL (attrs->cue_id),
      GST_STR_NULL (attrs->scroll), attrs->valid, GST_STR_NULL (attrs->align),
      GST_STR_NULL (attrs->cue_align), GST_TIME_ARGS (span->start_time));

  /* Skip invalid spans with empty rectangles */
  if (span->logical_rect.width <= 0 || span->logical_rect.height <= 0 ||
      span->ink_rect.width <= 0 || span->ink_rect.height <= 0) {
    GST_DEBUG_OBJECT (overlay, "Skipping invalid span with empty rectangle");
    *xpos = 0;
    *ypos = 0;
    return;
  }

  width = span->logical_rect.width;
  height = span->logical_rect.height;
  *xpos = 0;
  *ypos = 0;

  /* Apply WebVTT positioning for cues with explicit positioning attributes or alignment */
  if (attrs->valid && ((attrs->scroll && *attrs->scroll != '\0'
              && g_strcmp0 (attrs->scroll, "none") != 0) || (attrs->cue_align
              && *attrs->cue_align != '\0') || (attrs->align
              && *attrs->align != '\0') || attrs->region_width != 100.0
          || attrs->region_lines != 3 || attrs->regionanchor_x != 0.0
          || attrs->regionanchor_y != 0.0 || (attrs->viewportanchor_x != 0.0
              && attrs->viewportanchor_x != 50.0)
          || (attrs->viewportanchor_y != 0.0
              && attrs->viewportanchor_y != 50.0))) {
    gfloat region_width_px = overlay->width * (attrs->region_width / 100.0);
    gfloat region_height_px = overlay->height * (attrs->region_lines * 0.1);
    gfloat viewport_x = overlay->width * (attrs->viewportanchor_x / 100.0);
    gfloat viewport_y = overlay->height * (attrs->viewportanchor_y / 100.0);
    gfloat region_x = region_width_px * (attrs->regionanchor_x / 100.0);
    gfloat region_y = region_height_px * (attrs->regionanchor_y / 100.0);

    /* Position region relative to viewport, align text to bottom of region */
    *xpos = viewport_x - region_x;
    *ypos = viewport_y - region_y + (region_height_px - height);
    GST_DEBUG_OBJECT (overlay, "Initial WebVTT position: xpos=%d, ypos=%d, "
        "region_width=%.1fpx, region_height=%.1fpx, text_height=%d",
        *xpos, *ypos, region_width_px, region_height_px, height);

    /* Apply cue alignment within region */
    if (attrs->cue_align && *attrs->cue_align != '\0') {
      if (g_strcmp0 (attrs->cue_align, "start") == 0) {
        *xpos += overlay->xpad;
        *xpos = MAX (0, *xpos);
      } else if (g_strcmp0 (attrs->cue_align, "middle") == 0) {
        *xpos += (region_width_px - width) / 2;
      } else if (g_strcmp0 (attrs->cue_align, "end") == 0) {
        *xpos += region_width_px - width - overlay->xpad;
        *xpos = MIN (overlay->width - width, *xpos);
      }
      GST_DEBUG_OBJECT (overlay, "Applied cue_align=%s, adjusted xpos=%d",
          attrs->cue_align, *xpos);
    } else if (attrs->align && *attrs->align != '\0') {
      /* Apply CSS text-align if present */
      if (g_strcmp0 (attrs->align, "left") == 0) {
        *xpos += overlay->xpad;
        *xpos = MAX (0, *xpos);
      } else if (g_strcmp0 (attrs->align, "center") == 0) {
        *xpos += (region_width_px - width) / 2;
      } else if (g_strcmp0 (attrs->align, "right") == 0
          || g_strcmp0 (attrs->align, "end") == 0) {
        *xpos += region_width_px - width - overlay->xpad;
        *xpos = MIN (overlay->width - width, *xpos);
      }
      GST_DEBUG_OBJECT (overlay, "Applied CSS align=%s, adjusted xpos=%d",
          attrs->align, *xpos);
    } else {
      /* Default to center alignment within region */
      *xpos += (region_width_px - width) / 2;
      GST_DEBUG_OBJECT (overlay,
          "No align specified, defaulting to center, xpos=%d", *xpos);
    }

    /* Apply scrolling if enabled */
    if (g_strcmp0 (attrs->scroll, "up") == 0
        || g_strcmp0 (attrs->scroll, "down") == 0) {
      GST_DEBUG_OBJECT (overlay,
          "Scroll attribute detected: %s, current_time=%" GST_TIME_FORMAT
          ", span->start_time=%" GST_TIME_FORMAT, attrs->scroll,
          GST_TIME_ARGS (current_time), GST_TIME_ARGS (span->start_time));
      if (GST_CLOCK_TIME_IS_VALID (current_time) &&
          GST_CLOCK_TIME_IS_VALID (span->start_time)) {
        gdouble elapsed = 0.0;
        if (current_time >= span->start_time) {
          elapsed = (gdouble) (current_time - span->start_time) / GST_SECOND;
        } else {
          GST_WARNING_OBJECT (overlay, "Current time %" GST_TIME_FORMAT
              " is less than span start time %" GST_TIME_FORMAT,
              GST_TIME_ARGS (current_time), GST_TIME_ARGS (span->start_time));
          elapsed = 0.0;
        }
        gdouble scroll_distance = elapsed * overlay->scroll_speed;
        gdouble scroll_offset_y;
        if (g_strcmp0 (attrs->scroll, "up") == 0) {
          scroll_offset_y = -scroll_distance;   /* Scroll up: decrease y */
        } else {                /* down */
          scroll_offset_y = scroll_distance;    /* Scroll down: increase y */
        }
        /* Clamp scroll offset to region boundaries */
        scroll_offset_y = CLAMP (scroll_offset_y,
            -(region_height_px - height), 0.0);
        *ypos += (gint) scroll_offset_y;
        GST_DEBUG_OBJECT (overlay,
            "Applied scroll %s: offset_y=%.2f, new ypos=%d", attrs->scroll,
            scroll_offset_y, *ypos);
      } else {
        GST_WARNING_OBJECT (overlay,
            "Skipping scroll due to invalid timestamps: " "current_time=%"
            GST_TIME_FORMAT ", span_start=%" GST_TIME_FORMAT,
            GST_TIME_ARGS (current_time), GST_TIME_ARGS (span->start_time));
      }
    }

    /* Clamp to video bounds */
    *xpos = CLAMP (*xpos, 0, overlay->width - span->ink_rect.width);
    *ypos = CLAMP (*ypos, 0, overlay->height - span->ink_rect.height);
    GST_DEBUG_OBJECT (overlay,
        "Using WebVTT positioning: cue_align='%s', align='%s', region_width=%.1fpx, "
        "regionanchor=(%.1f%%,%.1f%%), viewportanchor=(%.1f%%,%.1f%%), "
        "scroll='%s', pos=(%d,%d)", GST_STR_NULL (attrs->cue_align),
        GST_STR_NULL (attrs->align), region_width_px, attrs->regionanchor_x,
        attrs->regionanchor_y, attrs->viewportanchor_x, attrs->viewportanchor_y,
        attrs->scroll, *xpos, *ypos);
  } else {
    GST_DEBUG_OBJECT (overlay,
        "Using fallback positioning: no valid WebVTT positioning attributes (valid=%d)",
        attrs->valid);
    /* Fallback to default alignment logic, using bottom-center for non-positioned cues */
    switch (overlay->halign) {
      case GST_BASE_TEXT_OVERLAY_HALIGN_LEFT:
        *xpos = overlay->xpad;
        break;
      case GST_BASE_TEXT_OVERLAY_HALIGN_CENTER:
        *xpos = (overlay->width - width) / 2;
        break;
      case GST_BASE_TEXT_OVERLAY_HALIGN_RIGHT:
        *xpos = overlay->width - width - overlay->xpad;
        break;
      case GST_BASE_TEXT_OVERLAY_HALIGN_POS:
        *xpos = (gint) (overlay->width * overlay->xpos) - width / 2;
        *xpos = CLAMP (*xpos, 0, overlay->width - width);
        break;
      case GST_BASE_TEXT_OVERLAY_HALIGN_ABSOLUTE:
        *xpos = (overlay->width - width) * overlay->xpos;
        break;
      default:
        *xpos = 0;
        break;
    }
    *xpos += overlay->deltax;
    switch (overlay->valign) {
      case GST_BASE_TEXT_OVERLAY_VALIGN_BOTTOM:
        *ypos = overlay->height - height - overlay->ypad;
        break;
      case GST_BASE_TEXT_OVERLAY_VALIGN_BASELINE:
        *ypos = overlay->height - height - overlay->ypad;
        break;
      case GST_BASE_TEXT_OVERLAY_VALIGN_TOP:
        *ypos = overlay->ypad;
        break;
      case GST_BASE_TEXT_OVERLAY_VALIGN_POS:
        *ypos = (gint) (overlay->height * overlay->ypos) - height / 2;
        *ypos = CLAMP (*ypos, 0, overlay->height - height);
        break;
      case GST_BASE_TEXT_OVERLAY_VALIGN_ABSOLUTE:
        *ypos = (overlay->height - height) * overlay->ypos;
        break;
      case GST_BASE_TEXT_OVERLAY_VALIGN_CENTER:
        *ypos = (overlay->height - height) / 2;
        break;
      default:
        *ypos = overlay->ypad;
        break;
    }

    /* Force bottom alignment for non-positioned cues */
    *ypos = overlay->height - height - overlay->ypad;
    *ypos += overlay->deltay;

    /* Apply CSS text-align for WebVTT cues */
    if (attrs->valid && attrs->align && *attrs->align != '\0') {
      if (g_strcmp0 (attrs->align, "left") == 0) {
        *xpos = overlay->xpad;
      } else if (g_strcmp0 (attrs->align, "center") == 0) {
        *xpos = (overlay->width - width) / 2;
      } else if (g_strcmp0 (attrs->align, "right") == 0
          || g_strcmp0 (attrs->align, "end") == 0) {
        *xpos = overlay->width - width - overlay->xpad;
      }
      GST_DEBUG_OBJECT (overlay,
          "Applied CSS align=%s in fallback, adjusted xpos=%d", attrs->align,
          *xpos);
    }

    GST_DEBUG_OBJECT (overlay,
        "Using fallback positioning: halign=%d, valign=bottom, pos=(%d,%d)",
        overlay->halign, *xpos, *ypos);
  }

  span->text_x = *xpos;
  span->text_y = *ypos;
  GST_DEBUG_OBJECT (overlay, "Final overlay position: (%d, %d)", *xpos, *ypos);
}



  /* Helper compare function */
static gint
compare_counters (gconstpointer a, gconstpointer b)
{
  guint aa = GPOINTER_TO_UINT (a);
  guint bb = GPOINTER_TO_UINT (b);
  return (aa > bb) - (aa < bb);
}



static void
gst_base_text_overlay_set_composition (GstBaseTextOverlay * overlay)
{
  static gint alt_idx = 0;
  GstVideoOverlayComposition *final_composition = NULL;
  gboolean composition_changed = FALSE;
  GHashTable *reused_rectangles =
      g_hash_table_new (g_direct_hash, g_direct_equal);
  GList *current_counters = NULL;
  GList *prev_counters = NULL;
  GList *tmp;
  gboolean counters_match = TRUE;
  GstClockTime current_time = overlay->segment.position;

  GST_DEBUG_OBJECT (overlay,
      "Starting composition update at time %" GST_TIME_FORMAT,
      GST_TIME_ARGS (current_time));

  /* Validate overlay object */
  if (!GST_IS_BASE_TEXT_OVERLAY (overlay)) {
    GST_ERROR_OBJECT (overlay, "Invalid overlay object");
    g_hash_table_destroy (reused_rectangles);
    return;
  }

  GST_BASE_TEXT_OVERLAY_LOCK (overlay);
  /* Check if text_spans is valid */
  if (!overlay->text_spans) {
    GST_DEBUG_OBJECT (overlay,
        "text_spans is empty, creating empty composition");
    final_composition = gst_video_overlay_composition_new (NULL);
    goto update_composition;
  }

  /* Validate text_spans list integrity */
  for (GList * l = overlay->text_spans; l; l = l->next) {
    if (!l || !l->data) {
      GST_WARNING_OBJECT (overlay,
          "Found invalid node in text_spans at %p, clearing list", l);
      g_list_free_full (overlay->text_spans,
          (GDestroyNotify) gst_base_text_overlay_text_span_clear);
      overlay->text_spans = NULL;
      final_composition = gst_video_overlay_composition_new (NULL);
      goto update_composition;
    }
  }

  /* Collect current counters */
  for (GList * l = overlay->text_spans; l; l = l->next) {
    GstBaseTextOverlayTextSpan *span = (GstBaseTextOverlayTextSpan *) l->data;
    if (!span || !span->attrs.cue_id || !span->pango_markup
        || !span->attrs.valid) {
      GST_WARNING_OBJECT (overlay,
          "Invalid span at %p: cue_id=%p, pango_markup=%p, valid=%d", span,
          span ? span->attrs.cue_id : NULL, span ? span->pango_markup : NULL,
          span ? span->attrs.valid : 0);
      continue;
    }
    current_counters =
        g_list_append (current_counters,
        GUINT_TO_POINTER (span->attrs.counter));
    GST_DEBUG_OBJECT (overlay,
        "Current span: counter=%u, ID=%s, need_render=%d, text_image=%p",
        span->attrs.counter, GST_STR_NULL (span->attrs.cue_id),
        span->need_render, span->text_image);
  }
  current_counters =
      g_list_sort (current_counters, (GCompareFunc) compare_counters);

  /* Collect previous counters */
  for (GList * l = overlay->prev_text_spans; l; l = l->next) {
    GstBaseTextOverlayTextSpan *span = (GstBaseTextOverlayTextSpan *) l->data;
    if (!l || !l->data || !span || !span->attrs.cue_id || !span->pango_markup
        || !span->attrs.valid) {
      GST_WARNING_OBJECT (overlay,
          "Invalid prev span at %p: cue_id=%p, pango_markup=%p, valid=%d", span,
          span ? span->attrs.cue_id : NULL, span ? span->pango_markup : NULL,
          span ? span->attrs.valid : 0);
      continue;
    }
    prev_counters =
        g_list_append (prev_counters, GUINT_TO_POINTER (span->attrs.counter));
    GST_DEBUG_OBJECT (overlay, "Prev span: counter=%u, ID=%s",
        span->attrs.counter, GST_STR_NULL (span->attrs.cue_id));
  }
  prev_counters = g_list_sort (prev_counters, (GCompareFunc) compare_counters);

  /* Compare counters */
  tmp = current_counters;
  for (GList * l = prev_counters; l && tmp; l = l->next, tmp = tmp->next) {
    if (GPOINTER_TO_UINT (l->data) != GPOINTER_TO_UINT (tmp->data)) {
      counters_match = FALSE;
      GST_DEBUG_OBJECT (overlay, "Counter mismatch: prev %u != current %u",
          GPOINTER_TO_UINT (l->data), GPOINTER_TO_UINT (tmp->data));
      break;
    }
  }
  if (g_list_length (current_counters) != g_list_length (prev_counters)) {
    counters_match = FALSE;
    GST_DEBUG_OBJECT (overlay,
        "Counter list length mismatch: current %d, prev %d",
        g_list_length (current_counters), g_list_length (prev_counters));
  }
  g_list_free (current_counters);
  g_list_free (prev_counters);

  /* Check for scrolling spans */
  gboolean has_scrolling = FALSE;
  for (GList * l = overlay->text_spans; l; l = l->next) {
    GstBaseTextOverlayTextSpan *span = (GstBaseTextOverlayTextSpan *) l->data;
    if (!l || !l->data || !span || !span->attrs.cue_id || !span->pango_markup
        || !span->attrs.valid) {
      GST_WARNING_OBJECT (overlay,
          "Invalid span (scroll check) at %p: cue_id=%p, pango_markup=%p, valid=%d",
          span, span ? span->attrs.cue_id : NULL,
          span ? span->pango_markup : NULL, span ? span->attrs.valid : 0);
      continue;
    }
    if (g_strcmp0 (span->attrs.scroll, "up") == 0 ||
        g_strcmp0 (span->attrs.scroll, "down") == 0) {
      has_scrolling = TRUE;
      GST_DEBUG_OBJECT (overlay,
          "Scrolling detected for span ID %s (scroll: %s)",
          GST_STR_NULL (span->attrs.cue_id), span->attrs.scroll);
      break;
    }
  }

  if (counters_match && overlay->prev_composition && !has_scrolling) {
    GST_DEBUG_OBJECT (overlay,
        "Counters match and no scrolling, keeping cached composition");
    g_hash_table_destroy (reused_rectangles);
    GST_BASE_TEXT_OVERLAY_UNLOCK (overlay);
    return;
  }

  GST_DEBUG_OBJECT (overlay,
      "Rebuilding composition (counters_match: %d, has_scrolling: %d)",
      counters_match, has_scrolling);

  /* Process current text spans */
  GList *valid_spans = NULL;
  for (GList * l = overlay->text_spans; l; l = l->next) {
    GstBaseTextOverlayTextSpan *span;
    GstVideoOverlayComposition *span_composition = NULL;
    GstVideoOverlayRectangle *rectangle = NULL, *alt_rect = NULL;

    if (!l || !l->data) {
      GST_WARNING_OBJECT (overlay,
          "NULL node or data in text_spans at %p, skipping", l);
      continue;
    }
    span = (GstBaseTextOverlayTextSpan *) l->data;
    if (!span || !span->attrs.cue_id || !span->pango_markup
        || !span->attrs.valid) {
      GST_WARNING_OBJECT (overlay,
          "Invalid span at %p: cue_id=%p, pango_markup=%p, valid=%d", span,
          span ? span->attrs.cue_id : NULL, span ? span->pango_markup : NULL,
          span ? span->attrs.valid : 0);
      continue;
    }

    /* Check if text_image is valid */
    if (!span->text_image) {
      GST_DEBUG_OBJECT (overlay, "No text image for span ID %s, skipping",
          GST_STR_NULL (span->attrs.cue_id));
      continue;
    }

    /* Validate rectangles */
    gboolean span_valid = span->logical_rect.width > 0
        && span->logical_rect.height > 0 && span->ink_rect.width > 0
        && span->ink_rect.height > 0;
    if (!span_valid) {
      GST_WARNING_OBJECT (overlay, "Invalid rectangles for span ID %s: "
          "logical_rect=(%d,%d,%d,%d), ink_rect=(%d,%d,%d,%d)",
          GST_STR_NULL (span->attrs.cue_id),
          span->logical_rect.x, span->logical_rect.y,
          span->logical_rect.width, span->logical_rect.height,
          span->ink_rect.x, span->ink_rect.y,
          span->ink_rect.width, span->ink_rect.height);
      continue;
    }

    valid_spans = g_list_append (valid_spans, span);

    gint xpos, ypos, alt_xpos, alt_ypos;
    gchar *span_id;

    if (!span->text_image) {
      GST_DEBUG_OBJECT (overlay, "No text image for span with ID %s, skipping",
          GST_STR_NULL (span->attrs.cue_id));
      continue;
    }

    /* Use temporary span ID */
    span_id =
        span->attrs.cue_id ? g_strdup (span->
        attrs.cue_id) : g_strdup_printf ("span_%p", span);
    GST_DEBUG_OBJECT (overlay,
        "Processing span ID %s (need_render: %d, scroll: %s)", span_id,
        span->need_render, GST_STR_NULL (span->attrs.scroll));

    /* Calculate position with current time */
    gst_base_text_overlay_get_pos (overlay, span, &xpos, &ypos, current_time);
    GST_DEBUG_OBJECT (overlay, "Calculated position for span ID %s: (%d, %d)",
        span_id, xpos, ypos);

    gint render_width = span->ink_rect.width;
    gint render_height = span->ink_rect.height;

    /* Create new rectangle for the span */
    span->text_image = gst_buffer_make_writable (span->text_image);
    if (!span->text_image) {
      GST_WARNING_OBJECT (overlay,
          "Failed to make text_image writable for span ID %s", span_id);
      g_free (span_id);
      continue;
    }
    gst_buffer_add_video_meta (span->text_image,
        GST_VIDEO_FRAME_FLAG_NONE,
        GST_VIDEO_OVERLAY_COMPOSITION_FORMAT_RGB,
        span->text_width, span->text_height);
    rectangle = gst_video_overlay_rectangle_new_raw (span->text_image,
        xpos, ypos,
        render_width,
        render_height, GST_VIDEO_OVERLAY_FORMAT_FLAG_PREMULTIPLIED_ALPHA);
    GST_DEBUG_OBJECT (overlay, "Created rectangle for span ID %s at (%d, %d)",
        span_id, xpos, ypos);

    /* Create or update span composition */
    span_composition = gst_video_overlay_composition_new (rectangle);
    g_hash_table_insert (overlay->span_compositions, g_strdup (span_id),
        span_composition);
    composition_changed = TRUE;
    GST_DEBUG_OBJECT (overlay, "Inserted/updated span composition for ID %s",
        span_id);

    /* Handle alternate rendering if enabled */
    if (overlay->alt_render && rectangle) {
      gint num_x = (overlay->window_width - xpos) / render_width;
      gint num_y = (overlay->window_height - ypos) / render_height;
      if (num_x < 2 && num_y < 2) {
        GST_ERROR_OBJECT (overlay,
            "Not enough space for alternate position for span ID %s", span_id);
      } else {
        alt_xpos = xpos + (alt_idx / num_y) * render_width;
        alt_ypos = ypos + (alt_idx % num_y) * render_height;
        GstBuffer *alt_text_image =
            gst_buffer_make_writable (gst_buffer_ref (span->text_image));
        if (alt_text_image) {
          alt_rect = gst_video_overlay_rectangle_new_raw (alt_text_image,
              alt_xpos,
              alt_ypos,
              render_width,
              render_height, GST_VIDEO_OVERLAY_FORMAT_FLAG_PREMULTIPLIED_ALPHA);
          gst_buffer_unref (alt_text_image);
          GST_DEBUG_OBJECT (overlay,
              "Created alternate rectangle for span ID %s at (%d, %d)", span_id,
              alt_xpos, alt_ypos);
          gst_video_overlay_composition_add_rectangle (span_composition,
              alt_rect);
          gst_video_overlay_rectangle_unref (alt_rect);
        } else {
          GST_WARNING_OBJECT (overlay,
              "Failed to make writable copy for alternate rectangle for span ID %s",
              span_id);
        }
        alt_idx++;
        alt_idx %= (num_x * num_y);
      }
    }

    if (overlay->composition)
      gst_video_overlay_composition_unref (overlay->composition);
    overlay->composition = gst_video_overlay_composition_new (rectangle);

    if (rectangle) {
      if (!final_composition) {
        final_composition = gst_video_overlay_composition_new (rectangle);
      } else {
        gst_video_overlay_composition_add_rectangle (final_composition,
            rectangle);
      }
      gst_video_overlay_rectangle_unref (rectangle);
    }

    g_free (span_id);
  }

update_composition:
  /* Create an empty composition if no spans */
  if (!final_composition) {
    final_composition = gst_video_overlay_composition_new (NULL);
    GST_DEBUG_OBJECT (overlay, "Created empty final composition");
  }

  /* Update previous spans for comparison */
  g_list_free_full (overlay->prev_text_spans,
      (GDestroyNotify) gst_base_text_overlay_text_span_clear);
  overlay->prev_text_spans =
      g_list_copy_deep (valid_spans,
      (GCopyFunc) gst_base_text_overlay_text_span_copy, NULL);
  g_list_free (valid_spans);
  GST_DEBUG_OBJECT (overlay, "Updated prev_text_spans (length: %d)",
      g_list_length (overlay->prev_text_spans));

  /* Store the final composition */
  if (composition_changed) {
    GST_DEBUG_OBJECT (overlay,
        "Composition changed, updating final composition");
    if (overlay->prev_composition) {
      gst_video_overlay_composition_unref (overlay->prev_composition);
    }
    overlay->prev_composition = final_composition;
  } else {
    gst_video_overlay_composition_unref (final_composition);
  }

  g_hash_table_destroy (reused_rectangles);
  GST_BASE_TEXT_OVERLAY_UNLOCK (overlay);
}


static gboolean
gst_text_overlay_filter_foreground_attr (PangoAttribute * attr, gpointer data)
{
  if (attr->klass->type == PANGO_ATTR_FOREGROUND) {
    return FALSE;
  } else {
    return TRUE;
  }
}

static void
gst_base_text_overlay_render_pangocairo (GstBaseTextOverlay * overlay,
    GstBaseTextOverlayTextSpan * span, const gchar * string, gint textlen)
{
  cairo_t *cr;
  cairo_surface_t *surface;
  PangoRectangle ink_rect, logical_rect;
  cairo_matrix_t cairo_matrix;
  gint unscaled_width, unscaled_height;
  gint width, height;
  gboolean full_width = FALSE;
  double scalef_x = 1.0, scalef_y = 1.0;
  double a, r, g, b;
  gdouble shadow_offset = 0.0;
  gdouble outline_offset = 0.0;
  gint xpad = 0, ypad = 0;
  GstBuffer *buffer;
  GstMapInfo map;
  GstBaseTextOverlayWebVTTAttributes *attrs = &span->attrs;

  if (overlay->use_vertical_render) {
    pango_context_set_base_gravity (overlay->pango_context, PANGO_GRAVITY_EAST);
  }

  if (overlay->auto_adjust_size) {
    /* 640 pixel is default */
    scalef_x = scalef_y = (double) (overlay->width) / DEFAULT_SCALE_BASIS;
  }

  if (overlay->scale_mode != GST_BASE_TEXT_OVERLAY_SCALE_MODE_NONE) {
    gint par_n = 1, par_d = 1;

    switch (overlay->scale_mode) {
      case GST_BASE_TEXT_OVERLAY_SCALE_MODE_PAR:
        par_n = overlay->info.par_n;
        par_d = overlay->info.par_d;
        break;
      case GST_BASE_TEXT_OVERLAY_SCALE_MODE_DISPLAY:
        /* (width * par_n) / (height * par_d) = (display_w / display_h) */
        if (!gst_util_fraction_multiply (overlay->window_width,
                overlay->window_height, overlay->height, overlay->width,
                &par_n, &par_d)) {
          GST_WARNING_OBJECT (overlay,
              "Can't figure out display ratio, defaulting to 1:1");
          par_n = par_d = 1;
        }
        break;
      case GST_BASE_TEXT_OVERLAY_SCALE_MODE_USER:
        par_n = overlay->scale_par_n;
        par_d = overlay->scale_par_d;
        break;
      default:
        break;
    }
    /* sanitize */
    if (!par_n || !par_d)
      par_n = par_d = 1;
    /* compensate later scaling as would be done for a par_n / par_d p-a-r;
     * apply all scaling to y so as to allow for predictable text width
     * layout independent of the presentation aspect scaling */
    if (overlay->use_vertical_render) {
      scalef_y *= ((gdouble) par_d) / ((gdouble) par_n);
    } else {
      scalef_y *= ((gdouble) par_n) / ((gdouble) par_d);
    }
    GST_DEBUG_OBJECT (overlay,
        "compensate scaling mode %d par %d/%d, scale %f, %f",
        overlay->scale_mode, par_n, par_d, scalef_x, scalef_y);
  }

  if (overlay->draw_shadow)
    shadow_offset = ceil (overlay->shadow_offset);

  /* This value is uses as cairo line width, which is the diameter of a pen
   * that is circular. That's why only half of it is used to offset */
  if (overlay->draw_outline)
    outline_offset = ceil (overlay->outline_offset);

  if (overlay->halign == GST_BASE_TEXT_OVERLAY_HALIGN_LEFT ||
      overlay->halign == GST_BASE_TEXT_OVERLAY_HALIGN_RIGHT)
    xpad = overlay->xpad;

  if (overlay->valign == GST_BASE_TEXT_OVERLAY_VALIGN_TOP ||
      overlay->valign == GST_BASE_TEXT_OVERLAY_VALIGN_BOTTOM)
    ypad = overlay->ypad;

  pango_layout_set_width (overlay->layout, -1);
  /* set text on pango layout */
  pango_layout_set_markup (overlay->layout, string, textlen);

  /* get subtitle image size */
  pango_layout_get_pixel_extents (overlay->layout, &ink_rect, &logical_rect);

  /* Apply WebVTT region width if available */
  if (attrs->valid) {
    /* Use region width from WebVTT (e.g., 50.0% of video width) */
    unscaled_width = overlay->width * (attrs->region_width / 100.0);
    unscaled_width -= (shadow_offset + outline_offset); /* Account for shadow/outline */
    gst_base_text_overlay_set_wrap_mode (overlay, unscaled_width);
    pango_layout_get_pixel_extents (overlay->layout, &ink_rect, &logical_rect);
    GST_DEBUG_OBJECT (overlay, "Set layout width to WebVTT region width: %dpx",
        unscaled_width);
  }

  unscaled_width = ink_rect.width + shadow_offset + outline_offset;
  width = ceil (unscaled_width * scalef_x);

  /*
   * subtitle image width can be larger then overlay width
   * so rearrange overlay wrap mode.
   */
  if (overlay->use_vertical_render) {
    if (width + ypad > overlay->height) {
      width = overlay->height - ypad;
      full_width = TRUE;
    }
  } else if (width + xpad > overlay->width) {
    width = overlay->width - xpad;
    full_width = TRUE;
  }

  if (full_width) {
    unscaled_width = width / scalef_x;
    gst_base_text_overlay_set_wrap_mode (overlay,
        unscaled_width - shadow_offset - outline_offset);
    pango_layout_get_pixel_extents (overlay->layout, &ink_rect, &logical_rect);

    unscaled_width = ink_rect.width + shadow_offset + outline_offset;
    width = ceil (unscaled_width * scalef_x);
  }

  unscaled_height = ink_rect.height + shadow_offset + outline_offset;
  height = ceil (unscaled_height * scalef_y);

  if (overlay->use_vertical_render) {
    if (height + xpad > overlay->width) {
      height = overlay->width - xpad;
      unscaled_height = width / scalef_y;
    }
  } else if (height + ypad > overlay->height) {
    height = overlay->height - ypad;
    unscaled_height = height / scalef_y;
  }

  GST_DEBUG_OBJECT (overlay, "Rendering with ink rect (%d, %d) %dx%d and "
      "logical rect (%d, %d) %dx%d", ink_rect.x, ink_rect.y, ink_rect.width,
      ink_rect.height, logical_rect.x, logical_rect.y, logical_rect.width,
      logical_rect.height);
  GST_DEBUG_OBJECT (overlay, "Rendering with width %d and height %d "
      "(shadow %f, outline %f)", unscaled_width, unscaled_height,
      shadow_offset, outline_offset);

  /* Save and scale the rectangles so get_pos() can place the text */
  span->ink_rect.x =
      ceil ((ink_rect.x - ceil (outline_offset / 2.0l)) * scalef_x);
  span->ink_rect.y =
      ceil ((ink_rect.y - ceil (outline_offset / 2.0l)) * scalef_y);
  span->ink_rect.width = width;
  span->ink_rect.height = height;

  span->logical_rect.x =
      ceil ((logical_rect.x - ceil (outline_offset / 2.0l)) * scalef_x);
  span->logical_rect.y =
      ceil ((logical_rect.y - ceil (outline_offset / 2.0l)) * scalef_y);
  span->logical_rect.width =
      ceil ((logical_rect.width + shadow_offset + outline_offset) * scalef_x);
  span->logical_rect.height =
      ceil ((logical_rect.height + shadow_offset + outline_offset) * scalef_y);

  /* flip the rectangle if doing vertical render */
  if (overlay->use_vertical_render) {
    PangoRectangle tmp = span->ink_rect;

    span->ink_rect.x = tmp.y;
    span->ink_rect.y = tmp.x;
    span->ink_rect.width = tmp.height;
    span->ink_rect.height = tmp.width;
    span->ink_rect.x += span->ink_rect.width;

    tmp = span->logical_rect;
    span->logical_rect.x = tmp.y;
    span->logical_rect.y = tmp.x;
    span->logical_rect.width = tmp.height;
    span->logical_rect.height = tmp.width;
    span->logical_rect.x += span->logical_rect.width;
  }

  /* scale to reported window size */
  width = ceil (width * overlay->render_scale);
  height = ceil (height * overlay->render_scale);
  scalef_x *= overlay->render_scale;
  scalef_y *= overlay->render_scale;

  if (width <= 0 || height <= 0) {
    GST_DEBUG_OBJECT (overlay,
        "Overlay is outside video frame. Skipping text rendering");
    return;
  }

  if (unscaled_height <= 0 || unscaled_width <= 0) {
    GST_DEBUG_OBJECT (overlay,
        "Overlay is outside video frame. Skipping text rendering");
    return;
  }
  /* Prepare the transformation matrix. Note that the transformation happens
   * in reverse order. So for horizontal text, we will translate and then
   * scale. This is important to understand which scale shall be used. */
  /* So, as this init'ed scale happens last, when the rectangle has already
   * been rotated, the scaling applied to text height (up to now),
   * has to be applied along the x-axis */
  if (overlay->use_vertical_render) {
    double tmp;

    tmp = scalef_x;
    scalef_x = scalef_y;
    scalef_y = tmp;
  }
  cairo_matrix_init_scale (&cairo_matrix, scalef_x, scalef_y);

  if (overlay->use_vertical_render) {
    gint tmp;

    /* translate to the center of the image, rotate, and translate the rotated
     * image back to the right place */
    cairo_matrix_translate (&cairo_matrix, unscaled_height / 2.0l,
        unscaled_width / 2.0l);
    /* 90 degree clockwise rotation which is PI / 2 in radiants */
    cairo_matrix_rotate (&cairo_matrix, G_PI_2);
    cairo_matrix_translate (&cairo_matrix, -(unscaled_width / 2.0l),
        -(unscaled_height / 2.0l));

    /* Swap width and height */
    tmp = height;
    height = width;
    width = tmp;
  }

  cairo_matrix_translate (&cairo_matrix,
      ceil (outline_offset / 2.0l) - ink_rect.x,
      ceil (outline_offset / 2.0l) - ink_rect.y);

  /* reallocate overlay buffer */
  buffer = gst_buffer_new_and_alloc (4 * width * height);
  gst_buffer_replace (&span->text_image, buffer);
  gst_buffer_unref (buffer);

  gst_buffer_map (buffer, &map, GST_MAP_READWRITE);
  surface = cairo_image_surface_create_for_data (map.data,
      CAIRO_FORMAT_ARGB32, width, height, width * 4);
  cr = cairo_create (surface);

  /* clear surface */
  cairo_set_operator (cr, CAIRO_OPERATOR_CLEAR);
  cairo_paint (cr);

  cairo_set_operator (cr, CAIRO_OPERATOR_OVER);

  /* apply transformations */
  cairo_set_matrix (cr, &cairo_matrix);

  /* FIXME: We use show_layout everywhere except for the surface
   * because it's really faster and internally does all kinds of
   * caching. Unfortunately we have to paint to a cairo path for
   * the outline and this is slow. Once Pango supports user fonts
   * we should use them, see
   * https://bugzilla.gnome.org/show_bug.cgi?id=598695
   *
   * Idea would the be, to create a cairo user font that
   * does shadow, outline, text painting in the
   * render_glyph function.
   */

  /* draw shadow text */
  if (overlay->draw_shadow) {
    PangoAttrList *origin_attr, *filtered_attr, *temp_attr;

    /* Store a ref on the original attributes for later restoration */
    origin_attr =
        pango_attr_list_ref (pango_layout_get_attributes (overlay->layout));
    /* Take a copy of the original attributes, because pango_attr_list_filter
     * modifies the passed list */
    temp_attr = pango_attr_list_copy (origin_attr);
    filtered_attr =
        pango_attr_list_filter (temp_attr,
        gst_text_overlay_filter_foreground_attr, NULL);
    pango_attr_list_unref (temp_attr);

    cairo_save (cr);
    cairo_translate (cr, overlay->shadow_offset, overlay->shadow_offset);
    cairo_set_source_rgba (cr, 0.0, 0.0, 0.0, 0.5);
    pango_layout_set_attributes (overlay->layout, filtered_attr);
    pango_cairo_show_layout (cr, overlay->layout);
    pango_layout_set_attributes (overlay->layout, origin_attr);
    pango_attr_list_unref (filtered_attr);
    pango_attr_list_unref (origin_attr);
    cairo_restore (cr);
  }

  /* draw outline text */
  if (overlay->draw_outline) {
    a = (overlay->outline_color >> 24) & 0xff;
    r = (overlay->outline_color >> 16) & 0xff;
    g = (overlay->outline_color >> 8) & 0xff;
    b = (overlay->outline_color >> 0) & 0xff;

    cairo_save (cr);
    cairo_set_source_rgba (cr, r / 255.0, g / 255.0, b / 255.0, a / 255.0);
    cairo_set_line_width (cr, overlay->outline_offset);
    pango_cairo_layout_path (cr, overlay->layout);
    cairo_stroke (cr);
    cairo_restore (cr);
  }

  a = (overlay->color >> 24) & 0xff;
  r = (overlay->color >> 16) & 0xff;
  g = (overlay->color >> 8) & 0xff;
  b = (overlay->color >> 0) & 0xff;

  /* draw text */
  cairo_save (cr);
  cairo_set_source_rgba (cr, r / 255.0, g / 255.0, b / 255.0, a / 255.0);
  pango_cairo_show_layout (cr, overlay->layout);
  cairo_restore (cr);

  cairo_destroy (cr);
  cairo_surface_destroy (surface);
  gst_buffer_unmap (buffer, &map);
  if (width != 0)
    span->text_width = width;
  if (height != 0)
    span->text_height = height;
}

static inline void
gst_base_text_overlay_shade_planar_Y (GstBaseTextOverlay * overlay,
    GstVideoFrame * dest, gint x0, gint x1, gint y0, gint y1)
{
  gint i, j, dest_stride;
  guint8 *dest_ptr;

  dest_stride = dest->info.stride[0];
  dest_ptr = dest->data[0];

  for (i = y0; i < y1; ++i) {
    for (j = x0; j < x1; ++j) {
      gint y = dest_ptr[(i * dest_stride) + j] - overlay->shading_value;

      dest_ptr[(i * dest_stride) + j] = CLAMP (y, 0, 255);
    }
  }
}

static inline void
gst_base_text_overlay_shade_packed_Y (GstBaseTextOverlay * overlay,
    GstVideoFrame * dest, gint x0, gint x1, gint y0, gint y1)
{
  gint i, j;
  guint dest_stride, pixel_stride;
  guint8 *dest_ptr;

  dest_stride = GST_VIDEO_FRAME_COMP_STRIDE (dest, 0);
  dest_ptr = GST_VIDEO_FRAME_COMP_DATA (dest, 0);
  pixel_stride = GST_VIDEO_FRAME_COMP_PSTRIDE (dest, 0);

  if (x0 != 0)
    x0 = GST_VIDEO_FORMAT_INFO_SCALE_WIDTH (dest->info.finfo, 0, x0);
  if (x1 != 0)
    x1 = GST_VIDEO_FORMAT_INFO_SCALE_WIDTH (dest->info.finfo, 0, x1);

  if (y0 != 0)
    y0 = GST_VIDEO_FORMAT_INFO_SCALE_HEIGHT (dest->info.finfo, 0, y0);
  if (y1 != 0)
    y1 = GST_VIDEO_FORMAT_INFO_SCALE_HEIGHT (dest->info.finfo, 0, y1);

  for (i = y0; i < y1; i++) {
    for (j = x0; j < x1; j++) {
      gint y;
      gint y_pos;

      y_pos = (i * dest_stride) + j * pixel_stride;
      y = dest_ptr[y_pos] - overlay->shading_value;

      dest_ptr[y_pos] = CLAMP (y, 0, 255);
    }
  }
}

#define gst_base_text_overlay_shade_BGRx gst_base_text_overlay_shade_xRGB
#define gst_base_text_overlay_shade_RGBx gst_base_text_overlay_shade_xRGB
#define gst_base_text_overlay_shade_xBGR gst_base_text_overlay_shade_xRGB
static inline void
gst_base_text_overlay_shade_xRGB (GstBaseTextOverlay * overlay,
    GstVideoFrame * dest, gint x0, gint x1, gint y0, gint y1)
{
  gint i, j;
  guint8 *dest_ptr;
  guint stride;

  dest_ptr = GST_VIDEO_FRAME_PLANE_DATA (dest, 0);
  stride = GST_VIDEO_FRAME_PLANE_STRIDE (dest, 0);

  for (i = y0; i < y1; i++) {
    for (j = x0; j < x1; j++) {
      gint y, y_pos, k;

      y_pos = (i * stride) + j * 4;
      for (k = 0; k < 4; k++) {
        y = dest_ptr[y_pos + k] - overlay->shading_value;
        dest_ptr[y_pos + k] = CLAMP (y, 0, 255);
      }
    }
  }
}

/* FIXME: orcify */
static void
gst_base_text_overlay_shade_rgb24 (GstBaseTextOverlay * overlay,
    GstVideoFrame * frame, gint x0, gint x1, gint y0, gint y1)
{
  const int pstride = 3;
  gint y, x, stride, shading_val, tmp;
  guint8 *p;

  shading_val = -overlay->shading_value;
  stride = GST_VIDEO_FRAME_PLANE_STRIDE (frame, 0);

  for (y = y0; y < y1; ++y) {
    p = GST_VIDEO_FRAME_PLANE_DATA (frame, 0);
    p += (y * stride) + (x0 * pstride);
    for (x = x0; x < x1; ++x) {
      tmp = *p + shading_val;
      *p++ = CLAMP (tmp, 0, 255);
      tmp = *p + shading_val;
      *p++ = CLAMP (tmp, 0, 255);
      tmp = *p + shading_val;
      *p++ = CLAMP (tmp, 0, 255);
    }
  }
}

static void
gst_base_text_overlay_shade_IYU1 (GstBaseTextOverlay * overlay,
    GstVideoFrame * frame, gint x0, gint x1, gint y0, gint y1)
{
  gint y, x, stride, shading_val, tmp;
  guint8 *p;

  shading_val = -overlay->shading_value;
  stride = GST_VIDEO_FRAME_PLANE_STRIDE (frame, 0);

  /* IYU1: packed 4:1:1 YUV (Cb-Y0-Y1-Cr-Y2-Y3 ...) */
  for (y = y0; y < y1; ++y) {
    p = GST_VIDEO_FRAME_PLANE_DATA (frame, 0);
    /* move to Y0 or Y1 (we pretend the chroma is the last of the 3 bytes) */
    /* FIXME: we're not pixel-exact here if x0 is an odd number, but it's
     * unlikely anyone will notice.. */
    p += (y * stride) + ((x0 / 2) * 3) + 1;
    for (x = x0; x < x1; x += 2) {
      tmp = *p + shading_val;
      *p++ = CLAMP (tmp, 0, 255);
      tmp = *p + shading_val;
      *p++ = CLAMP (tmp, 0, 255);
      /* skip chroma */
      p++;
    }
  }
}

#define ARGB_SHADE_FUNCTION(name, OFFSET)	\
static inline void \
gst_base_text_overlay_shade_##name (GstBaseTextOverlay * overlay, GstVideoFrame * dest, \
gint x0, gint x1, gint y0, gint y1) \
{ \
  gint i, j;\
  guint8 *dest_ptr;\
  guint stride;\
  \
  dest_ptr = GST_VIDEO_FRAME_PLANE_DATA (dest, 0);\
  stride = GST_VIDEO_FRAME_PLANE_STRIDE (dest, 0);\
  \
  for (i = y0; i < y1; i++) {\
    for (j = x0; j < x1; j++) {\
      gint y, y_pos, k;\
      y_pos = (i * stride) + j * 4;\
      for (k = OFFSET; k < 3+OFFSET; k++) {\
        y = dest_ptr[y_pos + k] - overlay->shading_value;\
        dest_ptr[y_pos + k] = CLAMP (y, 0, 255);\
      }\
    }\
  }\
}
ARGB_SHADE_FUNCTION (ARGB, 1);
ARGB_SHADE_FUNCTION (ABGR, 1);
ARGB_SHADE_FUNCTION (RGBA, 0);
ARGB_SHADE_FUNCTION (BGRA, 0);



static void
gst_base_text_overlay_render_text (GstBaseTextOverlay * overlay,
    const gchar * text, gint textlen)
{
  gchar *string;
  GList *l;

  /* uncommenting will cause final subtitle to not get rendered if it overlaps in time with penultimate subtitile */
  /*
     if (!overlay->need_render) {
     GST_DEBUG_OBJECT (overlay, "Using previously rendered text.");
     return;
     }
   */

  /* -1 is the whole string */
  if (text != NULL && textlen < 0) {
    textlen = strlen (text);
  }

  if (text != NULL) {
    string = g_strndup (text, textlen);
  } else {                      /* empty string */
    string = g_strdup (" ");
  }
  g_strdelimit (string, "\r\t", ' ');
  textlen = strlen (string);
  /* FIXME: should we check for UTF-8 here? */
  GST_DEBUG_OBJECT (overlay, "Rendering '%s'", string);
  for (l = overlay->text_spans; l; l = l->next) {
    GstBaseTextOverlayTextSpan *span = l->data;
    /* uncommenting will cause final subtitle to not get rendered if it overlaps in time with penultimate subtitile */
    /*
       if (!span->need_render) {
       GST_DEBUG_OBJECT (overlay, "Skipping render for unchanged span ID %s",
       GST_STR_NULL (span->attrs.cue_id));
       continue;
       }
     */
    if (span->pango_markup && *span->pango_markup != '\0') {
      gint span_len = strlen (span->pango_markup);
      while (span_len > 0 && (span->pango_markup[span_len - 1] == '\n' ||
              span->pango_markup[span_len - 1] == '\r')) {
        span_len--;
      }
      gst_base_text_overlay_render_pangocairo (overlay, span,
          span->pango_markup, span_len);
    } else {
      gst_base_text_overlay_render_pangocairo (overlay, span, " ", 1);
    }
    span->need_render = FALSE;  /* Reset after rendering */
  }
  g_free (string);
  overlay->need_render = FALSE;
}

/* FIXME: should probably be relative to width/height (adjusted for PAR) */
#define BOX_XPAD  6
#define BOX_YPAD  6

static void
gst_base_text_overlay_shade_background (GstBaseTextOverlay * overlay,
    GstVideoFrame * frame, gint x0, gint x1, gint y0, gint y1)
{
  x0 = CLAMP (x0 - BOX_XPAD, 0, overlay->width);
  x1 = CLAMP (x1 + BOX_XPAD, 0, overlay->width);

  y0 = CLAMP (y0 - BOX_YPAD, 0, overlay->height);
  y1 = CLAMP (y1 + BOX_YPAD, 0, overlay->height);

  switch (overlay->format) {
    case GST_VIDEO_FORMAT_I420:
    case GST_VIDEO_FORMAT_YV12:
    case GST_VIDEO_FORMAT_NV12:
    case GST_VIDEO_FORMAT_NV21:
    case GST_VIDEO_FORMAT_Y41B:
    case GST_VIDEO_FORMAT_Y42B:
    case GST_VIDEO_FORMAT_Y444:
    case GST_VIDEO_FORMAT_YUV9:
    case GST_VIDEO_FORMAT_YVU9:
    case GST_VIDEO_FORMAT_GRAY8:
    case GST_VIDEO_FORMAT_A420:
      gst_base_text_overlay_shade_planar_Y (overlay, frame, x0, x1, y0, y1);
      break;
    case GST_VIDEO_FORMAT_AYUV:
    case GST_VIDEO_FORMAT_UYVY:
    case GST_VIDEO_FORMAT_VYUY:
    case GST_VIDEO_FORMAT_YUY2:
    case GST_VIDEO_FORMAT_v308:
    case GST_VIDEO_FORMAT_IYU2:
      gst_base_text_overlay_shade_packed_Y (overlay, frame, x0, x1, y0, y1);
      break;
    case GST_VIDEO_FORMAT_xRGB:
      gst_base_text_overlay_shade_xRGB (overlay, frame, x0, x1, y0, y1);
      break;
    case GST_VIDEO_FORMAT_xBGR:
      gst_base_text_overlay_shade_xBGR (overlay, frame, x0, x1, y0, y1);
      break;
    case GST_VIDEO_FORMAT_BGRx:
      gst_base_text_overlay_shade_BGRx (overlay, frame, x0, x1, y0, y1);
      break;
    case GST_VIDEO_FORMAT_RGBx:
      gst_base_text_overlay_shade_RGBx (overlay, frame, x0, x1, y0, y1);
      break;
    case GST_VIDEO_FORMAT_ARGB:
      gst_base_text_overlay_shade_ARGB (overlay, frame, x0, x1, y0, y1);
      break;
    case GST_VIDEO_FORMAT_ABGR:
      gst_base_text_overlay_shade_ABGR (overlay, frame, x0, x1, y0, y1);
      break;
    case GST_VIDEO_FORMAT_RGBA:
      gst_base_text_overlay_shade_RGBA (overlay, frame, x0, x1, y0, y1);
      break;
    case GST_VIDEO_FORMAT_BGRA:
      gst_base_text_overlay_shade_BGRA (overlay, frame, x0, x1, y0, y1);
      break;
    case GST_VIDEO_FORMAT_BGR:
    case GST_VIDEO_FORMAT_RGB:
      gst_base_text_overlay_shade_rgb24 (overlay, frame, x0, x1, y0, y1);
      break;
    case GST_VIDEO_FORMAT_IYU1:
      gst_base_text_overlay_shade_IYU1 (overlay, frame, x0, x1, y0, y1);
      break;
    default:
      GST_FIXME_OBJECT (overlay, "implement background shading for format %s",
          gst_video_format_to_string (GST_VIDEO_FRAME_FORMAT (frame)));
      break;
  }
}


static GstFlowReturn
gst_base_text_overlay_push_frame (GstBaseTextOverlay * overlay,
    GstBuffer * video_frame)
{
  GstVideoFrame frame;
  GList *l;
  GstClockTime current_time = GST_BUFFER_TIMESTAMP (video_frame);       /* Use buffer timestamp */

  if (overlay->text_spans == NULL || g_list_length (overlay->text_spans) == 0) {
    GST_DEBUG_OBJECT (overlay, "No text spans to render, pushing buffer as is");
    return gst_pad_push (overlay->srcpad, video_frame);
  }

  /* Update composition for all spans */
  gst_base_text_overlay_set_composition (overlay);

  if (overlay->prev_composition == NULL) {
    GST_DEBUG_OBJECT (overlay, "No composition created, pushing buffer as is");
    return gst_pad_push (overlay->srcpad, video_frame);
  }

  if (gst_pad_check_reconfigure (overlay->srcpad)) {
    if (!gst_base_text_overlay_negotiate (overlay, NULL)) {
      gst_pad_mark_reconfigure (overlay->srcpad);
      gst_buffer_unref (video_frame);
      if (GST_PAD_IS_FLUSHING (overlay->srcpad))
        return GST_FLOW_FLUSHING;
      else
        return GST_FLOW_NOT_NEGOTIATED;
    }
  }

  video_frame = gst_buffer_make_writable (video_frame);

  if (overlay->attach_compo_to_buffer) {
    GST_DEBUG_OBJECT (overlay,
        "Attaching text overlay composition to video buffer");
    gst_buffer_add_video_overlay_composition_meta (video_frame,
        overlay->prev_composition);
    return gst_pad_push (overlay->srcpad, video_frame);
  }

  if (!gst_video_frame_map (&frame, &overlay->info, video_frame,
          GST_MAP_READWRITE)) {
    GST_DEBUG_OBJECT (overlay, "Failed to map video frame");
    gst_buffer_unref (video_frame);
    return GST_FLOW_OK;
  }

  /* Apply shaded background for each text span */
  if (overlay->want_shading) {
    for (l = overlay->text_spans; l; l = l->next) {
      GstBaseTextOverlayTextSpan *span = l->data;
      if (span->text_image) {
        gint xpos, ypos;
        gst_base_text_overlay_get_pos (overlay, span, &xpos, &ypos,
            current_time);
        gst_base_text_overlay_shade_background (overlay, &frame, xpos,
            xpos + span->text_width, ypos, ypos + span->text_height);
      }
    }
  }

  gst_video_overlay_composition_blend (overlay->prev_composition, &frame);

  gst_video_frame_unmap (&frame);

  return gst_pad_push (overlay->srcpad, video_frame);
}



static GstPadLinkReturn
gst_base_text_overlay_text_pad_link (GstPad * pad, GstObject * parent,
    GstPad * peer)
{
  GstBaseTextOverlay *overlay;

  overlay = GST_BASE_TEXT_OVERLAY (parent);
  if (G_UNLIKELY (!overlay))
    return GST_PAD_LINK_REFUSED;

  GST_DEBUG_OBJECT (overlay, "Text pad linked");

  overlay->text_linked = TRUE;

  return GST_PAD_LINK_OK;
}

static void
gst_base_text_overlay_text_pad_unlink (GstPad * pad, GstObject * parent)
{
  GstBaseTextOverlay *overlay;

  /* don't use gst_pad_get_parent() here, will deadlock */
  overlay = GST_BASE_TEXT_OVERLAY (parent);

  GST_DEBUG_OBJECT (overlay, "Text pad unlinked");

  overlay->text_linked = FALSE;

  gst_segment_init (&overlay->text_segment, GST_FORMAT_UNDEFINED);
}

static gboolean
gst_base_text_overlay_text_event (GstPad * pad, GstObject * parent,
    GstEvent * event)
{
  gboolean ret = FALSE;
  GstBaseTextOverlay *overlay = NULL;

  overlay = GST_BASE_TEXT_OVERLAY (parent);

  GST_LOG_OBJECT (pad, "received event %s", GST_EVENT_TYPE_NAME (event));

  switch (GST_EVENT_TYPE (event)) {
    case GST_EVENT_STREAM_START:
      /* Clear any pending EOS and segment on a new stream start */
      GST_BASE_TEXT_OVERLAY_LOCK (overlay);
      GST_INFO_OBJECT (overlay, "text stream-start");
      overlay->text_flushing = FALSE;
      overlay->text_eos = FALSE;
      gst_base_text_overlay_pop_text (overlay);
      gst_segment_init (&overlay->text_segment, GST_FORMAT_TIME);
      GST_BASE_TEXT_OVERLAY_UNLOCK (overlay);
      gst_event_unref (event);
      ret = TRUE;
      break;
    case GST_EVENT_CAPS:
    {
      GstCaps *caps;

      gst_event_parse_caps (event, &caps);
      ret = gst_base_text_overlay_setcaps_txt (overlay, caps);
      gst_event_unref (event);
      break;
    }
    case GST_EVENT_SEGMENT:
    {
      const GstSegment *segment;

      overlay->text_eos = FALSE;

      gst_event_parse_segment (event, &segment);

      if (segment->format == GST_FORMAT_TIME) {
        GST_BASE_TEXT_OVERLAY_LOCK (overlay);
        gst_segment_copy_into (segment, &overlay->text_segment);
        GST_DEBUG_OBJECT (overlay, "TEXT SEGMENT now: %" GST_SEGMENT_FORMAT,
            &overlay->text_segment);
        GST_BASE_TEXT_OVERLAY_UNLOCK (overlay);
      } else {
        GST_ELEMENT_WARNING (overlay, STREAM, MUX, (NULL),
            ("received non-TIME newsegment event on text input"));
      }

      gst_event_unref (event);
      ret = TRUE;

      /* wake up the video chain, it might be waiting for a text buffer or
       * a text segment update */
      GST_BASE_TEXT_OVERLAY_LOCK (overlay);
      GST_BASE_TEXT_OVERLAY_BROADCAST (overlay);
      GST_BASE_TEXT_OVERLAY_UNLOCK (overlay);
      break;
    }
    case GST_EVENT_GAP:
    {
      GstClockTime start, duration;

      gst_event_parse_gap (event, &start, &duration);
      if (GST_CLOCK_TIME_IS_VALID (duration))
        start += duration;
      /* we do not expect another buffer until after gap,
       * so that is our position now */
      overlay->text_segment.position = start;

      /* wake up the video chain, it might be waiting for a text buffer or
       * a text segment update */
      GST_BASE_TEXT_OVERLAY_LOCK (overlay);
      GST_BASE_TEXT_OVERLAY_BROADCAST (overlay);
      GST_BASE_TEXT_OVERLAY_UNLOCK (overlay);

      gst_event_unref (event);
      ret = TRUE;
      break;
    }
    case GST_EVENT_FLUSH_STOP:
      GST_BASE_TEXT_OVERLAY_LOCK (overlay);
      GST_INFO_OBJECT (overlay, "text flush stop");
      overlay->text_flushing = FALSE;
      overlay->text_eos = FALSE;
      gst_base_text_overlay_pop_text (overlay);
      gst_segment_init (&overlay->text_segment, GST_FORMAT_TIME);
      GST_BASE_TEXT_OVERLAY_UNLOCK (overlay);
      gst_event_unref (event);
      ret = TRUE;
      break;
    case GST_EVENT_FLUSH_START:
      GST_BASE_TEXT_OVERLAY_LOCK (overlay);
      GST_INFO_OBJECT (overlay, "text flush start");
      overlay->text_flushing = TRUE;
      GST_BASE_TEXT_OVERLAY_BROADCAST (overlay);
      GST_BASE_TEXT_OVERLAY_UNLOCK (overlay);
      gst_event_unref (event);
      ret = TRUE;
      break;
    case GST_EVENT_EOS:
      GST_BASE_TEXT_OVERLAY_LOCK (overlay);
      overlay->text_eos = TRUE;
      GST_INFO_OBJECT (overlay, "text EOS");
      /* wake up the video chain, it might be waiting for a text buffer or
       * a text segment update */
      GST_BASE_TEXT_OVERLAY_BROADCAST (overlay);
      GST_BASE_TEXT_OVERLAY_UNLOCK (overlay);
      gst_event_unref (event);
      ret = TRUE;
      break;
    default:
      ret = gst_pad_event_default (pad, parent, event);
      break;
  }

  return ret;
}

static gboolean
gst_base_text_overlay_video_event (GstPad * pad, GstObject * parent,
    GstEvent * event)
{
  gboolean ret = FALSE;
  GstBaseTextOverlay *overlay = NULL;

  overlay = GST_BASE_TEXT_OVERLAY (parent);

  GST_DEBUG_OBJECT (pad, "received event %s", GST_EVENT_TYPE_NAME (event));

  switch (GST_EVENT_TYPE (event)) {
    case GST_EVENT_STREAM_START:
      /* Clear any EOS and segment on a new stream */
      GST_BASE_TEXT_OVERLAY_LOCK (overlay);
      GST_INFO_OBJECT (overlay, "video stream-start");
      overlay->video_flushing = FALSE;
      overlay->video_eos = FALSE;
      gst_segment_init (&overlay->segment, GST_FORMAT_TIME);
      GST_BASE_TEXT_OVERLAY_UNLOCK (overlay);
      ret = gst_pad_event_default (pad, parent, event);
      break;
    case GST_EVENT_CAPS:
    {
      GstCaps *caps;

      gst_event_parse_caps (event, &caps);
      ret = gst_base_text_overlay_setcaps (overlay, caps);
      gst_event_unref (event);
      break;
    }
    case GST_EVENT_SEGMENT:
    {
      const GstSegment *segment;

      GST_DEBUG_OBJECT (overlay, "received new segment");

      gst_event_parse_segment (event, &segment);

      if (segment->format == GST_FORMAT_TIME) {
        gst_segment_copy_into (segment, &overlay->segment);
        GST_DEBUG_OBJECT (overlay, "VIDEO SEGMENT now: %" GST_SEGMENT_FORMAT,
            &overlay->segment);
      } else {
        GST_ELEMENT_WARNING (overlay, STREAM, MUX, (NULL),
            ("received non-TIME newsegment event on video input"));
      }

      ret = gst_pad_event_default (pad, parent, event);
      break;
    }
    case GST_EVENT_EOS:
      GST_BASE_TEXT_OVERLAY_LOCK (overlay);
      GST_INFO_OBJECT (overlay, "video EOS");
      overlay->video_eos = TRUE;
      GST_BASE_TEXT_OVERLAY_UNLOCK (overlay);
      ret = gst_pad_event_default (pad, parent, event);
      break;
    case GST_EVENT_FLUSH_START:
      GST_BASE_TEXT_OVERLAY_LOCK (overlay);
      GST_INFO_OBJECT (overlay, "video flush start");
      overlay->video_flushing = TRUE;
      GST_BASE_TEXT_OVERLAY_BROADCAST (overlay);
      GST_BASE_TEXT_OVERLAY_UNLOCK (overlay);
      ret = gst_pad_event_default (pad, parent, event);
      break;
    case GST_EVENT_FLUSH_STOP:
      GST_BASE_TEXT_OVERLAY_LOCK (overlay);
      GST_INFO_OBJECT (overlay, "video flush stop");
      overlay->video_flushing = FALSE;
      overlay->video_eos = FALSE;
      gst_segment_init (&overlay->segment, GST_FORMAT_TIME);
      GST_BASE_TEXT_OVERLAY_UNLOCK (overlay);
      ret = gst_pad_event_default (pad, parent, event);
      break;
    default:
      ret = gst_pad_event_default (pad, parent, event);
      break;
  }

  return ret;
}

static gboolean
gst_base_text_overlay_video_query (GstPad * pad, GstObject * parent,
    GstQuery * query)
{
  gboolean ret = FALSE;
  GstBaseTextOverlay *overlay;

  overlay = GST_BASE_TEXT_OVERLAY (parent);

  switch (GST_QUERY_TYPE (query)) {
    case GST_QUERY_CAPS:
    {
      GstCaps *filter, *caps;

      gst_query_parse_caps (query, &filter);
      caps = gst_base_text_overlay_get_videosink_caps (pad, overlay, filter);
      gst_query_set_caps_result (query, caps);
      gst_caps_unref (caps);
      ret = TRUE;
      break;
    }
    default:
      ret = gst_pad_query_default (pad, parent, query);
      break;
  }

  return ret;
}

/* Called with lock held */
static void
gst_base_text_overlay_pop_text (GstBaseTextOverlay * overlay)
{
  g_return_if_fail (GST_IS_BASE_TEXT_OVERLAY (overlay));

  if (overlay->text_buffer) {
    GST_DEBUG_OBJECT (overlay, "releasing text buffer %p",
        overlay->text_buffer);
    gst_buffer_unref (overlay->text_buffer);
    overlay->text_buffer = NULL;
    overlay->text_buffer_running_time = overlay->text_buffer_running_time_end =
        GST_CLOCK_TIME_NONE;
  }

  /* Let the text task know we used that buffer */
  GST_BASE_TEXT_OVERLAY_BROADCAST (overlay);
}

static gboolean
attrs_equal_for_scrolling (const GstBaseTextOverlayWebVTTAttributes * a,
    const GstBaseTextOverlayWebVTTAttributes * b)
{
  return g_strcmp0 (a->cue_align, b->cue_align) == 0 &&
      g_strcmp0 (a->align, b->align) == 0 &&
      g_strcmp0 (a->vertical, b->vertical) == 0 &&
      a->region_width == b->region_width &&
      a->region_lines == b->region_lines &&
      a->regionanchor_x == b->regionanchor_x &&
      a->regionanchor_y == b->regionanchor_y &&
      a->viewportanchor_x == b->viewportanchor_x &&
      a->viewportanchor_y == b->viewportanchor_y &&
      g_strcmp0 (a->scroll, b->scroll) == 0 && a->valid == b->valid;
}


/* We receive text buffers here. If they are out of segment we just ignore them.
   If the buffer is in our segment we keep it internally except if another one
   is already waiting here, in that case we wait that it gets kicked out */
static GstFlowReturn
gst_base_text_overlay_text_chain (GstPad * pad, GstObject * parent,
    GstBuffer * buffer)
{
  GstFlowReturn ret = GST_FLOW_OK;
  GstBaseTextOverlay *overlay = GST_BASE_TEXT_OVERLAY (parent);
  gboolean in_seg = FALSE;
  guint64 clip_start = 0, clip_stop = 0;
  static guint span_index = 0;  /* Ensure unique span IDs for SRT */
  GST_BASE_TEXT_OVERLAY_LOCK (overlay);
  if (overlay->text_flushing) {
    GST_BASE_TEXT_OVERLAY_UNLOCK (overlay);
    ret = GST_FLOW_FLUSHING;
    GST_LOG_OBJECT (overlay, "text flushing");
    goto beach;
  }
  if (overlay->text_eos) {
    GST_BASE_TEXT_OVERLAY_UNLOCK (overlay);
    ret = GST_FLOW_EOS;
    GST_LOG_OBJECT (overlay, "text EOS");
    goto beach;
  }
  GST_LOG_OBJECT (overlay, "%" GST_SEGMENT_FORMAT " BUFFER: ts=%"
      GST_TIME_FORMAT ", end=%" GST_TIME_FORMAT, &overlay->segment,
      GST_TIME_ARGS (GST_BUFFER_TIMESTAMP (buffer)),
      GST_TIME_ARGS (GST_BUFFER_TIMESTAMP (buffer) +
          GST_BUFFER_DURATION (buffer)));
  if (G_LIKELY (GST_BUFFER_TIMESTAMP_IS_VALID (buffer))) {
    GstClockTime stop;
    if (G_LIKELY (GST_BUFFER_DURATION_IS_VALID (buffer)))
      stop = GST_BUFFER_TIMESTAMP (buffer) + GST_BUFFER_DURATION (buffer);
    else
      stop = GST_CLOCK_TIME_NONE;
    in_seg = gst_segment_clip (&overlay->text_segment, GST_FORMAT_TIME,
        GST_BUFFER_TIMESTAMP (buffer), stop, &clip_start, &clip_stop);
  } else {
    in_seg = TRUE;
  }
  if (in_seg) {
    buffer = gst_buffer_make_writable (buffer);
    if (GST_BUFFER_TIMESTAMP_IS_VALID (buffer))
      GST_BUFFER_TIMESTAMP (buffer) = clip_start;
    if (GST_BUFFER_DURATION_IS_VALID (buffer))
      GST_BUFFER_DURATION (buffer) = clip_stop - clip_start;
    while (overlay->text_buffer != NULL) {
      GST_DEBUG_OBJECT (pad, "Pad has a buffer queued, waiting");
      GST_BASE_TEXT_OVERLAY_WAIT (overlay);
      GST_DEBUG_OBJECT (pad, "Pad resuming");
      if (overlay->text_flushing) {
        GST_BASE_TEXT_OVERLAY_UNLOCK (overlay);
        ret = GST_FLOW_FLUSHING;
        goto beach;
      }
    }
    /* Calculate and store the running time for this text buffer in
     * the current segment. We might receive a new text pad segment
     * event while this buffer is still active, and that would
     * lead to incorrect running time calculations if we did it later.
     */
    overlay->text_buffer_running_time = overlay->text_buffer_running_time_end =
        GST_CLOCK_TIME_NONE;
    if (GST_BUFFER_TIMESTAMP_IS_VALID (buffer)) {
      GstClockTime text_start = GST_BUFFER_TIMESTAMP (buffer);
      overlay->text_segment.position = clip_start;
      overlay->text_buffer_running_time =
          gst_segment_to_running_time (&overlay->text_segment,
          GST_FORMAT_TIME, text_start);
      if (GST_BUFFER_DURATION_IS_VALID (buffer)) {
        GstClockTime text_end = text_start + GST_BUFFER_DURATION (buffer);
        overlay->text_buffer_running_time_end =
            gst_segment_to_running_time (&overlay->text_segment,
            GST_FORMAT_TIME, text_end);
      }
    }
    if (overlay->have_pango_markup) {
      GstMapInfo map;
      gchar *in_text;
      gsize in_size;
      GList *new_spans = NULL;
      GList *old_spans = overlay->text_spans;
      guint current_span_index = span_index;
      overlay->text_spans = NULL;
      gst_buffer_map (buffer, &map, GST_MAP_READ);
      in_text = (gchar *) map.data;
      in_size = map.size;
      if (in_size > 0) {
        const gchar *ptr = in_text;
        const gchar *end = in_text + in_size;
        while (ptr < end) {
          const gchar *comment_start = strstr (ptr, "<!--vtt");
          if (!comment_start || comment_start >= end) {
            // No WebVTT comment, treat as single SRT subtitle
            GstBaseTextOverlayTextSpan *span =
                g_new0 (GstBaseTextOverlayTextSpan, 1);
            gst_base_text_overlay_web_vtt_attributes_init (&span->attrs);
            span->pango_markup = g_strndup (ptr, end - ptr);
            span->attrs.cue_id =
                g_strdup_printf ("span_%u", current_span_index);
            span->attrs.counter = current_span_index;
            span->start_time = clip_start;      // Set span start time
            span->need_render = TRUE;   // Mark new span for rendering
            span->attrs.valid = TRUE;   // Explicitly validate SRT span
            new_spans = g_list_append (new_spans, span);
            GST_DEBUG_OBJECT (overlay,
                "SRT subtitle, assigned ID: %s, markup: '%s', start_time=%"
                GST_TIME_FORMAT, span->attrs.cue_id, span->pango_markup,
                GST_TIME_ARGS (span->start_time));
            current_span_index++;
            break;
          }
          const gchar *comment_end = strstr (comment_start, "-->");
          if (!comment_end || comment_end + 3 > end) {
            GST_WARNING_OBJECT (overlay, "Incomplete VTT comment found");
            break;
          }
          gsize comment_len = comment_end - comment_start + 3;
          gchar *comment = g_strndup (comment_start, comment_len);
          GstBaseTextOverlayTextSpan *span =
              g_new0 (GstBaseTextOverlayTextSpan, 1);
          gst_base_text_overlay_web_vtt_attributes_init (&span->attrs);
          if (gst_base_text_overlay_parse_vtt_comment (overlay, comment,
                  &span->attrs)) {
            ptr = comment_end + 3;
            const gchar *next_comment = strstr (ptr, "<!--vtt");
            gsize markup_len = next_comment ? next_comment - ptr : end - ptr;
            if (markup_len > 0) {
              span->pango_markup = g_strndup (ptr, markup_len);
              span->attrs.cue_id =
                  g_strdup_printf ("span_%u", current_span_index);
              span->attrs.counter = current_span_index;
              span->start_time = clip_start;    // Set span start time
              span->need_render = TRUE; // Mark new span for rendering
              new_spans = g_list_append (new_spans, span);
              GST_DEBUG_OBJECT (overlay,
                  "Parsed VTT span with markup: '%s', ID: %s, start_time=%"
                  GST_TIME_FORMAT, span->pango_markup, span->attrs.cue_id,
                  GST_TIME_ARGS (span->start_time));
              current_span_index++;
            } else {
              span->pango_markup = g_strdup (" ");
              span->attrs.cue_id =
                  g_strdup_printf ("span_%u", current_span_index);
              span->attrs.counter = current_span_index;
              span->start_time = clip_start;    // Set span start time
              span->need_render = TRUE; // Mark new span for rendering
              span->attrs.valid = TRUE; // Explicitly validate SRT span
              new_spans = g_list_append (new_spans, span);
              GST_DEBUG_OBJECT (overlay,
                  "Parsed VTT span with empty markup, ID: %s, start_time=%"
                  GST_TIME_FORMAT, span->attrs.cue_id,
                  GST_TIME_ARGS (span->start_time));
              current_span_index++;
            }
            ptr += markup_len;
          } else {
            gst_base_text_overlay_text_span_clear (span);
          }
          g_free (comment);
        }
      } else {
        GstBaseTextOverlayTextSpan *span =
            g_new0 (GstBaseTextOverlayTextSpan, 1);
        gst_base_text_overlay_web_vtt_attributes_init (&span->attrs);
        span->pango_markup = g_strdup (" ");
        span->attrs.cue_id = g_strdup_printf ("span_%u", current_span_index);
        span->attrs.counter = current_span_index;
        span->start_time = clip_start;  // Set span start time
        span->need_render = TRUE;       // Mark new span for rendering
        span->attrs.valid = TRUE;       // Explicitly validate SRT span
        new_spans = g_list_append (new_spans, span);
        GST_DEBUG_OBJECT (overlay,
            "Empty buffer, using default space, ID: %s, start_time=%"
            GST_TIME_FORMAT, span->attrs.cue_id,
            GST_TIME_ARGS (span->start_time));
        current_span_index++;
      }
      // Preserve unchanged spans from old_spans
      for (GList * l = old_spans; l; l = l->next) {
        GstBaseTextOverlayTextSpan *old_span = l->data;
        gboolean found = FALSE;
        for (GList * m = new_spans; m; m = m->next) {
          GstBaseTextOverlayTextSpan *new_span = m->data;
          if (g_strcmp0 (old_span->pango_markup, new_span->pango_markup) == 0 &&
              attrs_equal_for_scrolling (&old_span->attrs, &new_span->attrs)) {
            found = TRUE;
            new_span->start_time = old_span->start_time;        /* Keep old start_time to avoid resetting scroll */
            new_span->need_render = FALSE;      /* Unchanged span, no re-render */
            if (old_span->text_image) {
              new_span->text_image = gst_buffer_ref (old_span->text_image);
            }
            new_span->ink_rect = old_span->ink_rect;
            new_span->logical_rect = old_span->logical_rect;
            new_span->text_width = old_span->text_width;
            new_span->text_height = old_span->text_height;
            new_span->text_x = old_span->text_x;
            new_span->text_y = old_span->text_y;
            break;
          }
        }
        if (!found) {
          gst_base_text_overlay_text_span_clear (old_span);
        }
      }
      g_list_free (old_spans);
      span_index = current_span_index;
      overlay->text_spans = new_spans;
      gst_buffer_unmap (buffer, &map);
    } else {
      GstMapInfo map;
      gchar *in_text;
      gsize in_size;
      GList *new_spans = NULL;
      GList *old_spans = overlay->text_spans;
      guint current_span_index = span_index;
      overlay->text_spans = NULL;
      gst_buffer_map (buffer, &map, GST_MAP_READ);
      in_text = (gchar *) map.data;
      in_size = map.size;
      if (in_size > 0) {
        if (!g_utf8_validate (in_text, in_size, NULL)) {
          const gchar *end = NULL;
          in_text = g_strndup (in_text, in_size);
          while (!g_utf8_validate (in_text, in_size, &end) && end)
            *((gchar *) end) = '*';
        }
        GstBaseTextOverlayTextSpan *span =
            g_new0 (GstBaseTextOverlayTextSpan, 1);
        gst_base_text_overlay_web_vtt_attributes_init (&span->attrs);
        span->pango_markup = g_markup_escape_text (in_text, in_size);
        span->attrs.cue_id = g_strdup_printf ("span_%u", current_span_index);
        span->attrs.counter = current_span_index;
        span->start_time = clip_start;  // Set span start time
        span->need_render = TRUE;       // Mark new span for rendering
        span->attrs.valid = TRUE;       // Explicitly validate SRT span
        new_spans = g_list_append (new_spans, span);
        GST_DEBUG_OBJECT (overlay,
            "Non-Pango markup, assigned ID: %s, start_time=%" GST_TIME_FORMAT,
            span->attrs.cue_id, GST_TIME_ARGS (span->start_time));
        current_span_index++;
      } else {
        GstBaseTextOverlayTextSpan *span =
            g_new0 (GstBaseTextOverlayTextSpan, 1);
        gst_base_text_overlay_web_vtt_attributes_init (&span->attrs);
        span->pango_markup = g_strdup (" ");
        span->attrs.cue_id = g_strdup_printf ("span_%u", current_span_index);
        span->attrs.counter = current_span_index;
        span->start_time = clip_start;  // Set span start time
        span->need_render = TRUE;       // Mark new span for rendering
        span->attrs.valid = TRUE;       // Explicitly validate SRT span
        new_spans = g_list_append (new_spans, span);
        GST_DEBUG_OBJECT (overlay,
            "Empty non-Pango buffer, using default space, ID: %s, start_time=%"
            GST_TIME_FORMAT, span->attrs.cue_id,
            GST_TIME_ARGS (span->start_time));
        current_span_index++;
      }
      // Preserve unchanged spans from old_spans
      for (GList * l = old_spans; l; l = l->next) {
        GstBaseTextOverlayTextSpan *old_span = l->data;
        gboolean found = FALSE;
        for (GList * m = new_spans; m; m = m->next) {
          GstBaseTextOverlayTextSpan *new_span = m->data;
          if (g_strcmp0 (old_span->pango_markup, new_span->pango_markup) == 0 &&
              attrs_equal_for_scrolling (&old_span->attrs, &new_span->attrs)) {
            found = TRUE;
            new_span->start_time = old_span->start_time;        /* Keep old start_time to avoid resetting scroll */
            new_span->need_render = FALSE;      /* Unchanged span, no re-render */
            if (old_span->text_image) {
              new_span->text_image = gst_buffer_ref (old_span->text_image);
            }
            new_span->ink_rect = old_span->ink_rect;
            new_span->logical_rect = old_span->logical_rect;
            new_span->text_width = old_span->text_width;
            new_span->text_height = old_span->text_height;
            new_span->text_x = old_span->text_x;
            new_span->text_y = old_span->text_y;
            break;
          }
        }
        if (!found) {
          gst_base_text_overlay_text_span_clear (old_span);
        }
      }
      g_list_free (old_spans);
      span_index = current_span_index;
      if (in_text != (gchar *) map.data)
        g_free (in_text);
      gst_buffer_unmap (buffer, &map);
      overlay->text_spans = new_spans;
    }
    overlay->text_buffer = buffer;
    buffer = NULL;
    overlay->need_render = FALSE;       // Rely on per-span need_render
    for (GList * l = overlay->text_spans; l; l = l->next) {
      GstBaseTextOverlayTextSpan *span = l->data;
      if (span->need_render) {
        overlay->need_render = TRUE;    // Set global flag if any span needs rendering
        break;
      }
    }
    GST_DEBUG_OBJECT (overlay, "New text buffer received, need_render=%d",
        overlay->need_render);
    GST_BASE_TEXT_OVERLAY_BROADCAST (overlay);
  }
  GST_BASE_TEXT_OVERLAY_UNLOCK (overlay);
beach:
  if (buffer)
    gst_buffer_unref (buffer);
  return ret;
}



static GstFlowReturn
gst_base_text_overlay_video_chain (GstPad * pad, GstObject * parent,
    GstBuffer * buffer)
{
  GstBaseTextOverlayClass *klass;
  GstBaseTextOverlay *overlay;
  GstFlowReturn ret = GST_FLOW_OK;
  gboolean in_seg = FALSE;
  gboolean composition_updated = FALSE;
  guint64 start, stop, clip_start = 0, clip_stop = 0;
  gchar *text = NULL;

  overlay = GST_BASE_TEXT_OVERLAY (parent);

  klass = GST_BASE_TEXT_OVERLAY_GET_CLASS (overlay);

  if (!GST_BUFFER_TIMESTAMP_IS_VALID (buffer))
    goto missing_timestamp;

  /* ignore buffers that are outside of the current segment */
  start = GST_BUFFER_TIMESTAMP (buffer);

  if (!GST_BUFFER_DURATION_IS_VALID (buffer)) {
    stop = GST_CLOCK_TIME_NONE;
  } else {
    stop = start + GST_BUFFER_DURATION (buffer);
  }

  GST_LOG_OBJECT (overlay, "%" GST_SEGMENT_FORMAT " BUFFER: ts=%"
      GST_TIME_FORMAT ", end=%" GST_TIME_FORMAT, &overlay->segment,
      GST_TIME_ARGS (start), GST_TIME_ARGS (stop));

  /* segment_clip() will adjust start unconditionally to segment_start if
   * no stop time is provided, so handle this ourselves */
  if (stop == GST_CLOCK_TIME_NONE && start < overlay->segment.start)
    goto out_of_segment;

  in_seg = gst_segment_clip (&overlay->segment, GST_FORMAT_TIME, start, stop,
      &clip_start, &clip_stop);

  if (!in_seg)
    goto out_of_segment;

  /* if the buffer is only partially in the segment, fix up stamps */
  if (clip_start != start || (stop != -1 && clip_stop != stop)) {
    GST_DEBUG_OBJECT (overlay, "clipping buffer timestamp/duration to segment");
    buffer = gst_buffer_make_writable (buffer);
    GST_BUFFER_TIMESTAMP (buffer) = clip_start;
    if (stop != -1)
      GST_BUFFER_DURATION (buffer) = clip_stop - clip_start;
  }

  /* now, after we've done the clipping, fix up end time if there's no
   * duration (we only use those estimated values internally though, we
   * don't want to set bogus values on the buffer itself) */
  if (stop == -1) {
    if (overlay->info.fps_n && overlay->info.fps_d) {
      GST_DEBUG_OBJECT (overlay, "estimating duration based on framerate");
      stop = start + gst_util_uint64_scale_int (GST_SECOND,
          overlay->info.fps_d, overlay->info.fps_n);
    } else {
      GST_LOG_OBJECT (overlay, "no duration, assuming minimal duration");
      stop = start + 1;         /* we need to assume some interval */
    }
  }

  /* Update last frame time for scrolling */
  overlay->last_frame_time = clip_start;

  gst_object_sync_values (GST_OBJECT (overlay), GST_BUFFER_TIMESTAMP (buffer));

wait_for_text_buf:

  GST_BASE_TEXT_OVERLAY_LOCK (overlay);

  if (overlay->video_flushing)
    goto flushing;

  if (overlay->video_eos)
    goto have_eos;

  if (overlay->silent) {
    GST_BASE_TEXT_OVERLAY_UNLOCK (overlay);
    ret = gst_pad_push (overlay->srcpad, buffer);

    /* Update position */
    overlay->segment.position = clip_start;

    return ret;
  }

  /* Text pad not linked, rendering internal text */
  if (!overlay->text_linked) {
    if (klass->get_text) {
      text = klass->get_text (overlay, buffer);
    } else {
      text = g_strdup (overlay->default_text);
    }

    GST_LOG_OBJECT (overlay, "Text pad not linked, rendering default "
        "text: '%s'", GST_STR_NULL (text));

    GST_BASE_TEXT_OVERLAY_UNLOCK (overlay);

    if (text != NULL && *text != '\0') {
      /* Render and push */
      gst_base_text_overlay_render_text (overlay, text, -1);
      ret = gst_base_text_overlay_push_frame (overlay, buffer);
    } else {
      /* Invalid or empty string */
      ret = gst_pad_push (overlay->srcpad, buffer);
    }
  } else {
    /* Text pad linked, check if we have a text buffer queued */
    if (overlay->text_buffer) {
      gboolean pop_text = FALSE, valid_text_time = TRUE;
      GstClockTime text_running_time = overlay->text_buffer_running_time;
      GstClockTime text_running_time_end =
          overlay->text_buffer_running_time_end;
      GstClockTime vid_running_time, vid_running_time_end;

      /* if the text buffer isn't stamped right, pop it off the
       * queue and display it for the current video frame only */
      if (!GST_CLOCK_TIME_IS_VALID (overlay->text_buffer_running_time) ||
          !GST_CLOCK_TIME_IS_VALID (overlay->text_buffer_running_time_end)) {
        GST_WARNING_OBJECT (overlay,
            "Got text buffer with invalid timestamp or duration");
        pop_text = TRUE;
        valid_text_time = FALSE;
      }

      vid_running_time =
          gst_segment_to_running_time (&overlay->segment, GST_FORMAT_TIME,
          start);
      vid_running_time_end =
          gst_segment_to_running_time (&overlay->segment, GST_FORMAT_TIME,
          stop);

      GST_LOG_OBJECT (overlay, "T: %" GST_TIME_FORMAT " - %" GST_TIME_FORMAT,
          GST_TIME_ARGS (text_running_time),
          GST_TIME_ARGS (text_running_time_end));
      GST_LOG_OBJECT (overlay, "V: %" GST_TIME_FORMAT " - %" GST_TIME_FORMAT,
          GST_TIME_ARGS (vid_running_time),
          GST_TIME_ARGS (vid_running_time_end));

      /* Text too old or in the future */
      if (valid_text_time && text_running_time_end <= vid_running_time) {
        /* text buffer too old, get rid of it and do nothing */
        GST_LOG_OBJECT (overlay, "text buffer too old, popping");
        pop_text = FALSE;
        gst_base_text_overlay_pop_text (overlay);
        composition_updated = TRUE;
        GST_BASE_TEXT_OVERLAY_UNLOCK (overlay);
        goto wait_for_text_buf;
      } else if (valid_text_time && vid_running_time_end <= text_running_time) {
        GST_LOG_OBJECT (overlay, "text in future, pushing video buf");
        GST_BASE_TEXT_OVERLAY_UNLOCK (overlay);
        /* Push the video frame */
        ret = gst_pad_push (overlay->srcpad, buffer);
      } else {
        GstMapInfo map;
        gchar *in_text;
        gsize in_size;

        gst_buffer_map (overlay->text_buffer, &map, GST_MAP_READ);
        in_text = (gchar *) map.data;
        in_size = map.size;

        if (in_size > 0) {
          /* g_markup_escape_text() absolutely requires valid UTF8 input, it
           * might crash otherwise. We don't fall back on GST_SUBTITLE_ENCODING
           * here on purpose, this is something that needs fixing upstream */
          if (!g_utf8_validate (in_text, in_size, NULL)) {
            const gchar *end = NULL;

            GST_WARNING_OBJECT (overlay, "received invalid UTF-8");
            in_text = g_strndup (in_text, in_size);
            while (!g_utf8_validate (in_text, in_size, &end) && end)
              *((gchar *) end) = '*';
          }

          /* Get the string */
          if (overlay->have_pango_markup) {
            text = g_strndup (in_text, in_size);
          } else {
            text = g_markup_escape_text (in_text, in_size);
          }

          if (text != NULL && *text != '\0') {
            gint text_len = strlen (text);

            while (text_len > 0 && (text[text_len - 1] == '\n' ||
                    text[text_len - 1] == '\r')) {
              --text_len;
            }
            GST_DEBUG_OBJECT (overlay, "Rendering text '%*s'", text_len, text);
            gst_base_text_overlay_render_text (overlay, text, text_len);
          } else {
            GST_DEBUG_OBJECT (overlay, "No text to render (empty buffer)");
            gst_base_text_overlay_render_text (overlay, " ", 1);
          }
          if (in_text != (gchar *) map.data)
            g_free (in_text);
        } else {
          GST_DEBUG_OBJECT (overlay, "No text to render (empty buffer)");
          gst_base_text_overlay_render_text (overlay, " ", 1);
        }

        gst_buffer_unmap (overlay->text_buffer, &map);

        composition_updated = TRUE;
        GST_BASE_TEXT_OVERLAY_UNLOCK (overlay);
        ret = gst_base_text_overlay_push_frame (overlay, buffer);

        if (valid_text_time && text_running_time_end <= vid_running_time_end) {
          GST_LOG_OBJECT (overlay, "text buffer not needed any longer");
          pop_text = TRUE;
        }
      }
      if (pop_text) {
        GST_BASE_TEXT_OVERLAY_LOCK (overlay);
        gst_base_text_overlay_pop_text (overlay);
        composition_updated = TRUE;
        GST_BASE_TEXT_OVERLAY_UNLOCK (overlay);
      }
    } else {
      gboolean wait_for_text_buf = TRUE;

      if (overlay->text_eos)
        wait_for_text_buf = FALSE;

      if (!overlay->wait_text)
        wait_for_text_buf = FALSE;

      /* Text pad linked, but no text buffer available - what now? */
      if (overlay->text_segment.format == GST_FORMAT_TIME) {
        GstClockTime text_start_running_time, text_position_running_time;
        GstClockTime vid_running_time;

        vid_running_time =
            gst_segment_to_running_time (&overlay->segment, GST_FORMAT_TIME,
            GST_BUFFER_TIMESTAMP (buffer));
        text_start_running_time =
            gst_segment_to_running_time (&overlay->text_segment,
            GST_FORMAT_TIME, overlay->text_segment.start);
        text_position_running_time =
            gst_segment_to_running_time (&overlay->text_segment,
            GST_FORMAT_TIME, overlay->text_segment.position);

        if ((GST_CLOCK_TIME_IS_VALID (text_start_running_time) &&
                vid_running_time < text_start_running_time) ||
            (GST_CLOCK_TIME_IS_VALID (text_position_running_time) &&
                vid_running_time < text_position_running_time)) {
          wait_for_text_buf = FALSE;
        }
      }

      if (wait_for_text_buf) {
        GST_DEBUG_OBJECT (overlay, "no text buffer, need to wait for one");
        GST_BASE_TEXT_OVERLAY_WAIT (overlay);
        GST_DEBUG_OBJECT (overlay, "resuming");
        GST_BASE_TEXT_OVERLAY_UNLOCK (overlay);
        goto wait_for_text_buf;
      } else {
        GST_DEBUG_OBJECT (overlay,
            "no need to wait for a text buffer, using last composition");
        GST_BASE_TEXT_OVERLAY_UNLOCK (overlay);
        if (overlay->prev_composition
            && g_list_length (overlay->text_spans) > 0) {
          GST_DEBUG_OBJECT (overlay, "Using cached composition with %d spans",
              g_list_length (overlay->text_spans));
          ret = gst_base_text_overlay_push_frame (overlay, buffer);
        } else {
          GST_LOG_OBJECT (overlay,
              "No valid composition or spans, pushing video buffer");
          ret = gst_pad_push (overlay->srcpad, buffer);
        }
      }
    }
  }

  g_free (text);

  /* Update position */
  overlay->segment.position = clip_start;

  /* Only attach composition if it was updated */
  if (composition_updated && overlay->prev_composition
      && overlay->attach_compo_to_buffer) {
    GstVideoOverlayComposition *comp = overlay->prev_composition;
    if (comp) {
      gst_buffer_add_video_overlay_composition_meta (buffer, comp);
    }
  }
  // Update last_frame_time after processing the frame
  if (GST_BUFFER_TIMESTAMP_IS_VALID (buffer)) {
    overlay->last_frame_time = clip_start;
    GST_DEBUG_OBJECT (overlay, "Updated last_frame_time to %" GST_TIME_FORMAT,
        GST_TIME_ARGS (overlay->last_frame_time));
  }

  return ret;

missing_timestamp:
  {
    GST_WARNING_OBJECT (overlay, "buffer without timestamp, discarding");
    gst_buffer_unref (buffer);
    return GST_FLOW_OK;
  }

flushing:
  {
    GST_BASE_TEXT_OVERLAY_UNLOCK (overlay);
    GST_DEBUG_OBJECT (overlay, "flushing, discarding buffer");
    gst_buffer_unref (buffer);
    return GST_FLOW_FLUSHING;
  }
have_eos:
  {
    GST_BASE_TEXT_OVERLAY_UNLOCK (overlay);
    GST_DEBUG_OBJECT (overlay, "eos, discarding buffer");
    gst_buffer_unref (buffer);
    return GST_FLOW_EOS;
  }
out_of_segment:
  {
    GST_DEBUG_OBJECT (overlay, "buffer out of segment, discarding");
    gst_buffer_unref (buffer);
    return GST_FLOW_OK;
  }
}

static GstStateChangeReturn
gst_base_text_overlay_change_state (GstElement * element,
    GstStateChange transition)
{
  GstStateChangeReturn ret = GST_STATE_CHANGE_SUCCESS;
  GstBaseTextOverlay *overlay = GST_BASE_TEXT_OVERLAY (element);

  switch (transition) {
    case GST_STATE_CHANGE_PAUSED_TO_READY:
      GST_BASE_TEXT_OVERLAY_LOCK (overlay);
      overlay->text_flushing = TRUE;
      overlay->video_flushing = TRUE;
      gst_base_text_overlay_pop_text (overlay);
      GST_BASE_TEXT_OVERLAY_UNLOCK (overlay);
      break;
    default:
      break;
  }

  ret = parent_class->change_state (element, transition);
  if (ret == GST_STATE_CHANGE_FAILURE)
    return ret;

  switch (transition) {
    case GST_STATE_CHANGE_READY_TO_PAUSED:
      GST_BASE_TEXT_OVERLAY_LOCK (overlay);
      overlay->text_flushing = FALSE;
      overlay->video_flushing = FALSE;
      overlay->video_eos = FALSE;
      overlay->text_eos = FALSE;
      gst_segment_init (&overlay->segment, GST_FORMAT_TIME);
      gst_segment_init (&overlay->text_segment, GST_FORMAT_TIME);
      GST_BASE_TEXT_OVERLAY_UNLOCK (overlay);
      break;
    default:
      break;
  }

  return ret;
}
