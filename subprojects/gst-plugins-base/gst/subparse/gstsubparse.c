/* GStreamer
 * Copyright (C) <1999> Erik Walthinsen <omega@cse.ogi.edu>
 * Copyright (C) 2004 Ronald S. Bultje <rbultje@ronald.bitfreak.net>
 * Copyright (C) 2006 Tim-Philipp Müller <tim centricular net>
 * Copyright (C) 2016 Philippe Normand <pnormand@igalia.com>
 * Copyright (C) 2016 Jan Schmidt <jan@centricular.com>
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

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/types.h>
#include <glib.h>

#include "gstsubparse.h"

#include "gstssaparse.h"
#include "samiparse.h"
#include "tmplayerparse.h"
#include "mpl2parse.h"
#include "qttextparse.h"
#include "gstsubparseelements.h"

/* Static counter for generating unique cue counters */
static guint webvtt_cue_counter = 0;


#define DEFAULT_ENCODING   NULL
#define ATTRIBUTE_REGEX "\\s?[a-zA-Z0-9\\. \t\\(\\)]*"
static const gchar *allowed_srt_tags[] = { "i", "b", "u", NULL };
static const gchar *allowed_vtt_tags[] =
    { "i", "b", "c", "u", "v", "ruby", "rt", NULL };

enum
{
  PROP_0,
  PROP_ENCODING,
  PROP_VIDEOFPS
};

static void
gst_sub_parse_set_property (GObject * object, guint prop_id,
    const GValue * value, GParamSpec * pspec);
static void
gst_sub_parse_get_property (GObject * object, guint prop_id,
    GValue * value, GParamSpec * pspec);


static GstStaticPadTemplate sink_templ = GST_STATIC_PAD_TEMPLATE ("sink",
    GST_PAD_SINK,
    GST_PAD_ALWAYS,
    GST_STATIC_CAPS ("application/x-subtitle; application/x-subtitle-sami; "
        "application/x-subtitle-tmplayer; application/x-subtitle-mpl2; "
        "application/x-subtitle-dks; application/x-subtitle-qttext;"
        "application/x-subtitle-lrc; application/x-subtitle-vtt")
    );

static GstStaticPadTemplate src_templ = GST_STATIC_PAD_TEMPLATE ("src",
    GST_PAD_SRC,
    GST_PAD_ALWAYS,
    GST_STATIC_CAPS ("text/x-raw, format= { pango-markup, utf8 }")
    );


static gboolean gst_sub_parse_src_event (GstPad * pad, GstObject * parent,
    GstEvent * event);
static gboolean gst_sub_parse_src_query (GstPad * pad, GstObject * parent,
    GstQuery * query);
static gboolean gst_sub_parse_sink_event (GstPad * pad, GstObject * parent,
    GstEvent * event);

static GstStateChangeReturn gst_sub_parse_change_state (GstElement * element,
    GstStateChange transition);

static GstFlowReturn gst_sub_parse_chain (GstPad * sinkpad, GstObject * parent,
    GstBuffer * buf);

static void gst_sub_parse_finalize (GObject * object);

#define gst_sub_parse_parent_class parent_class
G_DEFINE_TYPE (GstSubParse, gst_sub_parse, GST_TYPE_ELEMENT);

GST_ELEMENT_REGISTER_DEFINE_WITH_CODE (subparse, "subparse",
    GST_RANK_PRIMARY, GST_TYPE_SUBPARSE, sub_parse_element_init (plugin))
     static void gst_sub_parse_dispose (GObject * object)
{
  GstSubParse *subparse = GST_SUBPARSE (object);

  GST_DEBUG_OBJECT (subparse, "cleaning up subtitle parser");

  if (subparse->encoding) {
    g_free (subparse->encoding);
    subparse->encoding = NULL;
  }

  if (subparse->detected_encoding) {
    g_free (subparse->detected_encoding);
    subparse->detected_encoding = NULL;
  }

  if (subparse->adapter) {
    g_object_unref (subparse->adapter);
    subparse->adapter = NULL;
  }

  if (subparse->textbuf) {
    g_string_free (subparse->textbuf, TRUE);
    subparse->textbuf = NULL;
  }

  GST_CALL_PARENT (G_OBJECT_CLASS, dispose, (object));
}

static void
gst_sub_parse_class_init (GstSubParseClass * klass)
{
  GObjectClass *object_class = G_OBJECT_CLASS (klass);
  GstElementClass *element_class = GST_ELEMENT_CLASS (klass);

  object_class->dispose = gst_sub_parse_dispose;
  object_class->set_property = gst_sub_parse_set_property;
  object_class->get_property = gst_sub_parse_get_property;

  gst_element_class_add_static_pad_template (element_class, &sink_templ);
  gst_element_class_add_static_pad_template (element_class, &src_templ);
  gst_element_class_set_static_metadata (element_class,
      "Subtitle parser", "Codec/Decoder/Subtitle",
      "Parses subtitle (.sub) files into text streams",
      "Gustavo J. A. M. Carneiro <gjc@inescporto.pt>, "
      "GStreamer maintainers <gstreamer-devel@lists.freedesktop.org>");

  element_class->change_state = gst_sub_parse_change_state;

  g_object_class_install_property (object_class, PROP_ENCODING,
      g_param_spec_string ("subtitle-encoding", "subtitle charset encoding",
          "Encoding to assume if input subtitles are not in UTF-8 or any other "
          "Unicode encoding. If not set, the GST_SUBTITLE_ENCODING environment "
          "variable will be checked for an encoding to use. If that is not set "
          "either, ISO-8859-15 will be assumed.", DEFAULT_ENCODING,
          G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS));

  g_object_class_install_property (object_class, PROP_VIDEOFPS,
      gst_param_spec_fraction ("video-fps", "Video framerate",
          "Framerate of the video stream. This is needed by some subtitle "
          "formats to synchronize subtitles and video properly. If not set "
          "and the subtitle format requires it subtitles may be out of sync.",
          0, 1, G_MAXINT, 1, 24000, 1001,
          G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS));

  /* Register the finalize method */
  object_class->finalize = gst_sub_parse_finalize;
}

static void
gst_sub_parse_init (GstSubParse * subparse)
{
  subparse->sinkpad = gst_pad_new_from_static_template (&sink_templ, "sink");
  gst_pad_set_chain_function (subparse->sinkpad,
      GST_DEBUG_FUNCPTR (gst_sub_parse_chain));
  gst_pad_set_event_function (subparse->sinkpad,
      GST_DEBUG_FUNCPTR (gst_sub_parse_sink_event));
  gst_element_add_pad (GST_ELEMENT (subparse), subparse->sinkpad);

  subparse->srcpad = gst_pad_new_from_static_template (&src_templ, "src");
  gst_pad_set_event_function (subparse->srcpad,
      GST_DEBUG_FUNCPTR (gst_sub_parse_src_event));
  gst_pad_set_query_function (subparse->srcpad,
      GST_DEBUG_FUNCPTR (gst_sub_parse_src_query));
  gst_element_add_pad (GST_ELEMENT (subparse), subparse->srcpad);

  subparse->textbuf = g_string_new (NULL);
  subparse->parser_type = GST_SUB_PARSE_FORMAT_UNKNOWN;
  subparse->strip_pango_markup = FALSE;
  subparse->flushing = FALSE;
  gst_segment_init (&subparse->segment, GST_FORMAT_TIME);
  subparse->segment_seqnum = gst_util_seqnum_next ();
  subparse->need_segment = TRUE;
  subparse->encoding = g_strdup (DEFAULT_ENCODING);
  subparse->detected_encoding = NULL;
  subparse->adapter = gst_adapter_new ();

  subparse->fps_n = 24000;
  subparse->fps_d = 1001;

#ifdef HAVE_LIBCSS
  subparse->css_parse = g_new0 (GstCssParse, 1);
  gst_cssparse_init (subparse->css_parse);
#endif
  subparse->buffer_queue = g_queue_new ();
  subparse->last_buffer = NULL;

}

/*
 * Source pad functions.
 */

static gboolean
gst_sub_parse_src_query (GstPad * pad, GstObject * parent, GstQuery * query)
{
  GstSubParse *self = GST_SUBPARSE (parent);
  gboolean ret = FALSE;

  GST_DEBUG ("Handling %s query", GST_QUERY_TYPE_NAME (query));

  switch (GST_QUERY_TYPE (query)) {
    case GST_QUERY_POSITION:{
      GstFormat fmt;

      gst_query_parse_position (query, &fmt, NULL);
      if (fmt != GST_FORMAT_TIME) {
        ret = gst_pad_peer_query (self->sinkpad, query);
      } else {
        ret = TRUE;
        gst_query_set_position (query, GST_FORMAT_TIME, self->segment.position);
      }
      break;
    }
    case GST_QUERY_SEEKING:
    {
      GstFormat fmt;
      gboolean seekable = FALSE;

      ret = TRUE;

      gst_query_parse_seeking (query, &fmt, NULL, NULL, NULL);
      if (fmt == GST_FORMAT_TIME) {
        GstQuery *peerquery = gst_query_new_seeking (GST_FORMAT_BYTES);

        seekable = gst_pad_peer_query (self->sinkpad, peerquery);
        if (seekable)
          gst_query_parse_seeking (peerquery, NULL, &seekable, NULL, NULL);
        gst_query_unref (peerquery);
      }

      gst_query_set_seeking (query, fmt, seekable, seekable ? 0 : -1, -1);
      break;
    }
    default:
      ret = gst_pad_query_default (pad, parent, query);
      break;
  }

  return ret;
}

static gboolean
gst_sub_parse_src_event (GstPad * pad, GstObject * parent, GstEvent * event)
{
  GstSubParse *self = GST_SUBPARSE (parent);
  gboolean ret = FALSE;

  GST_TRACE ("Handling %s event", GST_EVENT_TYPE_NAME (event));

  switch (GST_EVENT_TYPE (event)) {
    case GST_EVENT_SEEK:
    {
      GstFormat format;
      GstSeekFlags flags;
      GstSeekType start_type, stop_type;
      gint64 start, stop;
      gdouble rate;
      gboolean update;

      gst_event_parse_seek (event, &rate, &format, &flags,
          &start_type, &start, &stop_type, &stop);

      if (format != GST_FORMAT_TIME) {
        GST_WARNING_OBJECT (self, "we only support seeking in TIME format");
        gst_event_unref (event);
        goto beach;
      }

      /* Forward seek event first and return if succeeded */
      ret = gst_pad_event_default (pad, parent, g_steal_pointer (&event));
      if (ret)
        break;

      /* Convert that seek to a seeking in bytes at position 0,
         FIXME: could use an index */
      ret = gst_pad_push_event (self->sinkpad,
          gst_event_new_seek (rate, GST_FORMAT_BYTES, flags,
              GST_SEEK_TYPE_SET, 0, GST_SEEK_TYPE_NONE, 0));

      if (ret) {
        /* Apply the seek to our segment */
        gst_segment_do_seek (&self->segment, rate, format, flags,
            start_type, start, stop_type, stop, &update);

        GST_DEBUG_OBJECT (self, "segment after seek: %" GST_SEGMENT_FORMAT,
            &self->segment);

        /* will mark need_segment when receiving segment from upstream,
         * after FLUSH and all that has happened,
         * rather than racing with chain */
      } else {
        GST_WARNING_OBJECT (self, "seek to 0 bytes failed");
      }

      break;
    }
    default:
      ret = gst_pad_event_default (pad, parent, event);
      break;
  }

beach:
  return ret;
}

static void
gst_sub_parse_set_property (GObject * object, guint prop_id,
    const GValue * value, GParamSpec * pspec)
{
  GstSubParse *subparse = GST_SUBPARSE (object);

  GST_OBJECT_LOCK (subparse);
  switch (prop_id) {
    case PROP_ENCODING:
      g_free (subparse->encoding);
      subparse->encoding = g_value_dup_string (value);
      GST_LOG_OBJECT (object, "subtitle encoding set to %s",
          GST_STR_NULL (subparse->encoding));
      break;
    case PROP_VIDEOFPS:
    {
      subparse->fps_n = gst_value_get_fraction_numerator (value);
      subparse->fps_d = gst_value_get_fraction_denominator (value);
      GST_DEBUG_OBJECT (object, "video framerate set to %d/%d", subparse->fps_n,
          subparse->fps_d);

      if (!subparse->state.have_internal_fps) {
        subparse->state.fps_n = subparse->fps_n;
        subparse->state.fps_d = subparse->fps_d;
      }
      break;
    }
    default:
      G_OBJECT_WARN_INVALID_PROPERTY_ID (object, prop_id, pspec);
      break;
  }
  GST_OBJECT_UNLOCK (subparse);
}

static void
gst_sub_parse_get_property (GObject * object, guint prop_id,
    GValue * value, GParamSpec * pspec)
{
  GstSubParse *subparse = GST_SUBPARSE (object);

  GST_OBJECT_LOCK (subparse);
  switch (prop_id) {
    case PROP_ENCODING:
      g_value_set_string (value, subparse->encoding);
      break;
    case PROP_VIDEOFPS:
      gst_value_set_fraction (value, subparse->fps_n, subparse->fps_d);
      break;
    default:
      G_OBJECT_WARN_INVALID_PROPERTY_ID (object, prop_id, pspec);
      break;
  }
  GST_OBJECT_UNLOCK (subparse);
}

static const gchar *
gst_sub_parse_get_format_description (GstSubParseFormat format)
{
  switch (format) {
    case GST_SUB_PARSE_FORMAT_MDVDSUB:
      return "MicroDVD";
    case GST_SUB_PARSE_FORMAT_SUBRIP:
      return "SubRip";
    case GST_SUB_PARSE_FORMAT_MPSUB:
      return "MPSub";
    case GST_SUB_PARSE_FORMAT_SAMI:
      return "SAMI";
    case GST_SUB_PARSE_FORMAT_TMPLAYER:
      return "TMPlayer";
    case GST_SUB_PARSE_FORMAT_MPL2:
      return "MPL2";
    case GST_SUB_PARSE_FORMAT_SUBVIEWER:
      return "SubViewer";
    case GST_SUB_PARSE_FORMAT_DKS:
      return "DKS";
    case GST_SUB_PARSE_FORMAT_VTT:
      return "WebVTT";
    case GST_SUB_PARSE_FORMAT_QTTEXT:
      return "QTtext";
    case GST_SUB_PARSE_FORMAT_LRC:
      return "LRC";
    default:
    case GST_SUB_PARSE_FORMAT_UNKNOWN:
      break;
  }
  return NULL;
}





