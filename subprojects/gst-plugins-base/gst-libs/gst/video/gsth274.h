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

#pragma once

#include <gst/gst.h>
#include <gst/video/gstvideoutils.h>

typedef struct _GstH274RegisteredUserData       GstH274RegisteredUserData;
typedef struct _GstH274UserDataUnregistered     GstH274UserDataUnregistered;

/**
 * GstH274RegisteredUserData:
 * @country_code: an itu_t_t35_country_code.
 * @country_code_extension: an itu_t_t35_country_code_extension_byte.
 *   Should be ignored when @country_code is not 0xff
 * @size: the size of @data in bytes
 * @data: the data of itu_t_t35_payload_byte
 *   excluding @country_code and @country_code_extension
 *
 * The User data registered by Rec. ITU-T T.35 SEI message.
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

/**
 * GST_TYPE_H274_REGISTERED_USER_DATA:
 *
 * The GType for #GstH274RegisteredUserData.
 *
 * Since: 1.30
 */
#define GST_TYPE_H274_REGISTERED_USER_DATA (gst_h274_registered_user_data_get_type())
GST_VIDEO_API
GType gst_h274_registered_user_data_get_type (void);

/**
 * GST_TYPE_H274_USER_DATA_UNREGISTERED:
 *
 * The GType for #GstH274UserDataUnregistered.
 *
 * Since: 1.30
 */
#define GST_TYPE_H274_USER_DATA_UNREGISTERED (gst_h274_user_data_unregistered_get_type())
GST_VIDEO_API
GType gst_h274_user_data_unregistered_get_type (void);

/**
 * gst_h274_user_data_registered_copy:
 * @dst_rud: (out): Destination User Data Registered structure
 * @src_rud: (in): Source User Data Registered structure
 * 
 * Copy User Data Registered structure
 * 
 * Since: 1.30
 */
GST_VIDEO_API
void gst_h274_user_data_registered_copy (GstH274RegisteredUserData *dst_rud,
    const GstH274RegisteredUserData * src_rud);

/**
 * gst_h274_user_data_unregistered_copy:
 * @dst_udu: (out): Destination User Data Unregistered structure
 * @src_udu: (in): Source User Data Unregistered structure
 * 
 * Copy User Data Unregistered structure
 * 
 * Since: 1.30
 */
GST_VIDEO_API
void gst_h274_user_data_unregistered_copy (GstH274UserDataUnregistered *dst_udu,
    const GstH274UserDataUnregistered * src_udu);


/**
 * gst_h274_user_data_registered_free:
 * @rud: #GstH274RegisteredUserData structure holding registered user data to free
 * 
 * Free resources allocated for registered user data SEI message
 * 
 * Since: 1.30
 */
GST_VIDEO_API
void gst_h274_user_data_registered_free (GstH274RegisteredUserData * rud);

/**
 * gst_h274_user_data_unregistered_free:
 * @udu: #GstH274UserDataUnregistered structure holding unregistered user data to free
 * 
 * Free resources allocated for user data unregistered SEI message
 * 
 * Since: 1.30
 */
GST_VIDEO_API
void gst_h274_user_data_unregistered_free (GstH274UserDataUnregistered * udu);
