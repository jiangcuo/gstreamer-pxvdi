# Generic Raw Video Format

This document describes GStreamer generic raw format. This format is intended to
support any video format described in ISO/IEC 23001-17 and MXF ST 384
specifications. Raw video formats different from generic are reserved for
formats used by existing sensors, or formats for which we have optimized
packing/unpacking functions.

# Context

GStreamer currently supports 150+ video formats enumerated in GstVideoFormat.
ISO/IEC 23001-17 (ISOBMFF uncompressed video) and MXF ST 384 define generic
parametric descriptions that support numerous format combinations through
parameters such as bit depth, component ordering, subsampling patterns,
alignment requirements, and endianness variations. Adding individual enum
entries for each combination would:

- Impact negotiation performance (caps matching iterates all formats)
- Bloat the GstVideoFormat enum indefinitely
- Not scale for future generic specifications

This design introduces GST_VIDEO_FORMAT_GENERIC with parametric extensions
to support these specifications without enum proliferation.

# Design Overview

## Video Format Intrinsic

GStreamer describes video format intrinsics using GstVideoFormatInfo. This
structure is already very general and can describe all RGB, YUV, and grayscale
formats. Additionally this structure can be easily extended as it's not part of
the API. All video formats supported in GStreamer are represented by a video
format symbolized by an entry in the enum GstVideoFormat and each entry has a
fully defined GstVideoFormatInfo value inside GStreamer internal data. More
specifically each enum has a corresponding value inside 'formats' which is a
static variable defined inside video-format.c. Extension of GstVideoFormatInfo
is not an issue as it's not a public structure, but addition of new format entry
has a performance cost on negotiation time. For this reason new format entries
need to be limited to truly intrinsic variants of video format.

## Video Format Extrinsic

GStreamer video description also includes extrinsic parameters. In GStreamer
video extrinsic parameters are represented by GstVideoInfo. Examples of video
extrinsic parameters are width, height, framerate, which are parameters
that will change even for a given GstVideoFormatInfo value. Extrinsic video
parameters are decided at runtime and therefore it's the application or
negotiation that will decide the specific value of GstVideoInfo.

## Complete Video Format

GstVideoInfo in addition to defining all extrinsic video parameters also has
a reference to a GstVideoFormat and therefore contains a complete description of
the video.

# Generic Format Representation

## Handling Large Number of Video Formats

ISO/IEC 23001-17 specification describes uncompressed video based on ISO base
media file format standard. This specification and other specifications like
MXF ST384 have generic semantic to describe uncompressed video and image
formats. Adding a new entry for each possible combination would lead to slower
negotiation and therefore is not a suitable solution for GStreamer to support
generic formats described in these specifications.

## Generic Intrinsic Video Format And Dynamic Extrinsic Video Format

We can support all new generic raw video formats using only one new entry in
GstVideoFormat: GST_VIDEO_FORMAT_GENERIC. By allowing heap allocated extensions
to GstVideoInfo, this structure can be extended to support any generic video
format.

**Storage:**
- One pointer from GstVideoInfo._gst_reserved[] stores a GstStructure
- The GstStructure uses namespace keys: "isobmff:uncv", "mxf:st384", etc.
- Each key's value is a GBoxed type specific to that specification

The extension container (GstStructure) is used to allow multiple concurrent
extensions without namespace conflicts.

```
+--------------------------------+           +--------------------------+
| formats: GstVideoFormatInfo    |           | inst: GstVideoInfo       |
+================================+           +==========================+
| ...                            |           | interlace_mode           |
+--------------------------------+           +--------------------------+
| v for GST_VIDEO_FORMAT_GENERIC *<----------* finfo                    |
+--------------------------------+           +--------------------------+
                                             |                          |
+--------------------------------+    /------* extensions: *GstStructure|
|inst: GstStructure              *<--/       +--------------------------+
+================================+
|"isobmff:uncv" : GBoxed         *--\        +--------------------------+
+--------------------------------+   \------>* inst: GstIsobmffUncv     |
                                             | (GBoxed type)            |
                                             +==========================+
                                             | profile                  |
                                             +--------------------------+
                                             | version                  |
                                             +--------------------------+
                                             | components_definition    |
                                             +--------------------------+
                                             | sampling_type            |
                                             +--------------------------+
                                             | ...                      |
                                             +--------------------------+
```