static gchar *
convert_encoding (GstSubParse * self, const gchar * str, gsize len,
    gsize * consumed)
{
  const gchar *encoding;
  GError *err = NULL;
  gchar *ret = NULL;

  *consumed = 0;

  /* First try any detected encoding */
  if (self->detected_encoding) {
    ret =
        gst_sub_parse_gst_convert_to_utf8 (str, len, self->detected_encoding,
        consumed, &err);

    if (!err)
      return ret;

    GST_WARNING_OBJECT (self, "could not convert string from '%s' to UTF-8: %s",
        self->detected_encoding, err->message);
    g_free (self->detected_encoding);
    self->detected_encoding = NULL;
    g_clear_error (&err);
  }

  /* Otherwise check if it's UTF8 */
  if (self->valid_utf8) {
    if (g_utf8_validate (str, len, NULL)) {
      GST_LOG_OBJECT (self, "valid UTF-8, no conversion needed");
      *consumed = len;
      return g_strndup (str, len);
    }
    GST_INFO_OBJECT (self, "invalid UTF-8!");
    self->valid_utf8 = FALSE;
  }

  /* Else try fallback */
  encoding = self->encoding;
  if (encoding == NULL || *encoding == '\0') {
    encoding = g_getenv ("GST_SUBTITLE_ENCODING");
  }
  if (encoding == NULL || *encoding == '\0') {
    /* if local encoding is UTF-8 and no encoding specified
     * via the environment variable, assume ISO-8859-15 */
    if (g_get_charset (&encoding)) {
      encoding = "ISO-8859-15";
    }
  }

  ret = gst_sub_parse_gst_convert_to_utf8 (str, len, encoding, consumed, &err);

  if (err) {
    GST_WARNING_OBJECT (self, "could not convert string from '%s' to UTF-8: %s",
        encoding, err->message);
    g_clear_error (&err);

    /* invalid input encoding, fall back to ISO-8859-15 (always succeeds) */
    ret =
        gst_sub_parse_gst_convert_to_utf8 (str, len, "ISO-8859-15", consumed,
        NULL);
  }

  GST_LOG_OBJECT (self,
      "successfully converted %" G_GSIZE_FORMAT " characters from %s to UTF-8"
      "%s", len, encoding, (err) ? " , using ISO-8859-15 as fallback" : "");

  return ret;
}

static gchar *
get_next_line (GstSubParse * self)
{
  char *line = NULL;
  const char *line_end;
  int line_len;
  gboolean have_r = FALSE;

  line_end = strchr (self->textbuf->str, '\n');

  if (!line_end) {
    /* end-of-line not found; return for more data */
    return NULL;
  }

  /* get rid of '\r' */
  if (line_end != self->textbuf->str && *(line_end - 1) == '\r') {
    line_end--;
    have_r = TRUE;
  }

  line_len = line_end - self->textbuf->str;
  line = g_strndup (self->textbuf->str, line_len);
  self->textbuf = g_string_erase (self->textbuf, 0,
      line_len + (have_r ? 2 : 1));
  return line;
}

static gchar *
parse_mdvdsub (ParserState * state, const gchar * line)
{
  const gchar *line_split;
  gchar *line_chunk;
  guint start_frame, end_frame;
  guint64 clip_start = 0, clip_stop = 0;
  gboolean in_seg = FALSE;
  GString *markup;
  gchar *ret;

  /* style variables */
  gboolean italic;
  gboolean bold;
  guint fontsize;
  gdouble fps = 0.0;

  if (sscanf (line, "{%u}{%u}", &start_frame, &end_frame) != 2) {
    GST_WARNING ("Parsing of the following line, assumed to be in microdvd .sub"
        " format, failed:\n%s", line);
    return NULL;
  }

  /* skip the {%u}{%u} part */
  line = strchr (line, '}') + 1;
  line = strchr (line, '}') + 1;

  /* see if there's a first line with a framerate */
  if (start_frame == 1 && end_frame == 1) {
    gchar *rest, *end = NULL;

    rest = g_strdup (line);
    g_strdelimit (rest, ",", '.');
    fps = g_ascii_strtod (rest, &end);
    if (end != rest) {
      gst_util_double_to_fraction (fps, &state->fps_n, &state->fps_d);
      GST_INFO ("framerate from file: %d/%d ('%s')", state->fps_n,
          state->fps_d, rest);
    }
    g_free (rest);
    return NULL;
  }

  state->start_time =
      gst_util_uint64_scale (start_frame, GST_SECOND * state->fps_d,
      state->fps_n);
  state->duration =
      gst_util_uint64_scale (end_frame - start_frame, GST_SECOND * state->fps_d,
      state->fps_n);

  /* Check our segment start/stop */
  in_seg = gst_segment_clip (state->segment, GST_FORMAT_TIME,
      state->start_time, state->start_time + state->duration, &clip_start,
      &clip_stop);

  /* No need to parse that text if it's out of segment */
  if (in_seg) {
    state->start_time = clip_start;
    state->duration = clip_stop - clip_start;
  } else {
    return NULL;
  }

  markup = g_string_new (NULL);
  while (1) {
    italic = FALSE;
    bold = FALSE;
    fontsize = 0;
    /* parse style markup */
    if (strncmp (line, "{y:i}", 5) == 0) {
      italic = TRUE;
      line = strchr (line, '}') + 1;
    }
    if (strncmp (line, "{y:b}", 5) == 0) {
      bold = TRUE;
      line = strchr (line, '}') + 1;
    }
    if (sscanf (line, "{s:%u}", &fontsize) == 1) {
      line = strchr (line, '}') + 1;
    }
    /* forward slashes at beginning/end signify italics too */
    if (g_str_has_prefix (line, "/")) {
      italic = TRUE;
      ++line;
    }
    if ((line_split = strchr (line, '|')))
      line_chunk = g_markup_escape_text (line, line_split - line);
    else
      line_chunk = g_markup_escape_text (line, strlen (line));

    /* Remove italics markers at end of line/stanza (CHECKME: are end slashes
     * always at the end of a line or can they span multiple lines?) */
    if (g_str_has_suffix (line_chunk, "/")) {
      line_chunk[strlen (line_chunk) - 1] = '\0';
    }

    markup = g_string_append (markup, "<span");
    if (italic)
      g_string_append (markup, " style=\"italic\"");
    if (bold)
      g_string_append (markup, " weight=\"bold\"");
    if (fontsize)
      g_string_append_printf (markup, " size=\"%u\"", fontsize * 1000);
    g_string_append_printf (markup, ">%s</span>", line_chunk);
    g_free (line_chunk);
    if (line_split) {
      g_string_append (markup, "\n");
      line = line_split + 1;
    } else {
      break;
    }
  }
  ret = g_string_free (markup, FALSE);
  GST_DEBUG ("parse_mdvdsub returning (%f+%f): %s",
      state->start_time / (double) GST_SECOND,
      state->duration / (double) GST_SECOND, ret);
  return ret;
}

static void
strip_trailing_newlines (gchar * txt)
{
  if (txt) {
    guint len;

    len = strlen (txt);
    while (len > 1 && txt[len - 1] == '\n') {
      txt[len - 1] = '\0';
      --len;
    }
  }
}

/* we want to escape text in general, but retain basic markup like
 * <i></i>, <u></u>, and <b></b>. The easiest and safest way is to
 * just unescape a white list of allowed markups again after
 * escaping everything (the text between these simple markers isn't
 * necessarily escaped, so it seems best to do it like this) */
static void
subrip_unescape_formatting (gchar * txt, gconstpointer allowed_tags_ptr,
    gboolean allows_tag_attributes)
{
  gchar *res;
  GRegex *tag_regex;
  gchar *allowed_tags_pattern, *search_pattern;
  const gchar *replace_pattern;

  /* No processing needed if no escaped tag marker found in the string. */
  if (strstr (txt, "&lt;") == NULL)
    return;

  /* Build a list of alternates for our regexp.
   * FIXME: Could be built once and stored */
  allowed_tags_pattern = g_strjoinv ("|", (gchar **) allowed_tags_ptr);
  /* Look for starting/ending escaped tags with optional attributes. */
  search_pattern = g_strdup_printf ("&lt;(/)?\\ *(%s)(%s)&gt;",
      allowed_tags_pattern, ATTRIBUTE_REGEX);
  /* And unescape appropriately */
  if (allows_tag_attributes) {
    replace_pattern = "<\\1\\2\\3>";
  } else {
    replace_pattern = "<\\1\\2>";
  }

  tag_regex = g_regex_new (search_pattern, 0, 0, NULL);
  res = g_regex_replace (tag_regex, txt, strlen (txt), 0,
      replace_pattern, 0, NULL);

  /* Replacing can fail. Return an empty string in that case. */
  if (!res) {
    strcpy (txt, "");
    return;
  }

  /* res will always be shorter than the input or identical, so this
   * copy is OK */
  strcpy (txt, res);

  g_free (res);
  g_free (search_pattern);
  g_free (allowed_tags_pattern);

  g_regex_unref (tag_regex);
}


static gboolean
subrip_remove_unhandled_tag (gchar * start, gchar * stop)
{
  gchar *tag, saved;

  tag = start + strlen ("&lt;");
  if (*tag == '/')
    ++tag;

  if (g_ascii_tolower (*tag) < 'a' || g_ascii_tolower (*tag) > 'z')
    return FALSE;

  saved = *stop;
  *stop = '\0';
  GST_LOG ("removing unhandled tag '%s'", start);
  *stop = saved;
  memmove (start, stop, strlen (stop) + 1);
  return TRUE;
}

/* remove tags we haven't explicitly allowed earlier on, like font tags
 * for example */
static void
subrip_remove_unhandled_tags (gchar * txt)
{
  gchar *pos, *gt;

  for (pos = txt; pos != NULL && *pos != '\0'; ++pos) {
    if (strncmp (pos, "&lt;", 4) == 0 && (gt = strstr (pos + 4, "&gt;"))) {
      if (subrip_remove_unhandled_tag (pos, gt + strlen ("&gt;")))
        --pos;
    }
  }
}

/* we only allow a fixed set of tags like <i>, <u> and <b>, so let's
 * take a simple approach. This code assumes the input has been
 * escaped and subrip_unescape_formatting() has then been run over the
 * input! This function adds missing closing markup tags and removes
 * broken closing tags for tags that have never been opened. */
static void
subrip_fix_up_markup (gchar ** p_txt, gconstpointer allowed_tags_ptr)
{
  gchar *cur, *next_tag;
  GPtrArray *open_tags = NULL;
  guint num_open_tags = 0;
  const gchar *iter_tag;
  guint offset = 0;
  guint index;
  gchar *cur_tag;
  gchar *end_tag;
  GRegex *tag_regex;
  GMatchInfo *match_info;
  gchar **allowed_tags = (gchar **) allowed_tags_ptr;

  g_assert (*p_txt != NULL);

  open_tags = g_ptr_array_new_with_free_func (g_free);
  cur = *p_txt;
  while (*cur != '\0') {
    next_tag = strchr (cur, '<');
    if (next_tag == NULL)
      break;
    offset = 0;
    index = 0;
    while (index < g_strv_length (allowed_tags)) {
      iter_tag = allowed_tags[index];
      /* Look for a white listed tag */
      cur_tag = g_strconcat ("<", iter_tag, ATTRIBUTE_REGEX, ">", NULL);
      tag_regex = g_regex_new (cur_tag, 0, 0, NULL);
      (void) g_regex_match (tag_regex, next_tag, 0, &match_info);

      if (g_match_info_matches (match_info)) {
        gint start_pos, end_pos;
        gchar *word = g_match_info_fetch (match_info, 0);
        g_match_info_fetch_pos (match_info, 0, &start_pos, &end_pos);
        if (start_pos == 0) {
          offset = strlen (word);
        }
        g_free (word);
      }
      g_match_info_free (match_info);
      g_regex_unref (tag_regex);
      g_free (cur_tag);
      index++;
      if (offset) {
        /* OK we found a tag, let's keep track of it */
        g_ptr_array_add (open_tags, g_ascii_strdown (iter_tag, -1));
        ++num_open_tags;
        break;
      }
    }

    if (offset) {
      next_tag += offset;
      cur = next_tag;
      continue;
    }

    if (*next_tag == '<' && *(next_tag + 1) == '/') {
      end_tag = strchr (next_tag, '>');
      if (end_tag) {
        const gchar *last = NULL;
        if (num_open_tags > 0)
          last = g_ptr_array_index (open_tags, num_open_tags - 1);
        if (num_open_tags == 0
            || g_ascii_strncasecmp (end_tag - 1, last, strlen (last))) {
          GST_LOG ("broken input, closing tag '%s' is not open", next_tag);
          /* Move everything after the tag end, including closing \0 */
          memmove (next_tag, end_tag + 1, strlen (end_tag));
          cur = next_tag;
          continue;
        } else {
          --num_open_tags;
          g_ptr_array_remove_index (open_tags, num_open_tags);
          cur = end_tag + 1;
          continue;
        }
      }
    }
    ++next_tag;
    cur = next_tag;
  }

  if (num_open_tags > 0) {
    GString *s;

    s = g_string_new (*p_txt);
    while (num_open_tags > 0) {
      GST_LOG ("adding missing closing tag '%s'",
          (char *) g_ptr_array_index (open_tags, num_open_tags - 1));
      g_string_append_c (s, '<');
      g_string_append_c (s, '/');
      g_string_append (s, g_ptr_array_index (open_tags, num_open_tags - 1));
      g_string_append_c (s, '>');
      --num_open_tags;
    }
    g_free (*p_txt);
    *p_txt = g_string_free (s, FALSE);
  }
  g_ptr_array_free (open_tags, TRUE);
}

