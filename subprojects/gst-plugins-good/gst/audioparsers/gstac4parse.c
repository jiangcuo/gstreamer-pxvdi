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

/**
 * SECTION:element-ac4parse
 * @title: ac4parse
 * @short_description: AC4 parser
 * @see_also: #GstAmrParse, #GstAACParse
 *
 * This is an AC4 parser.
 *
 * ## Example launch line
 * |[
 * gst-launch-1.0 filesrc location=abc.ac4 ! ac4parse ! *dec* ! audioresample ! audioconvert ! autoaudiosink
 * ]|
 *
*/

#ifdef HAVE_CONFIG_H
#include "config.h"
#endif

#include "gstaudioparserselements.h"
#include "gstac4parse.h"
#include <gst/base/base.h>

GST_DEBUG_CATEGORY_STATIC (ac4_parse_debug);
#define GST_CAT_DEFAULT ac4_parse_debug

#define MIN_AC4_FRAME_SIZE 8

#define READ_BITSTREAM_UINT8(bits, val, nbits) G_STMT_START { \
    if (!gst_bit_reader_get_bits_uint8 (&bits, &val, nbits)) { \
      GST_WARNING_OBJECT (parse, "Failed to read " G_STRINGIFY (val)); \
      goto error; \
    } \
  } G_STMT_END

#define READ_BITSTREAM_UINT16(bits, val, nbits) G_STMT_START { \
  if (!gst_bit_reader_get_bits_uint16 (&bits, &val, nbits)) { \
    GST_WARNING_OBJECT (parse, "Failed to read " G_STRINGIFY (val)); \
    goto error; \
  } \
} G_STMT_END

#define SKIP_BITSTREAM_BITS(bits, nbits) G_STMT_START { \
    if (!gst_bit_reader_skip (&bits, nbits)) { \
      GST_WARNING_OBJECT (parse, "Failed to skip %d bits", nbits); \
      goto error; \
    } \
  } G_STMT_END


static GstStaticPadTemplate sink_template = GST_STATIC_PAD_TEMPLATE ("sink",
    GST_PAD_SINK,
    GST_PAD_ALWAYS,
    GST_STATIC_CAPS ("audio/x-ac4"));

static GstStaticPadTemplate src_template = GST_STATIC_PAD_TEMPLATE ("src",
    GST_PAD_SRC,
    GST_PAD_ALWAYS,
    GST_STATIC_CAPS ("audio/x-ac4, framed = (boolean) true, "
        " channels = (int) [ 1, 16 ], rate = (int) { 44100, 48000 }, "
        " framerate = (fraction) [ 0/1, MAX ], "
        " bitstream_version = (int) { 1, 2 }, "
        " alignment = (string) {iec61937, frame}; "));

static void gst_ac4_parse_finalize (GObject * object);

static gboolean gst_ac4_parse_start (GstBaseParse * parse);
static gboolean gst_ac4_parse_stop (GstBaseParse * parse);
static GstFlowReturn gst_ac4_parse_handle_frame (GstBaseParse * parse,
    GstBaseParseFrame * frame, gint * skipsize);
static GstFlowReturn gst_ac4_parse_pre_push_frame (GstBaseParse * parse,
    GstBaseParseFrame * frame);
static GstCaps *gst_ac4_parse_get_sink_caps (GstBaseParse * parse,
    GstCaps * filter);

#define gst_ac4_parse_parent_class parent_class
G_DEFINE_TYPE (GstAc4Parse, gst_ac4_parse, GST_TYPE_BASE_PARSE);
GST_ELEMENT_REGISTER_DEFINE (ac4parse, "ac4parse",
    GST_RANK_PRIMARY + 1, GST_TYPE_AC4_PARSE);

static void
gst_ac4_parse_class_init (GstAc4ParseClass * klass)
{
  GObjectClass *object_class = G_OBJECT_CLASS (klass);
  GstElementClass *element_class = GST_ELEMENT_CLASS (klass);
  GstBaseParseClass *parse_class = GST_BASE_PARSE_CLASS (klass);

  GST_DEBUG_CATEGORY_INIT (ac4_parse_debug, "ac4parse", 0,
      "AC4 audio stream parser");

  object_class->finalize = gst_ac4_parse_finalize;

  gst_element_class_add_static_pad_template (element_class, &sink_template);
  gst_element_class_add_static_pad_template (element_class, &src_template);

  gst_element_class_set_static_metadata (element_class,
      "AC4 audio stream parser", "Codec/Parser/Converter/Audio",
      "AC4 parser", "Pablo García Sancho <pgarcia@fluendo.com>");

  parse_class->start = GST_DEBUG_FUNCPTR (gst_ac4_parse_start);
  parse_class->stop = GST_DEBUG_FUNCPTR (gst_ac4_parse_stop);
  parse_class->handle_frame = GST_DEBUG_FUNCPTR (gst_ac4_parse_handle_frame);
  parse_class->pre_push_frame =
      GST_DEBUG_FUNCPTR (gst_ac4_parse_pre_push_frame);
  parse_class->get_sink_caps = GST_DEBUG_FUNCPTR (gst_ac4_parse_get_sink_caps);
}