Using these composite structures we can easily extend to support ST384 or other
generic raw video descriptions. We will have specific structures (as GBoxed types)
referenced by the GstStructure with specification-specific keys.

## Generic Format Caps

Example for "isobmff-uncv":

```
video/x-raw, format=GENERIC,
             generic-spec=(string)"isobmff-uncv",
             profile=(int)0,
             version=(int)1,
             components=<(uint)c_0_index, (uint)c_0_depth, (uint)c_0_format,
                         (uint)c_0_align_size, ..., (uint)c_N_align_size>,
             sampling-type=(uint)X,
             interleave-type=(uint)Y,
             block-size=(uint)Z,
             components-little-endian=(boolean)true,
             pixel-size=(uint)P,
             row-align-size=(uint)R,
             num-tile-cols=(uint)C,
             num-tile-rows=(uint)T
```

# API Changes

## New APIs

**gst_video_info_clear()**
```c
void gst_video_info_clear (GstVideoInfo *info);
```
Clears a GstVideoInfo structure. Only has an effect when finfo->format ==
GST_VIDEO_FORMAT_GENERIC, in which case it unrefs the extensions GstStructure.
Should be called on stack-allocated GstVideoInfo to clean up internal resources.
It will have no effect, other then producing a warning in logs, on if format
is different from GST_VIDEO_FORMAT_GENERIC.


**gst_video_info_from_caps_extended()**
```c
gboolean gst_video_info_from_caps_extended (GstVideoInfo *info,
                                            const GstCaps *caps);
```
Parse caps and extract generic raw format details and set base and extended
extrinsic video parameters. It will allocate required extension structures.
It will also set the reference `finfo` to the entry corresponding to
GST_VIDEO_FORMAT_GENERIC. If the generic format corresponds to a non-generic
format, it uses the non-generic format instead and does not use extensions
(for optimization).

**gst_video_info_to_caps_extended()**
```c
GstCaps *gst_video_info_to_caps_extended (const GstVideoInfo *info,
                                          const gchar *target_spec);
```
Generate caps representation. When format is GENERIC, checks if the generic
format corresponds to a non-generic format and uses the non-generic caps
representation if possible. If `target_spec` is non-NULL, generates caps with
the specified generic-spec field (e.g., "isobmff-uncv") if the format can be
represented in that specification.

**Generic pack/unpack functions**
```c
void gst_video_format_generic_pack (const GstVideoFormatInfo *info,
                                    GstVideoPackFlags flags,
                                    const gpointer src, gint sstride,
                                    gpointer data, gint stride,
                                    GstVideoChromaSite chroma_site,
                                    gint y, gint width,
                                    gpointer ext_params);

void gst_video_format_generic_unpack (const GstVideoFormatInfo *info,
                                      GstVideoPackFlags flags,
                                      gpointer dest, gint dstride,
                                      const gpointer data, gint stride,
                                      GstVideoChromaSite chroma_site,
                                      gint y, gint width,
                                      gpointer ext_params);
```
Convert between generic format and a canonical unpacked format usable by
elements that don't support GENERIC formats. The `ext_params` contains the
specification-specific parameters needed for packing/unpacking.

## Modified Existing And New APIs

**gst_video_info_copy()**
Extended to ref the extensions GstStructure for generic formats
(when finfo->format == GST_VIDEO_FORMAT_GENERIC). It will have not effect, other
then producing a warning, if used when finfo->format !=
GST_VIDEO_FORMAT_GENERIC.

**gst_video_info_free()**
Extended to call gst_video_info_clear() before freeing the GstVideoInfo.
For non-generic formats, it will have no effect.