static gboolean
parse_subrip_time (const gchar * ts_string, GstClockTime * t)
{
  gchar s[128] = { '\0', };
  gchar *end, *p;
  guint hour, min, sec, msec, len;

  while (*ts_string == ' ')
    ++ts_string;

  g_strlcpy (s, ts_string, sizeof (s));
  if ((end = strstr (s, "-->")))
    *end = '\0';
  g_strchomp (s);

  /* ms may be in these formats:
   * hh:mm:ss,500 = 500ms
   * hh:mm:ss,  5 =   5ms
   * hh:mm:ss, 5  =  50ms
   * hh:mm:ss, 50 =  50ms
   * hh:mm:ss,5   = 500ms
   * and the same with . instead of ,.
   * sscanf() doesn't differentiate between '  5' and '5' so munge
   * the white spaces within the timestamp to '0' (I'm sure there's a
   * way to make sscanf() do this for us, but how?)
   */
  g_strdelimit (s, " ", '0');
  g_strdelimit (s, ".", ',');

  /* make sure we have exactly three digits after the comma */
  p = strchr (s, ',');
  if (p == NULL) {
    /* If there isn't a ',' the timestamp is broken */
    /* https://gitlab.freedesktop.org/gstreamer/gst-plugins-base/issues/532#note_100179 */
    GST_WARNING ("failed to parse subrip timestamp string '%s'", s);
    return FALSE;
  }

  /* Check if the comma is too far into the string to avoid
   * stack overflow when zero-padding the sub-second part.
   *
   * Allow for 3 digits of hours just in case. */
  if ((p - s) > sizeof ("hhh:mm:ss,")) {
    GST_WARNING ("failed to parse subrip timestamp string '%s'", s);
    return FALSE;
  }

  ++p;
  len = strlen (p);
  if (len > 3) {
    p[3] = '\0';
  } else
    while (len < 3) {
      g_strlcat (&p[len], "0", 2);
      ++len;
    }

  GST_LOG ("parsing timestamp '%s'", s);
  if (sscanf (s, "%u:%u:%u,%u", &hour, &min, &sec, &msec) != 4) {
    /* https://www.w3.org/TR/webvtt1/#webvtt-timestamp
     *
     * The hours component is optional with webVTT, for example
     * mm:ss,500 is a valid webVTT timestamp. When not present,
     * hours is 0.
     */
    hour = 0;

    if (sscanf (s, "%u:%u,%u", &min, &sec, &msec) != 3) {
      GST_WARNING ("failed to parse subrip timestamp string '%s'", s);
      return FALSE;
    }
  }

  *t = ((hour * 3600) + (min * 60) + sec) * GST_SECOND + msec * GST_MSECOND;
  return TRUE;
}

/* cue settings are part of the WebVTT specification. They are
 * declared after the time interval in the first line of the
 * cue. Example: 00:00:01,000 --> 00:00:02,000 D:vertical-lr A:start
 * See also http://www.whatwg.org/specs/web-apps/current-work/webvtt.html
 */
static void
parse_webvtt_cue_settings (ParserState * state, const gchar * settings)
{
  GstSubParse *subparse =
      state->user_data ? GST_SUBPARSE (state->user_data) : NULL;
  gchar **splitted_settings = g_strsplit_set (settings, " \t", -1);
  gint i = 0;
  gint16 text_position, text_size;
  gint16 line_position;
  gboolean vertical_found = FALSE;
  gboolean alignment_found = FALSE;

  g_free (state->region_id);
  state->region_id = NULL;
  g_free (state->position);
  state->position = NULL;
  g_free (state->line);
  state->line = NULL;
  g_free (state->vertical);
  state->vertical = NULL;       /* Initialize to NULL */
  GST_DEBUG_OBJECT (subparse, "Parsing cue settings string: '%s'", settings);
  for (i = 0; i < g_strv_length (splitted_settings); i++) {
    if (splitted_settings[i][0] == '\0') {
      GST_LOG_OBJECT (subparse, "Skipping empty setting at index %d", i);
      continue;                 /* Skip empty strings */
    }
    GST_LOG_OBJECT (subparse, "Processing setting %d: '%s'", i,
        splitted_settings[i]);
    gboolean valid_tag = FALSE;
    if (g_str_has_prefix (splitted_settings[i], "T:")) {
      if (sscanf (splitted_settings[i], "T:%" G_GINT16_FORMAT "%%",
              &text_position) > 0) {
        state->text_position = (guint8) text_position;
        valid_tag = TRUE;
        GST_DEBUG_OBJECT (subparse, "Parsed text position: %d%%",
            text_position);
      }
    } else if (g_str_has_prefix (splitted_settings[i], "vertical:") &&
        strlen (splitted_settings[i]) > 9) {
      vertical_found = TRUE;
      g_free (state->vertical);
      state->vertical = g_strdup (splitted_settings[i] + 9);    /* Extract value after "vertical:" */
      valid_tag = TRUE;
      GST_DEBUG_OBJECT (subparse, "Parsed vertical: '%s'", state->vertical);
    } else if (g_str_has_prefix (splitted_settings[i], "line:")) {
      const gchar *line_value = splitted_settings[i] + 5;       /* Skip "line:" */
      if (g_str_has_suffix (line_value, "%")) {
        if (sscanf (line_value, "%" G_GINT16_FORMAT "%%", &line_position) > 0) {
          state->line_position = line_position;
          g_free (state->line);
          state->line = g_strdup (line_value);  /* Store "10%" */
          valid_tag = TRUE;
          GST_DEBUG_OBJECT (subparse,
              "Parsed line position: %d%%, stored line: '%s'", line_position,
              state->line);
        }
      } else {
        if (sscanf (line_value, "%" G_GINT16_FORMAT, &line_position) > 0) {
          state->line_number = line_position;
          g_free (state->line);
          state->line = g_strdup (line_value);  /* Store line number, e.g., "5" */
          valid_tag = TRUE;
          GST_DEBUG_OBJECT (subparse,
              "Parsed line number: %d, stored line: '%s'", line_position,
              state->line);
        }
      }
    } else if (g_str_has_prefix (splitted_settings[i], "S:")) {
      if (sscanf (splitted_settings[i], "S:%" G_GINT16_FORMAT "%%",
              &text_size) > 0) {
        state->text_size = (guint8) text_size;
        valid_tag = TRUE;
        GST_DEBUG_OBJECT (subparse, "Parsed text size: %d%%", text_size);
      }
    } else if (g_str_has_prefix (splitted_settings[i], "align:")
        && strlen (splitted_settings[i]) > 6) {
      g_free (state->alignment);
      state->alignment = g_strdup (splitted_settings[i] + 6);
      alignment_found = TRUE;
      valid_tag = TRUE;
      GST_DEBUG_OBJECT (subparse, "Parsed alignment: '%s'", state->alignment);
    } else if (g_str_has_prefix (splitted_settings[i], "region:")
        && strlen (splitted_settings[i]) > 7) {
      g_free (state->region_id);
      state->region_id = g_strdup (splitted_settings[i] + 7);
      valid_tag = TRUE;
      GST_DEBUG_OBJECT (subparse, "Parsed region: '%s'", state->region_id);
    } else if (g_str_has_prefix (splitted_settings[i], "position:")
        && strlen (splitted_settings[i]) > 9) {
      g_free (state->position);
      state->position = g_strdup (splitted_settings[i] + 9);
      valid_tag = TRUE;
      GST_DEBUG_OBJECT (subparse, "Parsed position: '%s'", state->position);
    }
    if (!valid_tag) {
      GST_LOG_OBJECT (subparse, "Invalid or unrecognized setting: '%s'",
          splitted_settings[i]);
    }
  }
  g_strfreev (splitted_settings);
  if (!vertical_found) {
    g_free (state->vertical);
    state->vertical = g_strdup ("");    /* Set to empty string if not found */
    GST_DEBUG_OBJECT (subparse, "No vertical setting found, set to empty");
  }
  if (!alignment_found) {
    g_free (state->alignment);
    state->alignment = g_strdup ("");
    GST_DEBUG_OBJECT (subparse, "No alignment found, set to empty");
  }
}


static gchar *
parse_subrip (ParserState * state, const gchar * line)
{
  gchar *ret;
  GstSubParse *subparse =
      state->user_data ? GST_SUBPARSE (state->user_data) : NULL;
  GST_DEBUG_OBJECT (subparse, "Parsing line in state %d: '%s'", state->state,
      line);
  switch (state->state) {
    case 0:
    {
      char *endptr;
      guint64 id;
      errno = 0;
      id = g_ascii_strtoull (line, &endptr, 10);
      GST_DEBUG_OBJECT (subparse, "Checking for cue ID: '%s'", line);
      if (id == G_MAXUINT64 && errno == ERANGE)
        state->state = 1;
      else if (id == 0 && errno == EINVAL)
        state->state = 1;
      else if (endptr != line && *endptr == '\0')
        state->state = 1;
      g_string_truncate (state->buf, 0);        // Clear buffer for new subtitle
      GST_DEBUG_OBJECT (subparse, "Transition to state %d, cleared buffer",
          state->state);
      return NULL;
    }
    case 1:
    {
      GstClockTime ts_start, ts_end;
      gchar *end_time;
      GST_DEBUG_OBJECT (subparse, "Parsing timestamp line: '%s'", line);
      if ((end_time = strstr (line, " --> ")) &&
          parse_subrip_time (line, &ts_start) &&
          parse_subrip_time (end_time + strlen (" --> "), &ts_end) &&
          ts_start <= ts_end) {
        state->state = 2;
        state->start_time = ts_start;
        state->duration = ts_end - ts_start;
        g_string_truncate (state->buf, 0);      // Ensure buffer is cleared
        GST_DEBUG_OBJECT (subparse,
            "Parsed timestamps: start=%" GST_TIME_FORMAT ", duration=%"
            GST_TIME_FORMAT, GST_TIME_ARGS (ts_start), GST_TIME_ARGS (ts_end));
      } else {
        GST_DEBUG_OBJECT (subparse, "Error parsing timestamp line '%s'", line);
        state->state = 0;
        g_string_truncate (state->buf, 0);      // Clear buffer on error
      }
      return NULL;
    }
    case 2:
    {
      guint64 clip_start = 0, clip_stop = 0;
      gboolean in_seg = FALSE;
      in_seg = gst_segment_clip (state->segment, GST_FORMAT_TIME,
          state->start_time, state->start_time + state->duration,
          &clip_start, &clip_stop);
      GST_DEBUG_OBJECT (subparse,
          "Segment clip result: in_seg=%d, clip_start=%" GST_TIME_FORMAT
          ", clip_stop=%" GST_TIME_FORMAT, in_seg, GST_TIME_ARGS (clip_start),
          GST_TIME_ARGS (clip_stop));
      if (in_seg) {
        state->start_time = clip_start;
        state->duration = clip_stop - clip_start;
      } else {
        state->state = 0;
        g_string_truncate (state->buf, 0);
        GST_DEBUG_OBJECT (subparse, "Subtitle out of segment, resetting state");
        return NULL;
      }
      if (state->buf->len)
        g_string_append_c (state->buf, '\n');
      g_string_append (state->buf, line);
      GST_DEBUG_OBJECT (subparse,
          "Appending to buffer: '%s', current buffer: '%s'", line,
          state->buf->str);
      if (strlen (line) == 0) {
        if (!g_utf8_validate (state->buf->str, state->buf->len, NULL)) {
          GST_WARNING_OBJECT (subparse, "Invalid UTF-8 in buffer: '%s'",
              state->buf->str);
          g_string_truncate (state->buf, 0);
          return NULL;
        }
        ret = g_markup_escape_text (state->buf->str, state->buf->len);
        GST_DEBUG_OBJECT (subparse, "Generated markup: '%s'", ret);
        subrip_unescape_formatting (ret, state->allowed_tags,
            state->allows_tag_attributes);
        subrip_remove_unhandled_tags (ret);
        strip_trailing_newlines (ret);
        subrip_fix_up_markup (&ret, state->allowed_tags);
        g_string_truncate (state->buf, 0);      // Clear buffer after processing
        state->state = 0;
        GST_DEBUG_OBJECT (subparse,
            "Final subtitle: '%s', resetting to state 0", ret);
        return ret;
      }
      return NULL;
    }
    default:
      g_return_val_if_reached (NULL);
  }
}

static gchar *
parse_lrc (ParserState * state, const gchar * line)
{
  gint m, s, c;
  const gchar *start;
  gint milli;

  if (line[0] != '[')
    return NULL;

  if (sscanf (line, "[%u:%02u.%03u]", &m, &s, &c) != 3 &&
      sscanf (line, "[%u:%02u.%02u]", &m, &s, &c) != 3)
    return NULL;

  start = strchr (line, ']');
  // sscanf() does not check for the trailing ] but only up to the last
  // placeholder, so there might be no ] at the end.
  if (!start)
    return NULL;

  if (start - line == 9)
    milli = 10;
  else
    milli = 1;

  state->start_time = gst_util_uint64_scale (m, 60 * GST_SECOND, 1)
      + gst_util_uint64_scale (s, GST_SECOND, 1)
      + gst_util_uint64_scale (c, milli * GST_MSECOND, 1);
  state->duration = GST_CLOCK_TIME_NONE;

  return g_strdup (start + 1);
}

static void
parse_webvtt_region_settings (ParserState * state, const gchar * settings,
    GstSubParse * subparse)
{
  gchar **splitted_settings = g_strsplit_set (settings, "\n", -1);
  GstSubParseVTTRegion *region = g_new0 (GstSubParseVTTRegion, 1);
  gint i = 0;

  region->width = 100.0;        /* Default width */
  region->lines = 3;            /* Default lines */
  region->scroll = g_strdup ("none");   /* Default scroll */

  while (i < g_strv_length (splitted_settings)) {
    gchar *setting = g_strstrip (splitted_settings[i]);
    if (strlen (setting) == 0) {
      i++;
      continue;
    }

    if (g_str_has_prefix (setting, "id:")) {
      region->id = g_strdup (setting + 3);
    } else if (g_str_has_prefix (setting, "width:")) {
      gfloat width;
      if (sscanf (setting, "width:%f%%", &width) == 1) {
        region->width = width;
      }
    } else if (g_str_has_prefix (setting, "lines:")) {
      gint lines;
      if (sscanf (setting, "lines:%d", &lines) == 1) {
        region->lines = lines;
      }
    } else if (g_str_has_prefix (setting, "regionanchor:")) {
      gfloat x, y;
      if (sscanf (setting, "regionanchor:%f%%,%f%%", &x, &y) == 2) {
        region->regionanchor_x = x;
        region->regionanchor_y = y;
      }
    } else if (g_str_has_prefix (setting, "viewportanchor:")) {
      gfloat x, y;
      if (sscanf (setting, "viewportanchor:%f%%,%f%%", &x, &y) == 2) {
        region->viewportanchor_x = x;
        region->viewportanchor_y = y;
      }
    } else if (g_str_has_prefix (setting, "scroll:")) {
      g_free (region->scroll);
      region->scroll = g_strdup (setting + 7);
    } else {
      GST_LOG_OBJECT (subparse, "Invalid or unrecognized region setting: %s",
          setting);
    }
    i++;
  }

  state->regions = g_list_append (state->regions, region);
  g_strfreev (splitted_settings);

  GST_DEBUG_OBJECT (subparse, "Parsed region: id=%s, width=%f, lines=%d, "
      "regionanchor=(%f,%f), viewportanchor=(%f,%f), scroll=%s",
      region->id, region->width, region->lines,
      region->regionanchor_x, region->regionanchor_y,
      region->viewportanchor_x, region->viewportanchor_y, region->scroll);
}


