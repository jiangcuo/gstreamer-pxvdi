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

#ifdef HAVE_CONFIG_H
#include "config.h"
#endif

#include "gsth274.h"

GType
gst_h274_registered_user_data_get_type (void)
{
  static GType gst_h274_registered_user_data_type = 0;

  if (g_once_init_enter (&gst_h274_registered_user_data_type)) {
    GType type = g_boxed_type_register_static ("GstH274RegisteredUserData",
        (GBoxedCopyFunc) gst_h274_user_data_registered_copy,
        (GBoxedFreeFunc) gst_h274_user_data_registered_free);
    g_once_init_leave (&gst_h274_registered_user_data_type, type);
  }
  return gst_h274_registered_user_data_type;
}

GType
gst_h274_user_data_unregistered_get_type (void)
{
  static GType gst_h274_user_data_unregistered_type = 0;

  if (g_once_init_enter (&gst_h274_user_data_unregistered_type)) {
    GType type = g_boxed_type_register_static ("GstH274UserDataUnregistered",
        (GBoxedCopyFunc) gst_h274_user_data_unregistered_copy,
        (GBoxedFreeFunc) gst_h274_user_data_unregistered_free);
    g_once_init_leave (&gst_h274_user_data_unregistered_type, type);
  }
  return gst_h274_user_data_unregistered_type;
}

void
gst_h274_user_data_registered_copy (GstH274RegisteredUserData * dst_rud,
    const GstH274RegisteredUserData * src_rud)
{
  g_return_if_fail (dst_rud != NULL);
  g_return_if_fail (src_rud != NULL);

  dst_rud->country_code = src_rud->country_code;
  dst_rud->country_code_extension = src_rud->country_code_extension;
  dst_rud->size = src_rud->size;

  if (src_rud->size) {
    dst_rud->data = g_memdup2 (src_rud->data, src_rud->size);
  } else {
    dst_rud->data = NULL;
  }
}

void
gst_h274_user_data_unregistered_copy (GstH274UserDataUnregistered * dst_udu,
    const GstH274UserDataUnregistered * src_udu)
{
  g_return_if_fail (dst_udu != NULL);
  g_return_if_fail (src_udu != NULL);

  memcpy (dst_udu->uuid, src_udu->uuid, 16);
  dst_udu->size = src_udu->size;

  if (src_udu->size) {
    dst_udu->data = g_memdup2 (src_udu->data, src_udu->size);
  } else {
    dst_udu->data = NULL;
  }
}

void
gst_h274_user_data_registered_free (GstH274RegisteredUserData * rud)
{
  g_free ((gpointer) rud->data);
  rud->data = NULL;
  rud->size = 0;
}

void
gst_h274_user_data_unregistered_free (GstH274UserDataUnregistered * udu)
{
  g_free ((gpointer) udu->data);
  udu->data = NULL;
  udu->size = 0;
}
