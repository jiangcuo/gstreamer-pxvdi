/* GStreamer
 * Copyright (C) 2026 Fluendo S.A.
 *   Author: Diego Nieto <dnieto@fluendo.com>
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

#include "gsth274parser.h"
#include <gst/base/gstbytereader.h>

GstH274ParserResult
gst_h274_parser_parse_registered_user_data (GstH274RegisteredUserData * rud,
    NalReader * nr, guint payload_size)
{
  guint8 *data = NULL;

  rud->data = NULL;
  rud->size = 0;

  if (payload_size < 2) {
    GST_WARNING ("Too small payload size %d", payload_size);
    return GST_H274_PARSER_BROKEN_DATA;
  }

  READ_UINT8 (nr, rud->country_code, 8);
  --payload_size;

  if (rud->country_code == 0xFF) {
    READ_UINT8 (nr, rud->country_code_extension, 8);
    --payload_size;
  } else {
    rud->country_code_extension = 0;
  }

  if (payload_size < 1) {
    GST_WARNING ("No more remaining payload data to store");
    return GST_H274_PARSER_BROKEN_DATA;
  }

  data = g_malloc (payload_size);
  for (guint i = 0; i < payload_size; ++i) {
    READ_UINT8 (nr, data[i], 8);
  }

  GST_MEMDUMP ("SEI user data", data, payload_size);

  rud->data = data;
  rud->size = payload_size;
  return GST_H274_PARSER_OK;

error:
  {
    GST_WARNING ("error parsing \"Registered User Data\"");
    g_free (data);
    return GST_H274_PARSER_ERROR;
  }
}

gboolean
gst_h274_write_sei_registered_user_data (NalWriter * nw,
    GstH274RegisteredUserData * rud)
{
  WRITE_UINT8 (nw, rud->country_code, 8);
  if (rud->country_code == 0xff)
    WRITE_UINT8 (nw, rud->country_code_extension, 8);

  WRITE_BYTES (nw, rud->data, rud->size);

  return TRUE;

error:
  return FALSE;
}

GstH274ParserResult
gst_h274_parser_parse_user_data_unregistered (GstH274UserDataUnregistered * udu,
    NalReader * nr, guint payload_size)
{
  const guint uuid_iso_iec_11578_size = 16;
  guint8 *data = NULL;
  guint i;

  if (payload_size < uuid_iso_iec_11578_size) {
    GST_WARNING ("Too small payload size %d", payload_size);
    return GST_H274_PARSER_BROKEN_DATA;
  }

  for (i = 0; i < uuid_iso_iec_11578_size; ++i) {
    READ_UINT8 (nr, udu->uuid[i], 8);
  }
  payload_size -= uuid_iso_iec_11578_size;

  udu->size = payload_size;

  data = g_malloc (payload_size);
  for (i = 0; i < payload_size; ++i) {
    READ_UINT8 (nr, data[i], 8);
  }

  udu->data = data;

  return GST_H274_PARSER_OK;

error:
  {
    GST_WARNING ("error parsing \"User Data Unregistered\"");
    g_free (data);
    return GST_H274_PARSER_ERROR;
  }
}

gboolean
gst_h274_write_sei_user_data_unregistered (NalWriter * nw,
    GstH274UserDataUnregistered * udu)
{
  const guint uuid_iso_iec_11578_size = 16;
  WRITE_BYTES (nw, udu->uuid, uuid_iso_iec_11578_size);
  WRITE_BYTES (nw, udu->data, udu->size);

  return TRUE;

error:
  return FALSE;
}