/* WebVTT is a new subtitle format for the upcoming HTML5 video track
 * element. This format is similar to Subrip, the biggest differences
 * are that there can be cue settings detailing how to display the cue
 * text and more markup tags are allowed.
 * See also http://www.whatwg.org/specs/web-apps/current-work/webvtt.html
 */

/* Structure to represent a time event (cue start or end) */
typedef struct
{
  GstClockTime time;
  GstSubParseVTTCue *cue;
  gboolean is_start;            /* TRUE for start event, FALSE for end event */
} GstSubParseCueEvent;

/* Compare function for sorting GstSubParseCueEvent by time */
static gint
compare_cue_events (gconstpointer a, gconstpointer b)
{
  const GstSubParseCueEvent *event_a = (GstSubParseCueEvent *) a;
  const GstSubParseCueEvent *event_b = (GstSubParseCueEvent *) b;
  if (event_a->time < event_b->time)
    return -1;
  if (event_a->time > event_b->time)
    return 1;
  /* If times are equal, start events come before end events to ensure proper overlap handling */
  return event_a->is_start ? -1 : 1;
}

/* Helper function to generate subtitle text for active cues */
static gchar *
generate_subtitle_text (GList * active_cues, GstSubParse * subparse)
{
  GString *result = g_string_new (NULL);
  GList *iter;
  gboolean has_valid_text = FALSE;

  GST_DEBUG_OBJECT (subparse, "Generating subtitle text for %d active cues",
      g_list_length (active_cues));

  for (iter = active_cues; iter; iter = g_list_next (iter)) {
    GstSubParseVTTCue *cue = (GstSubParseVTTCue *) iter->data;
    gchar *pango_markup = NULL;

    /* Skip cues with null, empty, or invalid text */
    if (!cue->text || cue->text[0] == '\0'
        || g_strcmp0 (cue->text, "(null)") == 0) {
      GST_DEBUG_OBJECT (subparse,
          "Skipping cue %s (counter=%u) with invalid text: %s",
          GST_STR_NULL (cue->cue_id), cue->counter, GST_STR_NULL (cue->text));
      continue;
    }

    GST_DEBUG_OBJECT (subparse,
        "Processing cue %s (counter=%u): text='%s', position=%s, align=%s, line=%s, region_id=%s, vertical=%s",
        GST_STR_NULL (cue->cue_id), cue->counter, cue->text,
        GST_STR_NULL (cue->position), GST_STR_NULL (cue->alignment),
        GST_STR_NULL (cue->line), GST_STR_NULL (cue->region_id),
        GST_STR_NULL (cue->vertical));
#ifdef HAVE_LIBCSS
    if (subparse->css_parse) {
      gchar *css_cue_id;
      if (cue->cue_id && *cue->cue_id != '\0') {
        css_cue_id = g_strdup (cue->cue_id);    /* Use actual cue ID if available */
      } else {
        css_cue_id = g_strdup_printf ("webvtt_%u", cue->counter);       /* Fallback to generated ID */
      }
      gst_cssparse_set_cue_id (subparse->css_parse, css_cue_id);
      g_free (css_cue_id);
      g_free (subparse->css_parse->align);
      subparse->css_parse->align =
          g_strdup (cue->alignment ? cue->alignment : "");
      g_free (subparse->css_parse->position);
      subparse->css_parse->position =
          g_strdup (cue->position ? cue->position : "");
      g_free (subparse->css_parse->line);
      subparse->css_parse->line = g_strdup (cue->line ? cue->line : "");
      g_free (subparse->css_parse->cue_align);
      subparse->css_parse->cue_align =
          g_strdup (cue->alignment ? cue->alignment : "");
      subparse->css_parse->viewportanchor_x =
          cue->position ? g_ascii_strtod (cue->position, NULL) : 0.0;
      subparse->css_parse->viewportanchor_y =
          cue->line ? g_ascii_strtod (cue->line, NULL) : 0.0;

      /* Apply region settings */
      GstSubParseVTTRegion *selected_region = NULL;
      if (cue->region_id) {
        GList *region_iter = subparse->state.regions;
        while (region_iter) {
          GstSubParseVTTRegion *region =
              (GstSubParseVTTRegion *) region_iter->data;
          if (g_strcmp0 (region->id, cue->region_id) == 0) {
            selected_region = region;
            break;
          }
          region_iter = g_list_next (region_iter);
        }
      }
      if (!selected_region && subparse->state.regions) {
        selected_region =
            (GstSubParseVTTRegion *) subparse->state.regions->data;
      }
      if (selected_region) {
        subparse->css_parse->region_width = selected_region->width;
        subparse->css_parse->region_lines = selected_region->lines;
        subparse->css_parse->regionanchor_x = selected_region->regionanchor_x;
        subparse->css_parse->regionanchor_y = selected_region->regionanchor_y;
        subparse->css_parse->viewportanchor_x =
            selected_region->viewportanchor_x;
        subparse->css_parse->viewportanchor_y =
            selected_region->viewportanchor_y;
        g_free (subparse->css_parse->region_scroll);
        subparse->css_parse->region_scroll = g_strdup (selected_region->scroll);
        GST_DEBUG_OBJECT (subparse,
            "Applied region: id=%s, width=%f, lines=%d, regionanchor=(%f,%f), viewportanchor=(%f,%f), scroll=%s",
            selected_region->id, selected_region->width, selected_region->lines,
            selected_region->regionanchor_x, selected_region->regionanchor_y,
            selected_region->viewportanchor_x,
            selected_region->viewportanchor_y, selected_region->scroll);
      }

      css_error code = gst_cssparse_parse (subparse->css_parse, "");
      if (code == CSS_OK) {
        pango_markup =
            gst_cssparse_to_pango_markup (subparse->css_parse, cue->text);
        GST_DEBUG_OBJECT (subparse,
            "CSS-generated Pango markup for cue %s (counter=%u): %s",
            GST_STR_NULL (cue->cue_id), cue->counter,
            pango_markup ? pango_markup : "(null)");
      } else {
        GST_WARNING_OBJECT (subparse,
            "CSS parsing failed for cue %s (counter=%u): code %d",
            GST_STR_NULL (cue->cue_id), cue->counter, code);
      }
    }
#endif

    if (!pango_markup) {
      /* Fallback: escape text and wrap in basic Pango markup */
      gchar *escaped_text = g_markup_escape_text (cue->text, -1);
      pango_markup = g_strdup_printf ("<span>%s</span>", escaped_text);
      g_free (escaped_text);
      GST_DEBUG_OBJECT (subparse,
          "Fallback Pango markup for cue %s (counter=%u): %s",
          GST_STR_NULL (cue->cue_id), cue->counter, pango_markup);
    }
    /* Append WebVTT positioning as comment with counter, end_time, and vertical */
    {
      GstSubParseVTTRegion *selected_region = NULL;
      if (cue->region_id) {
        GList *region_iter = subparse->state.regions;
        while (region_iter) {
          GstSubParseVTTRegion *region =
              (GstSubParseVTTRegion *) region_iter->data;
          if (g_strcmp0 (region->id, cue->region_id) == 0) {
            selected_region = region;
            break;
          }
          region_iter = g_list_next (region_iter);
        }
      }
      /* Fallback to default region settings if no region or regions list is empty */
      gfloat region_width = selected_region ? selected_region->width : 100.0;
      gint region_lines = selected_region ? selected_region->lines : 3;
      gfloat regionanchor_x =
          selected_region ? selected_region->regionanchor_x : 0.0;
      gfloat regionanchor_y =
          selected_region ? selected_region->regionanchor_y : 0.0;
      gfloat viewportanchor_x =
          selected_region ? selected_region->viewportanchor_x : 50.0;
      gfloat viewportanchor_y =
          selected_region ? selected_region->viewportanchor_y : 50.0;
      const gchar *scroll = selected_region ? selected_region->scroll : "none";
      const gchar *align = cue->alignment ? cue->alignment : "center";
      const gchar *cue_align = cue->alignment ? cue->alignment : "center";
      const gchar *vertical = cue->vertical ? cue->vertical : "";
      gchar *vtt_comment =
          g_strdup_printf ("<!--vtt counter=\"%u\" end_time=\"%"
          G_GUINT64_FORMAT "\" width=\"%.1f%%\" lines=\"%d\" "
          "regionanchor=\"%.1f%%,%.1f%%\" viewportanchor=\"%.1f%%,%.1f%%\" "
          "scroll=\"%s\" align=\"%s\" cue_align=\"%s\" vertical=\"%s\"-->\n",
          cue->counter, cue->end_time, region_width, region_lines,
          regionanchor_x, regionanchor_y, viewportanchor_x, viewportanchor_y,
          scroll, align, cue_align, vertical);
      g_string_append (result, vtt_comment);
      GST_DEBUG_OBJECT (subparse,
          "Appended VTT comment for cue %s (counter=%u): %s",
          GST_STR_NULL (cue->cue_id), cue->counter, vtt_comment);
      g_free (vtt_comment);
    }

    g_string_append (result, pango_markup);
    GST_DEBUG_OBJECT (subparse, "Added markup to result: %s", pango_markup);
    g_free (pango_markup);
    has_valid_text = TRUE;
  }

  if (!has_valid_text) {
    GST_DEBUG_OBJECT (subparse, "No valid text in active cues, returning NULL");
    g_string_free (result, TRUE);
    return NULL;
  }

  gchar *final_text = g_string_free (result, FALSE);
  GST_DEBUG_OBJECT (subparse, "Final subtitle text (%zu bytes): %s",
      strlen (final_text), final_text);

  /* Validate markup */
  if (!g_utf8_validate (final_text, -1, NULL)) {
    GST_WARNING_OBJECT (subparse, "Generated text is not valid UTF-8");
    g_free (final_text);
    return NULL;
  }

  return final_text;
}


static GstFlowReturn
push_subtitle_buffer (GstSubParse * self, GstClockTime start,
    GstClockTime duration, GList * active_cues)
{
  GstFlowReturn ret = GST_FLOW_OK;
  gchar *subtitle_text = NULL;

  GST_DEBUG_OBJECT (self,
      "Preparing buffer at %" GST_TIME_FORMAT " for %" GST_TIME_FORMAT
      " with %d active cues", GST_TIME_ARGS (start), GST_TIME_ARGS (duration),
      g_list_length (active_cues));

  /* Generate subtitle text from active cues */
  subtitle_text = generate_subtitle_text (active_cues, self);
  if (!subtitle_text) {
    GST_WARNING_OBJECT (self,
        "Failed to generate subtitle text for buffer at %" GST_TIME_FORMAT,
        GST_TIME_ARGS (start));
    return GST_FLOW_OK;         /* Skip empty buffers */
  }

  /* Create and fill buffer */
  GstBuffer *buf =
      gst_buffer_new_allocate (NULL, strlen (subtitle_text) + 1, NULL);
  if (!buf) {
    GST_ERROR_OBJECT (self, "Failed to allocate buffer for subtitle");
    g_free (subtitle_text);
    return GST_FLOW_ERROR;
  }

  gst_buffer_fill (buf, 0, subtitle_text, strlen (subtitle_text) + 1);
  gst_buffer_set_size (buf, strlen (subtitle_text));

  GST_BUFFER_TIMESTAMP (buf) = start;
  GST_BUFFER_DURATION (buf) = duration;

  GST_DEBUG_OBJECT (self,
      "Prepared buffer at %" GST_TIME_FORMAT " for %" GST_TIME_FORMAT
      " with text: %s, size: %" G_GSIZE_FORMAT ", refcount: %d",
      GST_TIME_ARGS (start), GST_TIME_ARGS (duration), subtitle_text,
      gst_buffer_get_size (buf), GST_MINI_OBJECT_REFCOUNT_VALUE (buf));

  /* Push buffer to src pad */
  GST_DEBUG_OBJECT (self,
      "Pushing buffer at %" GST_TIME_FORMAT " with refcount: %d to srcpad",
      GST_TIME_ARGS (start), GST_MINI_OBJECT_REFCOUNT_VALUE (buf));

  ret = gst_pad_push (self->srcpad, buf);
  if (ret != GST_FLOW_OK) {
    GST_WARNING_OBJECT (self,
        "Failed to push buffer at %" GST_TIME_FORMAT ": %s",
        GST_TIME_ARGS (start), gst_flow_get_name (ret));
  } else {
    GST_DEBUG_OBJECT (self, "Successfully pushed buffer at %" GST_TIME_FORMAT,
        GST_TIME_ARGS (start));
    gst_buffer_replace (&self->last_buffer, buf);
    GST_DEBUG_OBJECT (self, "Stored last buffer for EOS duplication");
  }

  g_free (subtitle_text);
  return ret;
}

static void
free_webvtt_cue (GstSubParseVTTCue * cue)
{
  g_free (cue->cue_id);
  g_free (cue->text);
  g_free (cue->region_id);
  g_free (cue->vertical);
  g_free (cue->alignment);
  g_free (cue->position);
  g_free (cue->line);
  g_free (cue);
}



