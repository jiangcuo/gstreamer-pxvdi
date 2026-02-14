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

/*!*****************************************************************************
 *  \file   niquadra.h
 *
 *  \brief  Header of NetInt gstreamer element's common function.
 ******************************************************************************/

#ifndef _NIQUADRA_H
#define _NIQUADRA_H

#include <string.h>

#include <gst/gst.h>
#include <gst/video/video.h>

extern gboolean gst_niquadrahwdownload_register (GstPlugin *plugin);

extern gboolean gst_niquadrahwupload_register (GstPlugin *plugin);

extern gboolean gst_niquadrascale_register (GstPlugin *plugin);

extern gboolean gst_niquadrainterleave_register (GstPlugin *plugin);

#endif //_NIQUADRA_H
