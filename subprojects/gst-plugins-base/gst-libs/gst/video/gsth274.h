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

#ifndef __GST_VIDEO_H274_H__
#define __GST_VIDEO_H274_H__

#include <gst/gst.h>

typedef struct _GstH274RegisteredUserData       GstH274RegisteredUserData;
typedef struct _GstH274UserDataUnregistered     GstH274UserDataUnregistered;

/**
 * GstH274RegisteredUserData:
 *
 * The User data registered by Rec. ITU-T T.35 SEI message.
 *
 * @country_code: an itu_t_t35_country_code.
 * @country_code_extension: an itu_t_t35_country_code_extension_byte.
 *   Should be ignored when @country_code is not 0xff
 * @size: the size of @data in bytes
 * @data: the data of itu_t_t35_payload_byte
 *   excluding @country_code and @country_code_extension
 *
 * Since: 1.30
 */
struct _GstH274RegisteredUserData
{
  guint8 country_code;
  guint8 country_code_extension;
  guint size;
  const guint8 *data;
};

/**
 * GstH274UserDataUnregistered:
 * @uuid: an uuid_iso_iec_11578.
 * @data: the data of user_data_payload_byte
 * @size: the size of @data in bytes
 *
 * The User data unregistered SEI message syntax.
 *
 * Since: 1.30
 */
struct _GstH274UserDataUnregistered
{
  guint8 uuid[16];
  const guint8 *data;
  guint size;
};

#endif /* __GST_VIDEO_H274_H__ */