static void
process_webvtt_cues (GstSubParse * subparse, ParserState * state)
{
  GList *events = NULL, *iter;
  GList *active_cues = NULL;
  GstClockTime last_processed_time = GST_CLOCK_TIME_NONE;
  GstClockTime min_start = GST_CLOCK_TIME_NONE;

  if (!state->active_cues) {
    GST_DEBUG_OBJECT (subparse, "No active cues to process");
    return;
  }

  /* Log all active cues */
  for (iter = state->active_cues; iter; iter = g_list_next (iter)) {
    GstSubParseVTTCue *cue = (GstSubParseVTTCue *) iter->data;
    GST_DEBUG_OBJECT (subparse,
        "Processing cue %s: text='%s', start=%" GST_TIME_FORMAT ", end=%"
        GST_TIME_FORMAT ", processed=%d",
        GST_STR_NULL (cue->cue_id), GST_STR_NULL (cue->text),
        GST_TIME_ARGS (cue->start_time), GST_TIME_ARGS (cue->end_time),
        cue->processed);
  }

  /* Calculate min_start for unprocessed cues */
  for (iter = state->active_cues; iter; iter = g_list_next (iter)) {
    GstSubParseVTTCue *cue = (GstSubParseVTTCue *) iter->data;
    if (!cue->processed && GST_CLOCK_TIME_IS_VALID (cue->start_time) &&
        (!GST_CLOCK_TIME_IS_VALID (min_start) || cue->start_time < min_start)) {
      min_start = cue->start_time;
    }
  }

  if (!GST_CLOCK_TIME_IS_VALID (min_start)) {
    GST_DEBUG_OBJECT (subparse, "No valid min_start found");
    return;
  }

  /* Handle previously processed but ongoing cues */
  iter = state->active_cues;
  while (iter) {
    GList *next = g_list_next (iter);
    GstSubParseVTTCue *cue = (GstSubParseVTTCue *) iter->data;
    if (cue->processed) {
      if (GST_CLOCK_TIME_IS_VALID (cue->end_time) && cue->end_time > min_start) {
        /* Add end event for ongoing cue */
        GstSubParseCueEvent *event = g_new0 (GstSubParseCueEvent, 1);
        event->cue = cue;
        event->time = cue->end_time;
        event->is_start = FALSE;
        events = g_list_append (events, event);

        /* If active at min_start, add to initial active_cues */
        if (cue->start_time <= min_start) {
          active_cues = g_list_append (active_cues, cue);
        }
      } else {
        /* Remove ended cue */
        GST_DEBUG_OBJECT (subparse,
            "Removing ended processed cue %s ending at %" GST_TIME_FORMAT,
            GST_STR_NULL (cue->cue_id), GST_TIME_ARGS (cue->end_time));
        state->active_cues = g_list_delete_link (state->active_cues, iter);
        free_webvtt_cue (cue);
      }
    }
    iter = next;
  }

  /* Create start and end events for unprocessed cues */
  for (iter = state->active_cues; iter; iter = g_list_next (iter)) {
    GstSubParseVTTCue *cue = (GstSubParseVTTCue *) iter->data;
    if (!cue->processed && GST_CLOCK_TIME_IS_VALID (cue->start_time) &&
        GST_CLOCK_TIME_IS_VALID (cue->end_time) &&
        cue->text && cue->text[0] != '\0'
        && g_strcmp0 (cue->text, "(null)") != 0) {
      GstSubParseCueEvent *event;

      event = g_new0 (GstSubParseCueEvent, 1);
      event->cue = cue;
      event->time = cue->start_time;
      event->is_start = TRUE;
      events = g_list_append (events, event);

      event = g_new0 (GstSubParseCueEvent, 1);
      event->cue = cue;
      event->time = cue->end_time;
      event->is_start = FALSE;
      events = g_list_append (events, event);
    } else if (!cue->processed) {
      GST_DEBUG_OBJECT (subparse,
          "Skipping invalid cue %s: start=%" GST_TIME_FORMAT ", end=%"
          GST_TIME_FORMAT ", text=%s",
          GST_STR_NULL (cue->cue_id),
          GST_TIME_ARGS (cue->start_time), GST_TIME_ARGS (cue->end_time),
          GST_STR_NULL (cue->text));
    }
  }

  /* Sort events by time */
  events = g_list_sort (events, (GCompareFunc) compare_cue_events);

  /* Log all sorted events */
  for (iter = events; iter; iter = g_list_next (iter)) {
    GstSubParseCueEvent *event = (GstSubParseCueEvent *) iter->data;
    GST_DEBUG_OBJECT (subparse,
        "Sorted event: %s for cue %s at %" GST_TIME_FORMAT,
        event->is_start ? "start" : "end", GST_STR_NULL (event->cue->cue_id),
        GST_TIME_ARGS (event->time));
  }

  last_processed_time = min_start;

  /* Process events to generate subtitle buffers */
  for (iter = events; iter; iter = g_list_next (iter)) {
    GstSubParseCueEvent *event = (GstSubParseCueEvent *) iter->data;
    GstClockTime current_time = event->time;

    /* Generate buffer for the previous interval if active cues exist */
    if (active_cues && GST_CLOCK_TIME_IS_VALID (last_processed_time) &&
        current_time > last_processed_time) {
      /* Check if interval is within segment */
      if (state->segment &&
          (last_processed_time >= state->segment->start ||
              state->segment->start == GST_CLOCK_TIME_NONE) &&
          (current_time <= state->segment->stop ||
              state->segment->stop == GST_CLOCK_TIME_NONE)) {
        /* Check if any active cue has non-empty text and is active in this interval */
        GList *cue_iter;
        GList *interval_cues = NULL;
        gboolean has_valid_text = FALSE;
        for (cue_iter = active_cues; cue_iter;
            cue_iter = g_list_next (cue_iter)) {
          GstSubParseVTTCue *cue = (GstSubParseVTTCue *) cue_iter->data;
          if (cue->text && cue->text[0] != '\0'
              && g_strcmp0 (cue->text, "(null)") != 0
              && cue->start_time <= last_processed_time
              && cue->end_time > last_processed_time) {
            has_valid_text = TRUE;
            interval_cues = g_list_append (interval_cues, cue);
            GST_DEBUG_OBJECT (subparse,
                "Active cue in buffer: id=%s, text=%s, position=%s, align=%s, line=%s",
                GST_STR_NULL (cue->cue_id), cue->text,
                GST_STR_NULL (cue->position), GST_STR_NULL (cue->alignment),
                GST_STR_NULL (cue->line));
          } else {
            GST_DEBUG_OBJECT (subparse,
                "Skipping inactive or invalid cue %s: start=%" GST_TIME_FORMAT
                ", end=%" GST_TIME_FORMAT ", text=%s",
                GST_STR_NULL (cue->cue_id), GST_TIME_ARGS (cue->start_time),
                GST_TIME_ARGS (cue->end_time), GST_STR_NULL (cue->text));
          }
        }

        if (has_valid_text) {
          GST_DEBUG_OBJECT (subparse,
              "Creating buffer for interval %" GST_TIME_FORMAT " to %"
              GST_TIME_FORMAT " with %d active cues",
              GST_TIME_ARGS (last_processed_time), GST_TIME_ARGS (current_time),
              g_list_length (interval_cues));

          GstFlowReturn ret =
              push_subtitle_buffer (subparse, last_processed_time,
              current_time - last_processed_time, interval_cues);
          if (ret != GST_FLOW_OK) {
            GST_WARNING_OBJECT (subparse, "Failed to push buffer at %"
                GST_TIME_FORMAT ": %s",
                GST_TIME_ARGS (last_processed_time), gst_flow_get_name (ret));
          }
        } else {
          GST_DEBUG_OBJECT (subparse,
              "Skipping buffer for interval %" GST_TIME_FORMAT " to %"
              GST_TIME_FORMAT " due to no valid text",
              GST_TIME_ARGS (last_processed_time),
              GST_TIME_ARGS (current_time));
        }

        g_list_free (interval_cues);
      } else {
        GST_DEBUG_OBJECT (subparse,
            "Interval %" GST_TIME_FORMAT " to %" GST_TIME_FORMAT
            " outside segment start=%" GST_TIME_FORMAT ", stop=%"
            GST_TIME_FORMAT, GST_TIME_ARGS (last_processed_time),
            GST_TIME_ARGS (current_time), GST_TIME_ARGS (state->segment->start),
            GST_TIME_ARGS (state->segment->stop));
      }
    }

    /* Update active cues */
    if (event->is_start) {
      active_cues = g_list_append (active_cues, event->cue);
      event->cue->processed = TRUE;
    } else {
      active_cues = g_list_remove (active_cues, event->cue);
    }

    last_processed_time = current_time;
  }

  /* Process any remaining active cues with a loop to handle staggered end times */
  while (active_cues) {
    GstClockTime next_end_time = GST_CLOCK_TIME_NONE;
    GList *cue_iter;

    /* Find the earliest end time among active cues */
    for (cue_iter = active_cues; cue_iter; cue_iter = g_list_next (cue_iter)) {
      GstSubParseVTTCue *cue = (GstSubParseVTTCue *) cue_iter->data;
      if (GST_CLOCK_TIME_IS_VALID (cue->end_time) &&
          (!GST_CLOCK_TIME_IS_VALID (next_end_time) ||
              cue->end_time < next_end_time)) {
        next_end_time = cue->end_time;
      }
    }

    if (!GST_CLOCK_TIME_IS_VALID (next_end_time) ||
        next_end_time <= last_processed_time) {
      /* No valid next end time or it's not advancing, break to avoid infinite loop */
      break;
    }

    /* Push buffer for the interval if it advances time */
    if (GST_CLOCK_TIME_IS_VALID (last_processed_time) &&
        next_end_time > last_processed_time) {
      /* Check if interval is within segment */
      if (state->segment &&
          (last_processed_time >= state->segment->start ||
              state->segment->start == GST_CLOCK_TIME_NONE) &&
          (next_end_time <= state->segment->stop ||
              state->segment->stop == GST_CLOCK_TIME_NONE)) {
        /* Collect interval cues: all current active cues are valid here */
        GList *interval_cues = NULL;
        gboolean has_valid_text = FALSE;
        for (cue_iter = active_cues; cue_iter;
            cue_iter = g_list_next (cue_iter)) {
          GstSubParseVTTCue *cue = (GstSubParseVTTCue *) cue_iter->data;
          if (cue->text && cue->text[0] != '\0'
              && g_strcmp0 (cue->text, "(null)") != 0
              && cue->start_time <= last_processed_time
              && cue->end_time > last_processed_time) {
            has_valid_text = TRUE;
            interval_cues = g_list_append (interval_cues, cue);
            GST_DEBUG_OBJECT (subparse,
                "Active cue in final buffer: id=%s, text=%s, position=%s, align=%s, line=%s",
                GST_STR_NULL (cue->cue_id), cue->text,
                GST_STR_NULL (cue->position), GST_STR_NULL (cue->alignment),
                GST_STR_NULL (cue->line));
          } else {
            GST_DEBUG_OBJECT (subparse,
                "Skipping inactive or invalid cue %s: start=%" GST_TIME_FORMAT
                ", end=%" GST_TIME_FORMAT ", text=%s",
                GST_STR_NULL (cue->cue_id), GST_TIME_ARGS (cue->start_time),
                GST_TIME_ARGS (cue->end_time), GST_STR_NULL (cue->text));
          }
        }

        if (has_valid_text) {
          GST_DEBUG_OBJECT (subparse,
              "Creating final buffer for interval %" GST_TIME_FORMAT " to %"
              GST_TIME_FORMAT " with %d active cues",
              GST_TIME_ARGS (last_processed_time),
              GST_TIME_ARGS (next_end_time), g_list_length (interval_cues));

          GstFlowReturn ret =
              push_subtitle_buffer (subparse, last_processed_time,
              next_end_time - last_processed_time, interval_cues);
          if (ret != GST_FLOW_OK) {
            GST_WARNING_OBJECT (subparse, "Failed to push final buffer at %"
                GST_TIME_FORMAT ": %s",
                GST_TIME_ARGS (last_processed_time), gst_flow_get_name (ret));
          }
        } else {
          GST_DEBUG_OBJECT (subparse,
              "Skipping final buffer for interval %" GST_TIME_FORMAT " to %"
              GST_TIME_FORMAT " due to no valid text",
              GST_TIME_ARGS (last_processed_time),
              GST_TIME_ARGS (next_end_time));
        }

        g_list_free (interval_cues);
      }
    }

    /* Remove cues that end at or before next_end_time */
    cue_iter = active_cues;
    while (cue_iter) {
      GList *next = g_list_next (cue_iter);
      GstSubParseVTTCue *cue = (GstSubParseVTTCue *) cue_iter->data;
      if (GST_CLOCK_TIME_IS_VALID (cue->end_time) &&
          cue->end_time <= next_end_time) {
        active_cues = g_list_delete_link (active_cues, cue_iter);
        free_webvtt_cue (cue);
      }
      cue_iter = next;
    }

    last_processed_time = next_end_time;
  }

  /* Free events */
  g_list_free_full (events, g_free);

  /* Remove processed cues from state->active_cues */
  iter = state->active_cues;
  while (iter) {
    GList *next = g_list_next (iter);
    GstSubParseVTTCue *cue = (GstSubParseVTTCue *) iter->data;
    if (cue->processed && GST_CLOCK_TIME_IS_VALID (cue->end_time) &&
        cue->end_time < last_processed_time) {
      GST_DEBUG_OBJECT (subparse, "Removing processed cue %s ending at %"
          GST_TIME_FORMAT, GST_STR_NULL (cue->cue_id),
          GST_TIME_ARGS (cue->end_time));
      state->active_cues = g_list_delete_link (state->active_cues, iter);
      free_webvtt_cue (cue);
    }
    iter = next;
  }

  if (!state->active_cues) {
    GST_DEBUG_OBJECT (subparse, "No valid cues to process");
  }
}