static void
gst_ac4_parse_finalize (GObject * object)
{
  G_OBJECT_CLASS (parent_class)->finalize (object);
}

static void
gst_ac4_parse_reset (GstAc4Parse * ac4parse)
{
  ac4parse->sample_rate = -1;
  ac4parse->frame_rate_numerator = -1;
  ac4parse->frame_rate_denominator = -1;
  ac4parse->sequence_counter_prev = -1;
  ac4parse->bitstream_version = -1;
  g_atomic_int_set (&ac4parse->alignment, GST_AC4_PARSE_ALIGN_NONE);
}

static void
gst_ac4_parse_init (GstAc4Parse * ac4parse)
{
  gst_base_parse_set_min_frame_size (GST_BASE_PARSE (ac4parse),
      MIN_AC4_FRAME_SIZE);
  gst_ac4_parse_reset (ac4parse);
  GST_PAD_SET_ACCEPT_INTERSECT (GST_BASE_PARSE_SINK_PAD (ac4parse));
  GST_PAD_SET_ACCEPT_TEMPLATE (GST_BASE_PARSE_SINK_PAD (ac4parse));
}

static gboolean
gst_ac4_parse_start (GstBaseParse * parse)
{
  GstAc4Parse *ac4parse = GST_AC4_PARSE (parse);

  GST_DEBUG_OBJECT (parse, "Starting AC4 parser");

  gst_ac4_parse_reset (ac4parse);

  return TRUE;
}

static gboolean
gst_ac4_parse_stop (GstBaseParse * parse)
{
  GST_DEBUG_OBJECT (parse, "Stopping AC4 parser");

  return TRUE;
}

static guint
gst_ac4_parse_variable_bits (GstAc4Parse * parse, GstBitReader * reader,
    guint8 n_bits)
{
  guint32 value = 0;
  guint8 b_read_more = 0;

  do {
    guint32 read_value = 0;

    /* Read n_bits into read_value */
    g_assert (n_bits <= 16);
    if (n_bits <= 8) {
      guint8 read_val_8 = 0;
      READ_BITSTREAM_UINT8 (*reader, read_val_8, n_bits);
      read_value = read_val_8;
    } else {
      guint16 read_val_16 = 0;
      READ_BITSTREAM_UINT16 (*reader, read_val_16, n_bits);
      read_value = read_val_16;
    }

    value += read_value;

    /* Read b_read_more flag */
    READ_BITSTREAM_UINT8 (*reader, b_read_more, 1);

    if (b_read_more) {
      value <<= n_bits;
      value += (1 << n_bits);
    }
  } while (b_read_more);

  return value;

error:
  return n_bits;
}

static gint
gst_ac4_parse_find_syncword (GstAc4Parse * parse, GstMapInfo * map,
    gboolean * has_crc)
{
  GstByteReader reader;
  gint offset_no_crc, offset_with_crc;

  gst_byte_reader_init (&reader, map->data, map->size);

  /* Search for AC-4 syncword without CRC: 0xAC40 */
  offset_no_crc = gst_byte_reader_masked_scan_uint32 (&reader, 0xFFFF0000,
      0xAC400000, 0, map->size);

  /* Search for AC-4 syncword with CRC: 0xAC41 */
  offset_with_crc = gst_byte_reader_masked_scan_uint32 (&reader, 0xFFFF0000,
      0xAC410000, 0, map->size);

  if (offset_no_crc < 0 && offset_with_crc < 0) {
    GST_LOG_OBJECT (parse, "No AC-4 syncword found");
    return -1;
  }

  /* Return the earliest syncword found */
  if (offset_no_crc >= 0 && (offset_with_crc < 0
          || offset_no_crc <= offset_with_crc)) {
    GST_LOG_OBJECT (parse, "AC-4 syncword (no CRC) found at offset %d",
        offset_no_crc);
    return offset_no_crc;
  } else {
    GST_LOG_OBJECT (parse, "AC-4 syncword (with CRC) found at offset %d",
        offset_with_crc);
    *has_crc = TRUE;
    return offset_with_crc;
  }
}