**gst_video_info_from_caps()**
Returns FALSE when encountering format=GENERIC in caps. Code must use
gst_video_info_from_caps_extended() to support generic formats.

**gst_video_info_init()**
Produces a warning in logs if the GstVideoInfo being initialized has
finfo->format == GST_VIDEO_FORMAT_GENERIC. Generic formats must be
initialized through gst_video_info_from_caps_extended().

**gst_video_info_to_caps()**
When format is GENERIC, checks if the generic format corresponds to a
non-generic format and uses the non-generic caps representation if possible.
Otherwise produces caps with format=GENERIC and generic-spec field.

# Negotiation

## Element Support Levels

Elements can support GENERIC formats at three levels:

1. **Transparent:** Pass-through without understanding (queue, identity, videorate)
2. **Inspection:** Can parse extensions but not process (typefind, debuggers)
3. **Processing:** Full support for specific generic specifications (videoconvert using pack/unack), isomp4mux

## Capability Advertisement

Elements advertising GENERIC support should include specific generic-spec
values in their caps templates to indicate which specifications they support:

```c
static GstStaticPadTemplate sink_template =
  GST_STATIC_PAD_TEMPLATE ("sink",
    GST_PAD_SINK,
    GST_PAD_ALWAYS,
    GST_STATIC_CAPS (
      "video/x-raw, format=I420; "
      "video/x-raw, format=GENERIC, generic-spec=isobmff-uncv"
    )
  );
```

# Backwards Compatibility

## Element Compatibility via Conversion

Elements unaware of GENERIC formats will not include format=GENERIC in their
caps templates, causing negotiation to naturally exclude these paths. For
pipelines requiring both generic and non-generic elements, videoconvert acts
as a bridge:

- videoconvert uses generic pack/unpack functions to convert GENERIC formats
  to canonical unpacked formats (I420, RGBA, etc.)
- Most existing elements support these canonical unpacked formats

## GstVideoInfo Handling

Existing code using gst_video_info_from_caps() are not supporting GENERIC format.
Code must use gst_video_info_from_caps_extended() to support generic formats.

Call gst_video_info_clear() to unref extensions and free GstVideoInfo.

## ABI Stability

The extensions replace GstVideoInfo._gst_reserved[]. No more padding will be
avaiable but GstStructure in this location will allow more extension for heap
allocated GstVideoInfo. This maintains ABI compatibility.

# Floating Point And Complex Numbers

## Floating Point Formats

New flag: GST_VIDEO_FORMAT_FLAG_FLOAT

For formats where components are floating point values, the generic format
extensions must specify:

- **Precision:** half (16-bit), single (32-bit), or double (64-bit) precision
- **Format:** IEEE 754 or custom encoding
- **Value range:** Normalized [{0.0, 1.0}, {-1.0, 1.0}, ...], extended range

Example extensions for float formats:
```
"float:params", GstStructure:
  - precision: (string) "single"
  - encoding: (string) "ieee754"
  - range-min: (double) 0.0
  - range-max: (double) 1.0
```

## Complex Number Formats

New flag: GST_VIDEO_FORMAT_FLAG_COMPLEX

For formats representing complex numbers (e.g., for scientific imaging, radar
data, frequency domain representations):

- **Component layout:** Interleaved (RIRI...) or planar (RRR...III...)
- **Representation:** Rectangular (real/imaginary) or polar (magnitude/phase)
- **Precision:** Per-component bit depth
- **Value ranges:** Separate ranges for each component

Example extensions for complex formats:
```
"complex:params", GstStructure:
  - layout: (string) "interleaved"
  - representation: (string) "rectangular"
  - component-type: (string) "float"
  - real-range-min: (double) -1.0
  - real-range-max: (double) 1.0
  - imag-range-min: (double) -1.0
  - imag-range-max: (double) 1.0
```

These flags may be combined with other format flags and require appropriate
pack/unpack implementations for conversion to canonical formats.