/* Parse WebVTT format */
static gchar *
parse_webvtt (ParserState * state, const gchar * line)
{
  /* Cue IDs are optional in WebVTT, but not in subrip,
   * so when in state 0 (cue ID), also check if we're
   * already at the start --> end time marker */
  if (!state || !state->user_data) {
    GST_WARNING ("ParserState or user_data NULL, cannot parse");
    return NULL;
  }

  GstSubParse *subparse = GST_SUBPARSE (state->user_data);
  gchar *trimmed_line = g_strstrip (g_strdup (line));
  const gchar *orig_line = line;

  GST_DEBUG_OBJECT (subparse,
      "Processing line: '%s' (trimmed: '%s', state: %d, buf: %p, '%s')",
      orig_line, trimmed_line, state->state, state->buf,
      GST_STR_NULL (state->buf ? state->buf->str : "(empty)"));

  if (state->state == 0 || state->state == 1) {
#ifdef HAVE_LIBCSS
    if (subparse && state->state == 0 &&
        g_ascii_strcasecmp (trimmed_line, "STYLE") == 0) {
      GST_DEBUG_OBJECT (subparse, "Found WebVTT STYLE block");
      state->state = 3;
      if (!state->buf) {
        state->buf = g_string_new (NULL);
      }
      g_free (trimmed_line);
      return NULL;
    }
#endif
    if (g_ascii_strcasecmp (trimmed_line, "REGION") == 0) {
      GST_DEBUG_OBJECT (subparse, "Found WebVTT REGION block");
      state->state = 4;
      if (!state->buf) {
        state->buf = g_string_new (NULL);
      }
      g_free (trimmed_line);
      return NULL;
    }
    if (state->state == 0 &&
        g_ascii_strncasecmp (trimmed_line, "WEBVTT", 6) == 0) {
      GST_DEBUG_OBJECT (subparse, "Found WebVTT header");
      g_free (trimmed_line);
      return NULL;
    }
    if (trimmed_line[0] == '\0') {
      GST_DEBUG_OBJECT (subparse, "Empty line, staying in state %d",
          state->state);
      g_free (trimmed_line);
      return NULL;
    }

    GstClockTime ts_start, ts_end;
    gchar *end_time;
    gchar *cue_settings = NULL;

    if ((end_time = strstr (trimmed_line, " --> ")) &&
        parse_subrip_time (trimmed_line, &ts_start) &&
        parse_subrip_time (end_time + strlen (" --> "), &ts_end) &&
        ts_start <= ts_end) {
      GST_DEBUG_OBJECT (subparse, "Transitioning to state 2 for timestamp");
      state->state = 2;
      state->start_time = ts_start;
      state->duration = ts_end - ts_start;
      cue_settings = strstr (end_time + strlen (" --> "), " ");
      if (!state->buf) {
        state->buf = g_string_new (NULL);
      }
#ifdef HAVE_LIBCSS
      if (subparse->css_parse) {
        gst_cssparse_reinit (subparse->css_parse);
      }
#endif
      if (cue_settings) {
        parse_webvtt_cue_settings (state, cue_settings + 1);
      } else {
        g_free (state->vertical);
        state->vertical = g_strdup ("");
        g_free (state->alignment);
        state->alignment = g_strdup ("");
        g_free (state->region_id);
        state->region_id = NULL;
        g_free (state->position);
        state->position = NULL;
        g_free (state->line);
        state->line = NULL;
      }

      GstSubParseVTTCue *cue = g_new0 (GstSubParseVTTCue, 1);
      cue->cue_id = g_strdup (state->cue_id);
      cue->start_time = ts_start;
      cue->end_time = ts_end;
      cue->region_id = g_strdup (state->region_id);
      cue->vertical = g_strdup (state->vertical);
      cue->alignment = g_strdup (state->alignment);
      cue->position = g_strdup (state->position);
      cue->line = g_strdup (state->line);
      cue->text_position = state->text_position;
      cue->text_size = state->text_size;
      cue->line_position = state->line_position;
      cue->line_number = state->line_number;
      cue->processed = FALSE;
      cue->counter = webvtt_cue_counter++;      /* Assign unique counter */

      /* Add cue to active_cues immediately */
      state->active_cues = g_list_append (state->active_cues, cue);
      GST_DEBUG_OBJECT (subparse,
          "Added cue to active_cues: id=%s, counter=%u, start=%" GST_TIME_FORMAT
          ", end=%" GST_TIME_FORMAT, GST_STR_NULL (cue->cue_id), cue->counter,
          GST_TIME_ARGS (cue->start_time), GST_TIME_ARGS (cue->end_time));

      g_free (trimmed_line);
      return NULL;
    }

    state->state = 1;
    g_free (state->cue_id);
    state->cue_id = g_strdup (trimmed_line);
    if (!state->buf) {
      state->buf = g_string_new (NULL);
    }
    g_string_assign (state->buf, "");
    g_free (trimmed_line);
    return NULL;
  }
#ifdef HAVE_LIBCSS
  else if (state->state == 3 && subparse) {
    if (trimmed_line[0] == '\0') {
      if (state->buf && state->buf->len > 0) {
        gchar *css_data = g_string_free (state->buf, FALSE);
        css_error code = gst_cssparse_parse (subparse->css_parse, css_data);
        if (code != CSS_OK) {
          GST_WARNING_OBJECT (subparse, "CSS parsing failed with code %d",
              code);
        }
        g_free (css_data);
      }
      state->buf = NULL;
      state->state = 0;
      g_free (trimmed_line);
      return NULL;
    } else {
      if (!state->buf) {
        state->buf = g_string_new (NULL);
      }
      g_string_append (state->buf, trimmed_line);
      g_string_append_c (state->buf, '\n');
      g_free (trimmed_line);
      return NULL;
    }
  } else
#endif
  if (state->state == 4 && subparse) {
    if (trimmed_line[0] == '\0') {
      if (state->buf && state->buf->len > 0) {
        gchar *region_data = g_string_free (state->buf, FALSE);
        parse_webvtt_region_settings (state, region_data, subparse);
        g_free (region_data);
      }
      state->buf = NULL;
      state->state = 0;
      g_free (trimmed_line);
      return NULL;
    } else {
      if (!state->buf) {
        state->buf = g_string_new (NULL);
      }
      g_string_append (state->buf, trimmed_line);
      g_string_append_c (state->buf, '\n');
      g_free (trimmed_line);
      return NULL;
    }
  } else if (state->state == 2) {
    if (trimmed_line[0] == '\0') {
      GST_DEBUG_OBJECT (subparse,
          "Empty line in CUE_TEXT state, finalizing cue with cue_id: '%s'",
          GST_STR_NULL (state->cue_id));

      GstSubParseVTTCue *cue = NULL;
      GList *iter = state->active_cues;
      while (iter) {
        GstSubParseVTTCue *existing_cue = (GstSubParseVTTCue *) iter->data;
        if (g_strcmp0 (existing_cue->cue_id, state->cue_id) == 0 &&
            existing_cue->start_time == state->start_time &&
            existing_cue->end_time == state->start_time + state->duration) {
          cue = existing_cue;
          break;
        }
        iter = g_list_next (iter);
      }

      if (!cue) {
        GST_WARNING_OBJECT (subparse,
            "No matching cue found for cue_id '%s', start=%" GST_TIME_FORMAT,
            GST_STR_NULL (state->cue_id), GST_TIME_ARGS (state->start_time));
        g_free (trimmed_line);
        return NULL;
      }

      if (state->buf && state->buf->len > 0) {
        g_free (cue->text);
        cue->text = g_strdup (g_strchomp (state->buf->str));
        GST_DEBUG_OBJECT (subparse, "Set text for cue '%s' (counter=%u): '%s'",
            GST_STR_NULL (cue->cue_id), cue->counter, cue->text);
      } else {
        GST_WARNING_OBJECT (subparse,
            "No text for cue '%s' (counter=%u), setting empty text",
            GST_STR_NULL (cue->cue_id), cue->counter);
        g_free (cue->text);
        cue->text = g_strdup ("");
      }

      /* Validate cue before finalizing */
      if (cue->text && cue->text[0] != '\0' &&
          g_strcmp0 (cue->text, "(null)") != 0 &&
          GST_CLOCK_TIME_IS_VALID (cue->start_time) &&
          GST_CLOCK_TIME_IS_VALID (cue->end_time)) {
        GST_DEBUG_OBJECT (subparse,
            "Validated cue '%s' (counter=%u): start=%" GST_TIME_FORMAT ", end=%"
            GST_TIME_FORMAT ", text='%s'", GST_STR_NULL (cue->cue_id),
            cue->counter, GST_TIME_ARGS (cue->start_time),
            GST_TIME_ARGS (cue->end_time), cue->text);
      } else {
        GST_DEBUG_OBJECT (subparse,
            "Removing invalid cue '%s' (counter=%u): start=%" GST_TIME_FORMAT
            ", end=%" GST_TIME_FORMAT ", text='%s'", GST_STR_NULL (cue->cue_id),
            cue->counter, GST_TIME_ARGS (cue->start_time),
            GST_TIME_ARGS (cue->end_time), GST_STR_NULL (cue->text));
        state->active_cues = g_list_remove (state->active_cues, cue);
        free_webvtt_cue (cue);
      }

      g_string_truncate (state->buf, 0);
      g_free (state->cue_id);
      state->cue_id = NULL;
      state->start_time = GST_CLOCK_TIME_NONE;
      state->duration = GST_CLOCK_TIME_NONE;
      g_free (state->position);
      g_free (state->line);
      g_free (state->alignment);
      g_free (state->region_id);
      state->position = state->line = state->alignment = state->region_id =
          NULL;
#ifdef HAVE_LIBCSS
      if (subparse->css_parse)
        gst_cssparse_reinit (subparse->css_parse);
#endif
      state->state = 0;

      GST_DEBUG_OBJECT (subparse, "Current active cues count: %d",
          g_list_length (state->active_cues));
      g_free (trimmed_line);
      return NULL;
    }

    if (!state->buf) {
      state->buf = g_string_new (NULL);
    }
    g_string_append (state->buf, trimmed_line);
    g_string_append_c (state->buf, '\n');
    g_free (trimmed_line);
    return NULL;
  }

  GST_WARNING_OBJECT (subparse, "Unexpected state %d for line '%s'",
      state->state, trimmed_line);
  g_free (trimmed_line);
  return NULL;
}


static void
unescape_newlines_br (gchar * read)
{
  gchar *write = read;

  /* Replace all occurrences of '[br]' with a newline as version 2
   * of the subviewer format uses this for newlines */

  if (read[0] == '\0' || read[1] == '\0' || read[2] == '\0' || read[3] == '\0')
    return;

  do {
    if (strncmp (read, "[br]", 4) == 0) {
      *write = '\n';
      read += 4;
    } else {
      *write = *read;
      read++;
    }
    write++;
  } while (*read);

  *write = '\0';
}

static gchar *
parse_subviewer (ParserState * state, const gchar * line)
{
  guint h1, m1, s1, ms1;
  guint h2, m2, s2, ms2;
  gchar *ret;

  /* TODO: Maybe also parse the fields in the header, especially DELAY.
   * For examples see the unit test or
   * http://www.doom9.org/index.html?/sub.htm */

  switch (state->state) {
    case 0:
      /* looking for start_time,end_time */
      if (sscanf (line, "%u:%u:%u.%u,%u:%u:%u.%u",
              &h1, &m1, &s1, &ms1, &h2, &m2, &s2, &ms2) == 8) {
        state->state = 1;
        state->start_time =
            (((guint64) h1) * 3600 + m1 * 60 + s1) * GST_SECOND +
            ms1 * GST_MSECOND;
        state->duration =
            (((guint64) h2) * 3600 + m2 * 60 + s2) * GST_SECOND +
            ms2 * GST_MSECOND - state->start_time;
      }
      return NULL;
    case 1:
    {
      /* No need to parse that text if it's out of segment */
      guint64 clip_start = 0, clip_stop = 0;
      gboolean in_seg = FALSE;

      /* Check our segment start/stop */
      in_seg = gst_segment_clip (state->segment, GST_FORMAT_TIME,
          state->start_time, state->start_time + state->duration,
          &clip_start, &clip_stop);

      if (in_seg) {
        state->start_time = clip_start;
        state->duration = clip_stop - clip_start;
      } else {
        state->state = 0;
        return NULL;
      }
    }
      /* looking for subtitle text; empty line ends this subtitle entry */
      if (state->buf->len)
        g_string_append_c (state->buf, '\n');
      g_string_append (state->buf, line);
      if (strlen (line) == 0) {
        ret = g_strdup (state->buf->str);
        unescape_newlines_br (ret);
        strip_trailing_newlines (ret);
        g_string_truncate (state->buf, 0);
        state->state = 0;
        return ret;
      }
      return NULL;
    default:
      g_assert_not_reached ();
      return NULL;
  }
}

static gchar *
parse_mpsub (ParserState * state, const gchar * line)
{
  gchar *ret;
  float t1, t2;

  switch (state->state) {
    case 0:
      /* looking for two floats (offset, duration) */
      if (sscanf (line, "%f %f", &t1, &t2) == 2) {
        state->state = 1;
        state->start_time += state->duration + GST_SECOND * t1;
        state->duration = GST_SECOND * t2;
      }
      return NULL;
    case 1:
    {                           /* No need to parse that text if it's out of segment */
      guint64 clip_start = 0, clip_stop = 0;
      gboolean in_seg = FALSE;

      /* Check our segment start/stop */
      in_seg = gst_segment_clip (state->segment, GST_FORMAT_TIME,
          state->start_time, state->start_time + state->duration,
          &clip_start, &clip_stop);

      if (in_seg) {
        state->start_time = clip_start;
        state->duration = clip_stop - clip_start;
      } else {
        state->state = 0;
        return NULL;
      }
    }
      /* looking for subtitle text; empty line ends this
       * subtitle entry */
      if (state->buf->len)
        g_string_append_c (state->buf, '\n');
      g_string_append (state->buf, line);
      if (strlen (line) == 0) {
        ret = g_strdup (state->buf->str);
        g_string_truncate (state->buf, 0);
        state->state = 0;
        return ret;
      }
      return NULL;
    default:
      g_assert_not_reached ();
      return NULL;
  }
}

static const gchar *
dks_skip_timestamp (const gchar * line)
{
  while (*line && *line != ']')
    line++;
  if (*line == ']')
    line++;
  return line;
}

static gchar *
parse_dks (ParserState * state, const gchar * line)
{
  guint h, m, s;

  switch (state->state) {
    case 0:
      /* Looking for the start time and text */
      if (sscanf (line, "[%u:%u:%u]", &h, &m, &s) == 3) {
        const gchar *text;
        state->start_time = (((guint64) h) * 3600 + m * 60 + s) * GST_SECOND;
        text = dks_skip_timestamp (line);
        if (*text) {
          state->state = 1;
          g_string_append (state->buf, text);
        }
      }
      return NULL;
    case 1:
    {
      guint64 clip_start = 0, clip_stop = 0;
      gboolean in_seg;
      gchar *ret;

      /* Looking for the end time */
      if (sscanf (line, "[%u:%u:%u]", &h, &m, &s) == 3) {
        state->state = 0;
        state->duration = (((guint64) h) * 3600 + m * 60 + s) * GST_SECOND -
            state->start_time;
      } else {
        GST_WARNING ("Failed to parse subtitle end time");
        return NULL;
      }

      /* Check if this subtitle is out of the current segment */
      in_seg = gst_segment_clip (state->segment, GST_FORMAT_TIME,
          state->start_time, state->start_time + state->duration,
          &clip_start, &clip_stop);

      if (!in_seg) {
        return NULL;
      }

      state->start_time = clip_start;
      state->duration = clip_stop - clip_start;

      ret = g_strdup (state->buf->str);
      g_string_truncate (state->buf, 0);
      unescape_newlines_br (ret);
      return ret;
    }
    default:
      g_assert_not_reached ();
      return NULL;
  }
}