static void
gst_ac4_parse_get_framesize (GstAc4Parse * parse, GstMapInfo * map,
    gboolean has_crc, gint * framesize, gboolean * extended_frame_size)
{
  /* Based on ETSI TS 103 190-1 - Annex G.3 and G.4. */

  guint16 framesize_parser;
  guint32 frame_size;
  guint32 total_frame_size;
  guint header_size;

  framesize_parser = (map->data[2] << 8) | map->data[3];

  if (framesize_parser != 0xFFFF) {     /* frame_size is 16 bits */
    frame_size = framesize_parser;
    header_size = 4;            /* sync_word (2) + frame_size (2) */
    *extended_frame_size = FALSE;
  } else {                      /* frame_size is 24 bits (additional 3 bytes) */
    frame_size = (map->data[4] << 16) | (map->data[5] << 8) | map->data[6];
    header_size = 7;            /* sync_word (2) + frame_size marker (2) + frame_size (3) */
    *extended_frame_size = TRUE;
  }

  /* Total frame size = header + raw_ac4_frame + optional crc_word. frame_size includes
     raw_ac4_frame only, not the header or CRC */
  total_frame_size = header_size + frame_size + (has_crc ? 2 : 0);

  *framesize = total_frame_size;
}

static void
gst_ac4_parse_set_alignment (GstAc4Parse * ac4parse)
{
  GstCaps *caps;
  GstStructure *st;
  const gchar *str = NULL;
  int i;

  caps = gst_pad_get_allowed_caps (GST_BASE_PARSE_SRC_PAD (ac4parse));

  if (!caps)
    goto done;

  for (i = 0; i < gst_caps_get_size (caps); i++) {
    st = gst_caps_get_structure (caps, i);

    if (!g_str_equal (gst_structure_get_name (st), "audio/x-ac4"))
      continue;

    if ((str = gst_structure_get_string (st, "alignment"))) {
      if (g_str_equal (str, "iec61937")) {
        g_atomic_int_set (&ac4parse->alignment, GST_AC4_PARSE_ALIGN_IEC61937);
        GST_DEBUG_OBJECT (ac4parse,
            "Downstream element picked iec61937 alignment");
      } else if (g_str_equal (str, "frame")) {
        g_atomic_int_set (&ac4parse->alignment, GST_AC4_PARSE_ALIGN_FRAME);
        GST_DEBUG_OBJECT (ac4parse,
            "Downstream element picked frame alignment");
      } else {
        g_atomic_int_set (&ac4parse->alignment, GST_AC4_PARSE_ALIGN_FRAME);
        GST_WARNING_OBJECT (ac4parse,
            "Unknown alignment picked by downstream element: %s", str);
      }
      break;
    }
  }

  if (caps)
    gst_caps_unref (caps);

done:
  /* default */
  if (ac4parse->alignment == GST_AC4_PARSE_ALIGN_NONE) {
    g_atomic_int_set (&ac4parse->alignment, GST_AC4_PARSE_ALIGN_FRAME);
    GST_DEBUG_OBJECT (ac4parse,
        "Downstream element picked syncframe alignment");
  }
}