static void
parser_state_init (ParserState * state)
{
  GST_DEBUG ("initialising parser");

  if (state->buf) {
    g_string_truncate (state->buf, 0);
  } else {
    state->buf = g_string_new (NULL);
  }

  state->start_time = 0;
  state->duration = 0;
  state->max_duration = 0;      /* no limit */
  state->state = 0;
  state->segment = NULL;
  g_free (state->cue_id);
  state->cue_id = NULL;
  g_free (state->vertical);
  state->vertical = g_strdup ("");
  g_free (state->alignment);
  state->alignment = g_strdup ("");
  g_free (state->region_id);
  state->region_id = NULL;
  g_free (state->position);
  state->position = NULL;
  g_free (state->line);
  state->line = NULL;
  state->text_position = 0;
  state->text_size = 0;
  state->line_position = 0;
  state->line_number = 0;
  state->active_cues = NULL;    /* Initialize active cues list */
}

static void
parser_state_dispose (GstSubParse * self, ParserState * state)
{
  if (state->buf) {
    g_string_free (state->buf, TRUE);
    state->buf = NULL;
  }

  g_free (state->vertical);
  state->vertical = NULL;
  g_free (state->alignment);
  state->alignment = NULL;
  g_free (state->cue_id);
  state->cue_id = NULL;
  g_free (state->region_id);
  state->region_id = NULL;
  g_free (state->position);
  state->position = NULL;
  g_free (state->line);
  state->line = NULL;

  /* Free active cues */
  GList *iter = state->active_cues;
  while (iter) {
    GstSubParseVTTCue *cue = (GstSubParseVTTCue *) iter->data;
    g_free (cue->cue_id);
    g_free (cue->text);
    g_free (cue->region_id);
    g_free (cue->vertical);
    g_free (cue->alignment);
    g_free (cue->position);
    g_free (cue->line);
    g_free (cue);
    iter = g_list_next (iter);
  }
  g_list_free (state->active_cues);
  state->active_cues = NULL;

  /* Free regions */
  iter = state->regions;
  while (iter) {
    GstSubParseVTTRegion *region = (GstSubParseVTTRegion *) iter->data;
    g_free (region->id);
    g_free (region->scroll);
    g_free (region);
    iter = g_list_next (iter);
  }
  g_list_free (state->regions);
  state->regions = NULL;
  if (state->user_data) {
    switch (self->parser_type) {
      case GST_SUB_PARSE_FORMAT_QTTEXT:
        qttext_context_deinit (state);
        break;
      case GST_SUB_PARSE_FORMAT_SAMI:
        sami_context_deinit (state);
        break;
      default:
        break;
    }
  }
  state->allowed_tags = NULL;
}



static GstCaps *
gst_sub_parse_format_autodetect (GstSubParse * self)
{
  gchar *data;
  GstSubParseFormat format;

  if (strlen (self->textbuf->str) < 6) {
    GST_DEBUG ("File too small to be a subtitles file");
    return NULL;
  }

  data = g_strndup (self->textbuf->str, 35);
  format = gst_sub_parse_data_format_autodetect (data);
  g_free (data);

  self->parser_type = format;
  self->subtitle_codec = gst_sub_parse_get_format_description (format);
  parser_state_init (&self->state);
  self->state.user_data = self; /* Set user_data to GstSubParse instance */
  GST_LOG_OBJECT (self, "Set state->user_data to %p", self);
  self->state.allowed_tags = NULL;

  switch (format) {
    case GST_SUB_PARSE_FORMAT_MDVDSUB:
      self->parse_line = parse_mdvdsub;
      return gst_caps_new_simple ("text/x-raw",
          "format", G_TYPE_STRING, "pango-markup", NULL);
    case GST_SUB_PARSE_FORMAT_SUBRIP:
      self->state.allowed_tags = (gpointer) allowed_srt_tags;
      self->state.allows_tag_attributes = FALSE;
      self->parse_line = parse_subrip;
      return gst_caps_new_simple ("text/x-raw",
          "format", G_TYPE_STRING, "pango-markup", NULL);
    case GST_SUB_PARSE_FORMAT_MPSUB:
      self->parse_line = parse_mpsub;
      return gst_caps_new_simple ("text/x-raw",
          "format", G_TYPE_STRING, "utf8", NULL);
    case GST_SUB_PARSE_FORMAT_SAMI:
      self->parse_line = parse_sami;
      sami_context_init (&self->state);
      return gst_caps_new_simple ("text/x-raw",
          "format", G_TYPE_STRING, "pango-markup", NULL);
    case GST_SUB_PARSE_FORMAT_TMPLAYER:
      self->parse_line = parse_tmplayer;
      self->state.max_duration = 5 * GST_SECOND;
      return gst_caps_new_simple ("text/x-raw",
          "format", G_TYPE_STRING, "utf8", NULL);
    case GST_SUB_PARSE_FORMAT_MPL2:
      self->parse_line = parse_mpl2;
      return gst_caps_new_simple ("text/x-raw",
          "format", G_TYPE_STRING, "pango-markup", NULL);
    case GST_SUB_PARSE_FORMAT_DKS:
      self->parse_line = parse_dks;
      return gst_caps_new_simple ("text/x-raw",
          "format", G_TYPE_STRING, "utf8", NULL);
    case GST_SUB_PARSE_FORMAT_VTT:
      self->state.allowed_tags = (gpointer) allowed_vtt_tags;
      self->state.allows_tag_attributes = TRUE;
      self->parse_line = parse_webvtt;
      return gst_caps_new_simple ("text/x-raw",
          "format", G_TYPE_STRING, "pango-markup", NULL);
    case GST_SUB_PARSE_FORMAT_SUBVIEWER:
      self->parse_line = parse_subviewer;
      return gst_caps_new_simple ("text/x-raw",
          "format", G_TYPE_STRING, "utf8", NULL);
    case GST_SUB_PARSE_FORMAT_QTTEXT:
      self->parse_line = parse_qttext;
      qttext_context_init (&self->state);
      return gst_caps_new_simple ("text/x-raw",
          "format", G_TYPE_STRING, "pango-markup", NULL);
    case GST_SUB_PARSE_FORMAT_LRC:
      self->parse_line = parse_lrc;
      return gst_caps_new_simple ("text/x-raw",
          "format", G_TYPE_STRING, "utf8", NULL);
    case GST_SUB_PARSE_FORMAT_UNKNOWN:
    default:
      GST_DEBUG ("no subtitle format detected");
      GST_ELEMENT_ERROR (self, STREAM, WRONG_TYPE,
          ("The input is not a valid/supported subtitle file"), (NULL));
      return NULL;
  }
}

static void
feed_textbuf (GstSubParse * self, GstBuffer * buf)
{
  gboolean discont;
  gsize consumed;
  gchar *input = NULL;
  const guint8 *data;
  gsize avail;

  discont = GST_BUFFER_IS_DISCONT (buf);

  if (GST_BUFFER_OFFSET_IS_VALID (buf) &&
      GST_BUFFER_OFFSET (buf) != self->offset) {
    self->offset = GST_BUFFER_OFFSET (buf);
    discont = TRUE;
  }

  if (discont) {
    GST_INFO ("discontinuity");
    /* flush the parser state */
    parser_state_init (&self->state);
    g_string_truncate (self->textbuf, 0);
    gst_adapter_clear (self->adapter);
    if (self->parser_type == GST_SUB_PARSE_FORMAT_SAMI)
      sami_context_reset (&self->state);
    /* we could set a flag to make sure that the next buffer we push out also
     * has the DISCONT flag set, but there's no point really given that it's
     * subtitles which are discontinuous by nature. */
  }

  self->offset += gst_buffer_get_size (buf);

  gst_adapter_push (self->adapter, buf);

  avail = gst_adapter_available (self->adapter);
  data = gst_adapter_map (self->adapter, avail);
  input = convert_encoding (self, (const gchar *) data, avail, &consumed);

  if (input && consumed > 0) {
    self->textbuf = g_string_append (self->textbuf, input);
    gst_adapter_unmap (self->adapter);
    gst_adapter_flush (self->adapter, consumed);
  } else {
    gst_adapter_unmap (self->adapter);
  }

  g_free (input);
}


static void
xml_text (GMarkupParseContext * context,
    const gchar * text, gsize text_len, gpointer user_data, GError ** error)
{
  gchar **accum = (gchar **) user_data;
  gchar *concat;

  if (*accum) {
    concat = g_strconcat (*accum, text, NULL);
    g_free (*accum);
    *accum = concat;
  } else {
    *accum = g_strdup (text);
  }
}

static gchar *
strip_pango_markup (gchar * markup, GError ** error)
{
  GMarkupParser parser = { 0, };
  GMarkupParseContext *context;
  gchar *accum = NULL;

  parser.text = xml_text;
  context = g_markup_parse_context_new (&parser, 0, &accum, NULL);

  g_markup_parse_context_parse (context, "<root>", 6, NULL);
  g_markup_parse_context_parse (context, markup, strlen (markup), error);
  g_markup_parse_context_parse (context, "</root>", 7, NULL);
  if (*error)
    goto error;

  g_markup_parse_context_end_parse (context, error);
  if (*error)
    goto error;

done:
  g_markup_parse_context_free (context);
  return accum;

error:
  g_free (accum);
  accum = NULL;
  goto done;
}

static gboolean
gst_sub_parse_negotiate (GstSubParse * self, GstCaps * preferred)
{
  GstCaps *caps;
  gboolean ret = FALSE;
  const GstStructure *s1, *s2;

  caps = gst_pad_get_allowed_caps (self->srcpad);

  s1 = gst_caps_get_structure (preferred, 0);

  if (!g_strcmp0 (gst_structure_get_string (s1, "format"), "utf8")) {
    GstCaps *intersected = gst_caps_intersect (caps, preferred);
    gst_caps_unref (caps);
    caps = intersected;
  }

  caps = gst_caps_fixate (caps);

  if (gst_caps_is_empty (caps)) {
    goto done;
  }

  s2 = gst_caps_get_structure (caps, 0);

  self->strip_pango_markup =
      !g_strcmp0 (gst_structure_get_string (s2, "format"), "utf8")
      && !g_strcmp0 (gst_structure_get_string (s1, "format"), "pango-markup");

  if (self->strip_pango_markup) {
    GST_INFO_OBJECT (self, "We will convert from pango-markup to utf8");
  }

  ret = gst_pad_set_caps (self->srcpad, caps);

done:
  gst_caps_unref (caps);
  return ret;
}

static GstFlowReturn
check_initial_events (GstSubParse * self)
{
  gboolean need_tags = FALSE;

  /* make sure we know the format */
  if (G_UNLIKELY (self->parser_type == GST_SUB_PARSE_FORMAT_UNKNOWN)) {
    GstCaps *preferred;

    if (!(preferred = gst_sub_parse_format_autodetect (self))) {
      return GST_FLOW_NOT_NEGOTIATED;
    }

    if (!gst_sub_parse_negotiate (self, preferred)) {
      gst_caps_unref (preferred);
      return GST_FLOW_NOT_NEGOTIATED;
    }

    gst_caps_unref (preferred);

    need_tags = TRUE;
  }

  /* Push newsegment if needed */
  if (self->need_segment) {
    GstEvent *segment_event = gst_event_new_segment (&self->segment);
    GST_LOG_OBJECT (self, "pushing newsegment event with %" GST_SEGMENT_FORMAT,
        &self->segment);

    gst_event_set_seqnum (segment_event, self->segment_seqnum);
    gst_pad_push_event (self->srcpad, segment_event);
    self->need_segment = FALSE;
  }

  if (need_tags) {
    /* push tags */
    if (self->subtitle_codec != NULL) {
      GstTagList *tags;

      tags = gst_tag_list_new (GST_TAG_SUBTITLE_CODEC, self->subtitle_codec,
          NULL);
      gst_pad_push_event (self->srcpad, gst_event_new_tag (tags));
    }
  }

  return GST_FLOW_OK;
}

static GstFlowReturn
handle_buffer (GstSubParse * self, GstBuffer * buf)
{
  ParserState *state = &self->state;
  GstFlowReturn ret = GST_FLOW_OK;
  gchar *line, *subtitle;
  GList *pending_cues = NULL;
  GList *iter;

  GST_DEBUG_OBJECT (self,
      "Handling buffer: buffer: %p, pts %" GST_TIME_FORMAT ", dts %"
      GST_TIME_FORMAT ", dur %" GST_TIME_FORMAT ", size %" G_GSIZE_FORMAT
      ", offset %" G_GINT64_FORMAT
      ", offset_end %s, flags 0x%x, parser_type=%s", buf,
      GST_TIME_ARGS (GST_BUFFER_PTS (buf)),
      GST_TIME_ARGS (GST_BUFFER_DTS (buf)),
      GST_TIME_ARGS (GST_BUFFER_DURATION (buf)), gst_buffer_get_size (buf),
      GST_BUFFER_OFFSET (buf),
      GST_BUFFER_OFFSET_END_IS_VALID (buf) ? g_strdup_printf ("%"
          G_GINT64_FORMAT, GST_BUFFER_OFFSET_END (buf)) : "none",
      GST_BUFFER_FLAGS (buf),
      gst_sub_parse_get_format_description (self->parser_type));

  if (self->first_buffer) {
    GstMapInfo map;
    gst_buffer_map (buf, &map, GST_MAP_READ);
    self->detected_encoding =
        gst_sub_parse_detect_encoding ((gchar *) map.data, map.size);
    gst_buffer_unmap (buf, &map);
    self->first_buffer = FALSE;
    self->state.fps_n = self->fps_n;
    self->state.fps_d = self->fps_d;
    GST_DEBUG_OBJECT (self, "First buffer processed, detected encoding: %s",
        GST_STR_NULL (self->detected_encoding));
  }

  feed_textbuf (self, buf);
  ret = check_initial_events (self);
  if (ret != GST_FLOW_OK) {
    GST_WARNING_OBJECT (self, "Failed to send initial events: %s",
        gst_flow_get_name (ret));
    return ret;
  }

  /* Process lines from text buffer */
  while (!self->flushing && (line = get_next_line (self))) {
    guint offset = 0;

    /* Set segment on our parser state machine */
    self->state.segment = &self->segment;
    /* Now parse the line, out of segment lines will just return NULL */
    GST_LOG_OBJECT (self, "State %d. Parsing line '%s'", self->state.state,
        line + offset);

    /* Parse the line */
    subtitle = self->parse_line (&self->state, line + offset);
    g_free (line);

    if (subtitle && self->parser_type != GST_SUB_PARSE_FORMAT_VTT) {
      /* Handle subtitle for non-WebVTT formats */
      guint subtitle_len;
      gchar *final_subtitle;

      GST_DEBUG_OBJECT (self,
          "Got subtitle: '%s', state->cue_id: '%s', region_id: '%s'", subtitle,
          GST_STR_NULL (self->state.cue_id),
          GST_STR_NULL (self->state.region_id));

      /* Strip Pango markup if required */
      if (self->strip_pango_markup) {
        GError *error = NULL;
        gchar *stripped = strip_pango_markup (subtitle, &error);
        if (stripped) {
          g_free (subtitle);
          subtitle = stripped;
        } else {
          GST_WARNING_OBJECT (self, "Failed to strip Pango markup: %s",
              error->message);
          g_clear_error (&error);
        }
      }
      /* in some cases (e.g. tmplayer) we can only determine the duration
       * of a text chunk from the timestamp of the next text chunk; in those
       * cases, we probably want to limit the duration to something
       * reasonable, so we don't end up showing some text for e.g. 40 seconds
       * just because nothing else is being said during that time */

      /* Create final subtitle text */
      final_subtitle = g_strdup (subtitle);
      GST_DEBUG_OBJECT (self, "Final subtitle text: '%s'", final_subtitle);

      /* Create output buffer */
      subtitle_len = strlen (final_subtitle);
      GstBuffer *out_buf =
          gst_buffer_new_allocate (NULL, subtitle_len + 1, NULL);
      if (!out_buf) {
        GST_ERROR_OBJECT (self, "Failed to allocate buffer for subtitle");
        g_free (subtitle);
        g_free (final_subtitle);
        return GST_FLOW_ERROR;
      }
      gst_buffer_fill (out_buf, 0, final_subtitle, subtitle_len + 1);
      gst_buffer_set_size (out_buf, subtitle_len);

      /* Set buffer timestamps */
      GST_BUFFER_TIMESTAMP (out_buf) = self->state.start_time;
      GST_BUFFER_DURATION (out_buf) = self->state.duration;

      /* Clamp duration if max_duration is set */
      if (self->state.max_duration > 0
          && GST_BUFFER_DURATION_IS_VALID (out_buf)) {
        if (GST_BUFFER_DURATION (out_buf) > self->state.max_duration) {
          GST_BUFFER_DURATION (out_buf) = self->state.max_duration;
          GST_DEBUG_OBJECT (self, "Clamped duration to %" GST_TIME_FORMAT,
              GST_TIME_ARGS (self->state.max_duration));
        }
      }

      /* Update segment position */
      self->segment.position = self->state.start_time;

      /* Log final output */
      GST_DEBUG_OBJECT (self, "Sending text '%s', %" GST_TIME_FORMAT " + %"
          GST_TIME_FORMAT, final_subtitle,
          GST_TIME_ARGS (self->state.start_time),
          GST_TIME_ARGS (self->state.duration));

      /* Push buffer to src pad */
      ret = gst_pad_push (self->srcpad, out_buf);
      if (ret != GST_FLOW_OK) {
        GST_DEBUG_OBJECT (self, "Push failed: %s", gst_flow_get_name (ret));
        g_free (subtitle);
        g_free (final_subtitle);
        return ret;
      }

      /* Update start_time for next buffer */
      if (self->state.duration != GST_CLOCK_TIME_NONE) {
        self->state.start_time += self->state.duration;
      }

      g_free (subtitle);
      g_free (final_subtitle);
    } else if (self->parser_type == GST_SUB_PARSE_FORMAT_VTT) {
      /* Collect WebVTT cues for deferred processing */
      pending_cues =
          g_list_concat (pending_cues, g_list_copy (self->state.active_cues));
    }
  }

  /* Process WebVTT cues after parsing all lines in the buffer */
  if (self->parser_type == GST_SUB_PARSE_FORMAT_VTT && state->active_cues) {
    GST_DEBUG_OBJECT (self, "Processing %d WebVTT cues",
        g_list_length (state->active_cues));

    /* Log active cues for debugging */
    for (iter = state->active_cues; iter; iter = g_list_next (iter)) {
      GstSubParseVTTCue *cue = (GstSubParseVTTCue *) iter->data;
      GST_DEBUG_OBJECT (self,
          "Active cue: id=%s, start=%" GST_TIME_FORMAT ", end=%" GST_TIME_FORMAT
          ", text='%s', counter=%u", GST_STR_NULL (cue->cue_id),
          GST_TIME_ARGS (cue->start_time), GST_TIME_ARGS (cue->end_time),
          GST_STR_NULL (cue->text), cue->counter);
    }
    process_webvtt_cues (self, state);
  }
  g_list_free (pending_cues);
  return ret;
}


static GstFlowReturn
gst_sub_parse_chain (GstPad * sinkpad, GstObject * parent, GstBuffer * buf)
{
  GstFlowReturn ret;
  GstSubParse *self;

  self = GST_SUBPARSE (parent);

  ret = handle_buffer (self, buf);

  return ret;
}

static gboolean
gst_sub_parse_sink_event (GstPad * pad, GstObject * parent, GstEvent * event)
{
  GstSubParse *self = GST_SUBPARSE (parent);
  gboolean ret = FALSE;

  GST_LOG_OBJECT (self, "%s event", GST_EVENT_TYPE_NAME (event));

  switch (GST_EVENT_TYPE (event)) {
    case GST_EVENT_STREAM_GROUP_DONE:
    case GST_EVENT_EOS:
    {
      /* Force parsing of remaining text and process cues */
      if (self->parser_type == GST_SUB_PARSE_FORMAT_SUBRIP ||
          self->parser_type == GST_SUB_PARSE_FORMAT_TMPLAYER ||
          self->parser_type == GST_SUB_PARSE_FORMAT_MPL2 ||
          self->parser_type == GST_SUB_PARSE_FORMAT_QTTEXT ||
          self->parser_type == GST_SUB_PARSE_FORMAT_VTT) {
        gchar term_chars[] = { '\n', '\n', '\0' };
        GstBuffer *buf = gst_buffer_new_and_alloc (2 + 1);

        GST_DEBUG_OBJECT (self, "EOS: force pushing of any remaining text");

        gst_buffer_fill (buf, 0, term_chars, 3);
        gst_buffer_set_size (buf, 2);

        GST_BUFFER_OFFSET (buf) = self->offset;
        ret = gst_sub_parse_chain (pad, parent, buf);
        if (ret != GST_FLOW_OK) {
          GST_WARNING_OBJECT (self, "Failed to chain terminator buffer: %s",
              gst_flow_get_name (ret));
        }

        /* Process any remaining WebVTT cues to handle overlaps */
        if (self->parser_type == GST_SUB_PARSE_FORMAT_VTT
            && self->state.active_cues) {
          GST_DEBUG_OBJECT (self,
              "EOS: Processing %d remaining WebVTT cues",
              g_list_length (self->state.active_cues));
          process_webvtt_cues (self, &self->state);
          if (self->parser_type == GST_SUB_PARSE_FORMAT_VTT
              && self->last_buffer) {
            GstBuffer *dup = gst_buffer_copy (self->last_buffer);
            if (dup) {
              GST_DEBUG_OBJECT (self, "Duplicating final buffer at EOS");
              ret = gst_pad_push (self->srcpad, dup);
              if (ret != GST_FLOW_OK) {
                GST_WARNING_OBJECT (self,
                    "Failed to push duplicate final buffer: %s",
                    gst_flow_get_name (ret));
              }
            } else {
              GST_WARNING_OBJECT (self,
                  "Failed to copy last buffer for duplication");
            }
          }
          /* Clean up active cues to prevent accumulation */
          g_list_free_full (self->state.active_cues,
              (GDestroyNotify) free_webvtt_cue);
          self->state.active_cues = NULL;
        }
      }
      ret = gst_pad_event_default (pad, parent, event);
      break;
    }
    case GST_EVENT_SEGMENT:
    {
      const GstSegment *s;
      gst_event_parse_segment (event, &s);
      if (s->format == GST_FORMAT_TIME) {
        gst_event_copy_segment (event, &self->segment);
        GST_DEBUG_OBJECT (self, "New segment: start=%" GST_TIME_FORMAT
            ", stop=%" GST_TIME_FORMAT ", position=%" GST_TIME_FORMAT,
            GST_TIME_ARGS (self->segment.start),
            GST_TIME_ARGS (self->segment.stop),
            GST_TIME_ARGS (self->segment.position));
        /* Process any active cues to handle segment change */
        if (self->parser_type == GST_SUB_PARSE_FORMAT_VTT
            && self->state.active_cues) {
          GST_DEBUG_OBJECT (self, "Processing %d active cues on SEGMENT event",
              g_list_length (self->state.active_cues));
          process_webvtt_cues (self, &self->state);
        }
      }
      self->segment_seqnum = gst_event_get_seqnum (event);

      /* if not time format, we'll either start with a 0 timestamp anyway or
       * it's following a seek in which case we'll have saved the requested
       * seek segment and don't want to overwrite it (remember that on a seek
       * we always just seek back to the start in BYTES format and just throw
       * away all text that's before the requested position; if the subtitles
       * come from an upstream demuxer, it won't be able to handle our BYTES
       * seek request and instead send us a newsegment from the seek request
       * it received via its video pads instead, so all is fine then too) */
      ret = TRUE;
      gst_event_unref (event);
      /* in either case, let's not simply discard this event;
       * trigger sending of the saved requested seek segment
       * or the one taken here from upstream */
      self->need_segment = TRUE;
      break;
    }
    case GST_EVENT_GAP:
    {
      ret = check_initial_events (self);
      if (ret == GST_FLOW_OK) {
        ret = gst_pad_event_default (pad, parent, event);
      } else {
        gst_event_unref (event);
      }
      break;
    }
    case GST_EVENT_FLUSH_START:
      GST_DEBUG_OBJECT (self, "Received FLUSH_START event");
      self->flushing = TRUE;
      ret = gst_pad_event_default (pad, parent, event);
      break;
    case GST_EVENT_FLUSH_STOP:
      GST_DEBUG_OBJECT (self,
          "Received FLUSH_STOP event, pushing %u queued buffers",
          g_queue_get_length (self->buffer_queue));
      self->flushing = FALSE;
      /* Push queued buffers in FIFO order */
      while (!g_queue_is_empty (self->buffer_queue)) {
        GstBuffer *buf = (GstBuffer *) g_queue_pop_head (self->buffer_queue);
        if (buf) {
          GST_DEBUG_OBJECT (self, "Pushing queued buffer at %" GST_TIME_FORMAT
              " with duration %" GST_TIME_FORMAT ", refcount: %d",
              GST_TIME_ARGS (GST_BUFFER_TIMESTAMP (buf)),
              GST_TIME_ARGS (GST_BUFFER_DURATION (buf)),
              GST_MINI_OBJECT_REFCOUNT_VALUE (buf));
          GstFlowReturn push_ret = gst_pad_push (self->srcpad, buf);
          if (push_ret != GST_FLOW_OK) {
            GST_WARNING_OBJECT (self, "Failed to push queued buffer at %"
                GST_TIME_FORMAT ": %s, re-queuing, refcount: %d",
                GST_TIME_ARGS (GST_BUFFER_TIMESTAMP (buf)),
                gst_flow_get_name (push_ret),
                GST_MINI_OBJECT_REFCOUNT_VALUE (buf));
            g_queue_push_tail (self->buffer_queue, gst_buffer_ref (buf));
            gst_buffer_unref (buf);
            break;
          }
        }
      }
      GST_DEBUG_OBJECT (self, "Queue emptied, %u buffers remain",
          g_queue_get_length (self->buffer_queue));
      ret = gst_pad_event_default (pad, parent, event);
      break;
    default:
      ret = gst_pad_event_default (pad, parent, event);
      break;
  }

  return ret;
}


static GstStateChangeReturn
gst_sub_parse_change_state (GstElement * element, GstStateChange transition)
{
  GstStateChangeReturn ret = GST_STATE_CHANGE_SUCCESS;
  GstSubParse *self = GST_SUBPARSE (element);

  switch (transition) {
    case GST_STATE_CHANGE_READY_TO_PAUSED:
      /* format detection will init the parser state */
      self->offset = 0;
      self->parser_type = GST_SUB_PARSE_FORMAT_UNKNOWN;
      self->strip_pango_markup = FALSE;
      self->valid_utf8 = TRUE;
      self->first_buffer = TRUE;
      g_free (self->detected_encoding);
      self->detected_encoding = NULL;
      g_string_truncate (self->textbuf, 0);
      gst_adapter_clear (self->adapter);
      break;
    default:
      break;
  }

  ret = GST_ELEMENT_CLASS (parent_class)->change_state (element, transition);
  if (ret == GST_STATE_CHANGE_FAILURE)
    return ret;

  switch (transition) {
    case GST_STATE_CHANGE_PAUSED_TO_READY:
      parser_state_dispose (self, &self->state);
      self->parser_type = GST_SUB_PARSE_FORMAT_UNKNOWN;
      break;
    default:
      break;
  }

  return ret;
}


static void
gst_sub_parse_finalize (GObject * object)
{
  GstSubParse *subparse = GST_SUBPARSE (object);
  g_queue_free_full (subparse->buffer_queue, (GDestroyNotify) gst_buffer_unref);
  gst_buffer_replace (&subparse->last_buffer, NULL);
#ifdef HAVE_LIBCSS
  gst_cssparse_free (subparse->css_parse);
#endif
  /* Existing finalize code */
  G_OBJECT_CLASS (gst_sub_parse_parent_class)->finalize (object);
}