static gboolean
gst_ac4_parse_toc (GstAc4Parse * parse, GstMapInfo * map,
    gboolean extended_frame_size, GstAc4FrameInfo * frame_info)
{
  GstBitReader reader;
  guint8 fs_index = 0;
  guint8 frame_rate_index = 0;
  guint8 bitstream_version_val = 0;
  guint8 b_wait_frames = 0;
  guint16 sequence_counter = 0;
  gint sequence_counter_prev = parse->sequence_counter_prev;
  gboolean is_source_change = FALSE;
  static const guint fs_rates[2] = { 44100, 48000 };

  /* Table 83: frame_rate_index for 48 kHz, 96 kHz, and 192 kHz (numerator/denominator) */
  static const struct
  {
    guint numerator;
    guint denominator;
  } frame_rate_table_48khz[16] = {
    {24000, 1001},              /* 0: 23.976 fps */
    {24, 1},                    /* 1: 24 fps */
    {25, 1},                    /* 2: 25 fps */
    {30000, 1001},              /* 3: 29.97 fps */
    {30, 1},                    /* 4: 30 fps */
    {48000, 1001},              /* 5: 47.952 fps */
    {48, 1},                    /* 6: 48 fps */
    {50, 1},                    /* 7: 50 fps */
    {60000, 1001},              /* 8: 59.94 fps */
    {60, 1},                    /* 9: 60 fps */
    {100, 1},                   /* 10: 100 fps */
    {120000, 1001},             /* 11: 119.88 fps */
    {120, 1},                   /* 12: 120 fps */
    {375, 16},                  /* 13: 23.4375 fps (48000/2048) */
    {0, 1},                     /* 14: reserved */
    {0, 1}                      /* 15: reserved */
  };

  /* Table 84: frame_rate_index for 44.1 kHz (numerator/denominator) */
  static const struct
  {
    guint numerator;
    guint denominator;
  } frame_rate_table_44_1khz[16] = {
    {0, 1},                     /* 0: reserved */
    {0, 1},                     /* 1: reserved */
    {0, 1},                     /* 2: reserved */
    {0, 1},                     /* 3: reserved */
    {0, 1},                     /* 4: reserved */
    {0, 1},                     /* 5: reserved */
    {0, 1},                     /* 6: reserved */
    {0, 1},                     /* 7: reserved */
    {0, 1},                     /* 8: reserved */
    {0, 1},                     /* 9: reserved */
    {0, 1},                     /* 10: reserved */
    {0, 1},                     /* 11: reserved */
    {0, 1},                     /* 12: reserved */
    {11025, 512},               /* 13: 44100/2048 fps */
    {0, 1},                     /* 14: reserved */
    {0, 1}                      /* 15: reserved */
  };

  gst_bit_reader_init (&reader, map->data, map->size);

  if (!extended_frame_size)     /* syncword (16) + frame_size (16) */
    gst_bit_reader_skip_unchecked (&reader, 32);
  else                          /* syncword (16) + frame_size_indicator (16) + frame_size (24) */
    gst_bit_reader_skip_unchecked (&reader, 56);

  READ_BITSTREAM_UINT8 (reader, bitstream_version_val, 2);      /* bitstream_version */

  if (bitstream_version_val == 3) {
    bitstream_version_val += gst_ac4_parse_variable_bits (parse, &reader, 2);
  }

  if (frame_info)
    frame_info->bitstream_version = bitstream_version_val;

  READ_BITSTREAM_UINT16 (reader, sequence_counter, 10); /* sequence_counter */

  /* Detect source changes according to ETSI TS 103 190-1, section 4.3.3.2.2 */
  if (sequence_counter_prev >= 0) {
    gboolean counter_increase =
        (sequence_counter == (sequence_counter_prev + 1));
    gboolean counter_wrap = (sequence_counter == 1)
        && (sequence_counter_prev == 1020);
    gboolean splice_detected = (sequence_counter != 0)
        && (sequence_counter_prev == 0);

    if (!counter_increase && !counter_wrap && !splice_detected) {
      is_source_change = TRUE;
      GST_INFO_OBJECT (parse,
          "Source change detected: sequence_counter=%u, prev=%d",
          sequence_counter, sequence_counter_prev);
    }
  }

  /* Store current counter for next frame */
  parse->sequence_counter_prev = sequence_counter;

  if (frame_info)
    frame_info->source_change = is_source_change;

  READ_BITSTREAM_UINT8 (reader, b_wait_frames, 1);      /* b_wait_frames */

  if (b_wait_frames) {
    guint8 wait_frames = 0;
    READ_BITSTREAM_UINT8 (reader, wait_frames, 3);      /* wait_frames */
    if (wait_frames > 0)
      SKIP_BITSTREAM_BITS (reader, 2);  /* reserved */
  }

  READ_BITSTREAM_UINT8 (reader, fs_index, 1);   /* fs_index */
  READ_BITSTREAM_UINT8 (reader, frame_rate_index, 4);   /* frame_rate_index */

  /* The TOC continues, but we stop here for now as we have what we need */

  if (frame_info) {
    frame_info->rate = fs_rates[fs_index];
    /* AC-4 allows higher fs (96 kHz, 192 kHz), but this is uncommon, substream-specific and requires heavier parsing of the TOC,
       (b_sf_multiplier, sf_multiplier). We're going to ignore those cases for now and just use the Base sampling frequency.
     */

    if (fs_index == 0) {
      frame_info->framerate_numerator =
          frame_rate_table_44_1khz[frame_rate_index].numerator;
      frame_info->framerate_denominator =
          frame_rate_table_44_1khz[frame_rate_index].denominator;
    } else {
      frame_info->framerate_numerator =
          frame_rate_table_48khz[frame_rate_index].numerator;
      frame_info->framerate_denominator =
          frame_rate_table_48khz[frame_rate_index].denominator;
    }

    GST_LOG_OBJECT (parse, "Parsed sample rate: %d", frame_info->rate);
    GST_LOG_OBJECT (parse, "Parsed frame rate: %d/%d (%f FPS)",
        frame_info->framerate_numerator, frame_info->framerate_denominator,
        (gdouble) frame_info->framerate_numerator /
        frame_info->framerate_denominator);
  }

  return TRUE;

error:
  return FALSE;
}


static gboolean
gst_ac4_parse_raw_frame (GstAc4Parse * parse, GstMapInfo * map,
    gboolean extended_frame_size, GstAc4FrameInfo * frame_info)
{
  if (!gst_ac4_parse_toc (parse, map, extended_frame_size, frame_info))
    return FALSE;

  return TRUE;
}

static GstFlowReturn
gst_ac4_parse_handle_frame (GstBaseParse * parse,
    GstBaseParseFrame * frame, gint * skipsize)
{
  GstAc4Parse *ac4parse = GST_AC4_PARSE (parse);
  GstBuffer *buf = frame->buffer;
  GstMapInfo map;
  gint offset, framesize = -1;
  gboolean extended_frame_size, has_crc = FALSE;
  GstAc4FrameInfo frame_info = { 0, 0, 1, 0, FALSE };

  gst_buffer_map (buf, &map, GST_MAP_READ);

  if (G_UNLIKELY (map.size < MIN_AC4_FRAME_SIZE)) {
    *skipsize = 1;
    goto cleanup;
  }

  offset = gst_ac4_parse_find_syncword (ac4parse, &map, &has_crc);

  if (offset < 0) {             /* No syncword found */
    /* The AC-4 syncword is 4 bytes long. If we don't find it in the current
     * buffer, we can skip most of it. However, we must keep the last 3 bytes
     * just in case they are the beginning of a syncword that completes in
     * the next buffer. */
    *skipsize = map.size - 3;
    GST_LOG_OBJECT (parse, "AC-4 syncword not found");
    goto cleanup;
  } else if (offset > 0) {      /* Syncword found, but not at offset 0 -> skip bytes before parsing again */
    *skipsize = offset;
    goto cleanup;
  }

  gst_ac4_parse_get_framesize (ac4parse, &map, has_crc, &framesize,
      &extended_frame_size);
  if (framesize <= 0) {
    GST_ERROR_OBJECT (parse, "Couldn't get AC-4 frame size properly");
    goto cleanup;
  }
  GST_LOG_OBJECT (parse,
      "Incoming buffer size is %ld, and the AC-4 frame size is: %d", map.size,
      framesize);

  if (framesize > map.size)
    goto cleanup;               /* Baseparse needs to accumulate more data */

  if (!gst_ac4_parse_raw_frame (ac4parse, &map, extended_frame_size,
          &frame_info)) {
    GST_ERROR_OBJECT (parse, "Failed to parse AC-4 frame header");
    goto cleanup;
  }

  /* No accumulation needed for alignment=iec61937
     From IEC 61937-14: "The AC-4 burst-payload shall always contain a single AC-4 frame".
     Downstream element handles its wrapping.
   */
  if (G_UNLIKELY (g_atomic_int_get (&ac4parse->alignment) ==
          GST_AC4_PARSE_ALIGN_NONE))
    gst_ac4_parse_set_alignment (ac4parse);

  /* Sync validation - verify next frame has valid syncword when resyncing */
  if (GST_BASE_PARSE_LOST_SYNC (parse) && !GST_BASE_PARSE_DRAINING (parse)) {
    GstByteReader reader;
    guint16 word = 0;

    GST_DEBUG_OBJECT (ac4parse, "Resyncing; checking for next frame syncword");

    gst_byte_reader_init (&reader, map.data, map.size);

    if (!gst_byte_reader_skip (&reader, framesize) ||
        !gst_byte_reader_get_uint16_be (&reader, &word)) {
      GST_WARNING_OBJECT (ac4parse, "Not enough data to check next syncword");
      gst_base_parse_set_min_frame_size (parse, framesize + MIN_AC4_FRAME_SIZE);
      *skipsize = 0;
      goto cleanup;
    } else {
      if (word != 0xAC40 && word != 0xAC41) {
        GST_DEBUG_OBJECT (ac4parse, "0x%04x not valid AC-4 syncword", word);
        *skipsize = offset + 2;
        goto cleanup;
      } else {
        gst_base_parse_set_min_frame_size (parse, framesize);
      }
    }
  }

  /* Set caps on first frame, when sample rate or frame rate changes, or on source change */
  if (G_UNLIKELY ((ac4parse->sample_rate != (gint) frame_info.rate)) ||
      (ac4parse->frame_rate_numerator != (gint) frame_info.framerate_numerator)
      || (ac4parse->frame_rate_denominator !=
          (gint) frame_info.framerate_denominator)
      || (ac4parse->bitstream_version != (gint) frame_info.bitstream_version)
      || frame_info.source_change) {
    GstCaps *caps;
    const gchar *alignment_str;
    gint alignment = g_atomic_int_get (&ac4parse->alignment);

    if (alignment == GST_AC4_PARSE_ALIGN_IEC61937) {
      alignment_str = "iec61937";
    } else {
      alignment_str = "frame";
    }

    caps = gst_caps_new_simple ("audio/x-ac4",
        "framed", G_TYPE_BOOLEAN, TRUE,
        "alignment", G_TYPE_STRING, alignment_str,
        "rate", G_TYPE_INT, frame_info.rate,
        "framerate", GST_TYPE_FRACTION, frame_info.framerate_numerator,
        frame_info.framerate_denominator, "bitstream_version", G_TYPE_INT,
        frame_info.bitstream_version, NULL);

    gst_pad_set_caps (GST_BASE_PARSE_SRC_PAD (parse), caps);
    gst_caps_unref (caps);

    ac4parse->sample_rate = frame_info.rate;
    ac4parse->frame_rate_numerator = frame_info.framerate_numerator;
    ac4parse->frame_rate_denominator = frame_info.framerate_denominator;
    ac4parse->bitstream_version = frame_info.bitstream_version;
  }

  gst_buffer_unmap (buf, &map);
  return gst_base_parse_finish_frame (parse, frame, framesize);

cleanup:
  gst_buffer_unmap (buf, &map);
  return GST_FLOW_OK;
}

static GstFlowReturn
gst_ac4_parse_pre_push_frame (GstBaseParse * parse, GstBaseParseFrame * frame)
{
  return GST_FLOW_OK;
}

static void
remove_fields (GstCaps * caps)
{
  guint i, n;

  n = gst_caps_get_size (caps);
  for (i = 0; i < n; i++) {
    GstStructure *s = gst_caps_get_structure (caps, i);

    gst_structure_remove_field (s, "framed");
    gst_structure_remove_field (s, "alignment");
  }
}

static GstCaps *
gst_ac4_parse_get_sink_caps (GstBaseParse * parse, GstCaps * filter)
{
  GstCaps *peer_caps, *template_caps;
  GstCaps *negotiated_caps;

  template_caps =
      gst_pad_get_pad_template_caps (GST_BASE_PARSE_SINK_PAD (parse));

  /* Query downstream (SRC!) peer pads. peer_pads will be non-null if there's
     a possible intersection between the filter and the src pad */
  if (filter) {
    GstCaps *fcopy = gst_caps_copy (filter);
    remove_fields (fcopy);
    peer_caps = gst_pad_peer_query_caps (GST_BASE_PARSE_SRC_PAD (parse), fcopy);
    gst_caps_unref (fcopy);
  } else
    peer_caps = gst_pad_peer_query_caps (GST_BASE_PARSE_SRC_PAD (parse), NULL);


  /* If we have non-null peer caps, the negotiated caps will be the intersection
     between them and the template caps. If can't negotiate, the caps will just be
     the template ones */
  if (peer_caps) {
    peer_caps = gst_caps_make_writable (peer_caps);
    remove_fields (peer_caps);

    negotiated_caps =
        gst_caps_intersect_full (peer_caps, template_caps,
        GST_CAPS_INTERSECT_FIRST);
    gst_caps_unref (peer_caps);
    gst_caps_unref (template_caps);
  } else {
    negotiated_caps = template_caps;
  }

  /* Finally, apply filter  to the negotiated caps. If there's no possible
     negotiation, the caps will be empty and the negotiation will fail */
  if (filter) {
    GstCaps *intersection;

    intersection =
        gst_caps_intersect_full (filter, negotiated_caps,
        GST_CAPS_INTERSECT_FIRST);
    gst_caps_unref (negotiated_caps);
    negotiated_caps = intersection;
  }

  return negotiated_caps;
}
