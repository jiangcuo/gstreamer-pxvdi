# Generic Raw Video Format

This document describes GStreamer generic raw format. This format is intended to
support any video format described in ISO/IEC 23001-17 and MXF ST 377-1
(Annex F/G) specifications. Raw video formats different from generic
are reserved for formats used by existing sensors, or formats for which we
have optimized packing/unpacking functions.

ST 377-1 Annex F defines the Generic Picture Essence Descriptor, CDCIDescriptor
and RGBADescriptor used to describe uncompressed video formats in MXF.

# Context

GStreamer currently supports 150+ video formats enumerated in GstVideoFormat.
ISO/IEC 23001-17 (ISOBMFF uncompressed video) and MXF ST 377-1 (Annex F/G)
define generic parametric descriptions that support numerous format combinations
through parameters such as bit depth, component ordering, subsampling patterns,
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
formats. This structure can be easily extended as it's not part of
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
MXF ST 377-1 (Annex F/G) have generic semantics to describe uncompressed video
and image formats. Adding a new entry for each possible combination would lead
to slower negotiation and therefore is not a suitable solution for GStreamer to
support generic formats described in these specifications.

## Unified Parametric Representation

Both ISO 23001-17 and MXF ST 377-1 describe uncompressed video through
parametric component definitions. Rather than maintaining separate internal
representations for each specification, we define a single unified parametric
structure that covers both and is extensible for future specifications.

The parameter spaces of both specifications overlap substantially:

| Parameter Domain    | ISO 23001-17 (uncv)               | MXF ST 377-1 (CDCI/RGBA)              |
|---------------------|-----------------------------------|----------------------------------------|
| Components          | Per-component: index, depth,      | ComponentDepth (shared),               |
|                     | format, alignment                 | PixelLayout (RGBA only)                |
| Subsampling         | sampling_type enum                | HorizontalSubsampling +               |
|                     |                                   | VerticalSubsampling                    |
| Color siting        | Derived from sampling             | ColorSiting enum                       |
| Endianness          | components_little_endian          | ReversedByteOrder                      |
| Alignment/padding   | pixel_size, row_align_size,       | PaddingBits,                           |
|                     | component align_size              | ImageAlignmentOffset                   |
| Tiling              | num_tile_cols, num_tile_rows      | Not in picture descriptor              |
| Signal levels       | Not applicable                    | BlackRefLevel, WhiteRefLevel,          |
|                     |                                   | ColorRange                             |

The core pixel layout parameters of MXF CDCIDescriptor and RGBADescriptor can
be expressed using the ISO 23001-17 component model. MXF-specific signal-level
parameters (BlackRefLevel, WhiteRefLevel, ColorRange) are not pixel format
intrinsics; they are closer to colorimetry metadata that GStreamer handles
separately in GstVideoColorimetry.

The unified internal structure captures the superset of parameters:
- Profile (ISO 23001-17: four-character code identifying a predefined format,
  "gene" for generic; Pre-defined profile are not applicable for MXF which uses its own descriptor types) but "gene" (profile=0) will be used to describe MXF formats
- Version (ISO 23001-17: UncompressedFrameConfigBox version)
- Component definition: array of component_type values, each optionally extended
  by a component_type_uri for user-defined types (>= 0x8000). When profile
  is a predefined code (e.g., "rgb3", "i420", "v210"), the component definition is implicit
  and fully determined by the profile (see ISO 23001-17 section 5.3).
- Per-component array: (component_index, bit_depth, component_format, align_size).
  These reference entries in the component definition by index.
- Sampling type / subsampling ratios
- Color siting
- Interleave type
- Endianness
- Pixel size, row alignment
- Tiling (optional)

Caps still carry an origin identifier (`generic-spec`) for container-level
signaling (e.g., "isobmff-uncv" vs "mxf-377-1") so that muxers and demuxers
know which specification context the format originates from.

## Generic Intrinsic Video Format And Dynamic Extrinsic Video Format

We can support all new generic raw video formats using only one new entry in
GstVideoFormat: GST_VIDEO_FORMAT_GENERIC. By allowing heap allocated extensions
to GstVideoInfo, this structure can be extended to support any generic video
format.

## GstVideoInfo Extension Point

GstVideoInfo contains a union at the end that overlays a struct of three enum
fields (multiview_mode, multiview_flags, field_order) with a
`gpointer _gst_reserved[GST_PADDING]` array where GST_PADDING is 4. Since the
three enum fields occupy the first three pointer-sized slots of the union, only
the last slot (`_gst_reserved[3]`) remains available. We use this last slot to
store a pointer to a GstStructure that serves as a general-purpose extension
point for GstVideoInfo.

While the current foreseen use case is supporting GENERIC format parameters, this
extension mechanism is not tied exclusively to the GENERIC format. Future
non-GENERIC extensions can reuse the same GstStructure with different namespaced
keys.

**Storage:**
- `_gst_reserved[3]` (the last available slot in the union) stores a GstStructure
- The GstStructure uses namespace keys to avoid conflicts between extensions
- For GENERIC formats: "generic:params" holds a GstGenericVideoParams GBoxed
- Container-specific metadata uses separate keys (e.g., "mxf:signal-levels")
- Future non-GENERIC extensions can add keys without conflicting

The extension GstStructure is reference-counted. Multiple GstVideoInfo
instances may share the same GstStructure through refcounting when the
extensions are not modified. Since format parameters
do not change after negotiation, shared references are the common case.

```
+--------------------------------+            +--------------------------+
| formats: GstVideoFormatInfo    |            | inst: GstVideoInfo       |
+================================+            +==========================+
| ...                            |            | interlace_mode           |
+--------------------------------+            +--------------------------+
| v for GST_VIDEO_FORMAT_GENERIC *<-----------* finfo                    |
+--------------------------------+            +--------------------------+
                                              |                          |
+--------------------------------+     /------* extensions: *GstStructure|
|inst: GstStructure              *<---/       +--------------------------+
+================================+
|                                |
|"generic:params": GBoxed        *---------->+------------------------------+
+--------------------------------+           | inst: GstGenericVideoParams  |
|"mxf:signal-levels": GBoxed    *---\         | (GBoxed type, unified)       |
+--------------------------------+  |        +==============================+
                                    |        | profile                      |
                                    |        +------------------------------+
+------------------------------+    |        | version                      |
| inst: GstMxfSignalLevels     |<---/        +------------------------------+
| (GBoxed type)                |             | component_definition[]       |
+==============================+             +------------------------------+
| black_ref_level              |             | components[]                 |
+------------------------------+             +------------------------------+
| white_ref_level              |             | sampling_type                |
+------------------------------+             +------------------------------+
| color_range                  |             | interleave_type              |
+------------------------------+             +------------------------------+
                                             | color_siting                 |
                                             +------------------------------+
                                             | components_little_endian     |
                                             +------------------------------+
                                             | pixel_size                   |
                                             +------------------------------+
                                             | row_align_size               |
                                             +------------------------------+
                                             | num_tile_cols, num_tile_rows |
                                             +------------------------------+
```

## Generic Format Caps Specification

Caps for GENERIC format use media type "video/x-raw" with format=GENERIC.
The following tables define all supported caps fields.

### Required Fields

| Field                  | Type           | Description                                        |
|------------------------|----------------|----------------------------------------------------|
| format                 | string         | Must be "GENERIC"                                  |
| generic-spec           | string         | Specification identifier (see below)               |
| width                  | int            | Picture width in pixels                            |
| height                 | int            | Picture height in pixels                           |
| profile                | string         | Predefined format profile (see below)              |

### Required Fields When Profile Is 0

When profile is "gene" (fully generic), the following fields are required:

| Field                  | Type           | Description                                        |
|------------------------|----------------|----------------------------------------------------|
| component-definition   | GstValueArray  | Component type definitions (see below)             |
| components             | GstValueArray  | Per-component layout parameters (see below)        |
| sampling-type          | uint           | Subsampling pattern (0=none, 1=4:2:2, 2=4:2:0, 3=4:1:1) |

When profile is not "gene", these fields are omitted since they are fully
determined by the profile (see ISO 23001-17 section 5.3, Table 5).

Note: In caps, profile is represented as a string (four-character code or
"gene"). Internally in GstGenericVideoParams, profile is stored as a uint32
(0 for "gene", four-character codes encoded as uint32 e.g., 'rgb3' =
0x72676233). The conversion is handled by gst_video_info_from_caps_extended()
and gst_video_info_to_caps_extended().

**generic-spec values:**
- `"isobmff-uncv"` - ISO/IEC 23001-17 uncompressed video
- `"mxf-377-1"` - MXF ST 377-1 Annex F/G descriptors
- Additional values may be defined for future specifications

**profile:**

For `generic-spec=isobmff-uncv`, this corresponds to the profile field of
the ISO 23001-17 UncompressedFrameConfigBox. The string "gene" indicates a
fully generic format where the component-definition field is required.
Other values are four-character codes (e.g., "rgb3", "i420", "v210")
identifying predefined formats where the component-definition is implicit
and determined by the profile (see ISO 23001-17 section 5.3, Table 5). For
predefined profiles only the profile field will appear in the negotiation.
For `generic-spec=mxf-377-1` the profile is always "gene" since MXF does
not use the ISO 23001-17 profile mechanism.

**component-definition array:**

Defines the types of components present (corresponds to ISO 23001-17
ComponentDefinitionBox 'cmpd', see section 5.1). This is a GstValueArray
containing one uint value per component type. For N component types the array
contains N entries:

| Index | Type | Description                                                   |
|-------|------|---------------------------------------------------------------|
| i     | uint | Component type (see Table 1 in ISO 23001-17: 0=monochrome, 1=Y, 2=Cb/U, 3=Cr/V, 4=R, 5=G, 6=B, 7=A, 8=depth, 9=disparity, 10=palette, 11=filter array, 12=padded; 0x8000-0xFFFF=user-defined) |

Note: In ISO 23001-17, user-defined component types (>= 0x8000) carry an
associated `component_type_uri` string. For simplicity, component_type_uri
is omitted from this representation.

When profile is not "gene", this field may be omitted (the definition is
implicit from the profile). When profile is "gene", this field is required.

**components array:**

The components field is a GstValueArray containing groups of 4 uint values
per component in the frame configuration. For N components the array contains
4*N entries. The component_index references an entry in the
component-definition array:

| Offset (per component) | Type | Description                                  |
|------------------------|------|----------------------------------------------|
| 0                      | uint | Component index into component-definition   |
| 1                      | uint | Component bit depth                          |
| 2                      | uint | Component format (0=unsigned int, 1=float IEEE 754, 2=complex float) |
| 3                      | uint | Component alignment size in bytes (0=packed)  |

### Optional Fields

| Field                      | Type    | Default           | Description                       |
|----------------------------|---------|-------------------|-----------------------------------|
| version                    | uint    | 0                 | UncompressedFrameConfigBox version (ISO 23001-17) |
| interleave-type            | uint    | 0 (component)     | Component interleaving mode (see Table 4 in ISO 23001-17: 0=component, 1=pixel, 2=mixed, 3=row, 4=tile-component, 5=multi-Y pixel) |
| block-size                 | uint    | 0                 | Block alignment in bytes          |
| components-little-endian   | boolean | false             | Multi-byte component endianness   |
| pixel-size                 | uint    | 0 (derived)       | Total pixel size in bytes         |
| row-align-size             | uint    | 0                 | Row alignment in bytes            |
| num-tile-cols              | uint    | 1                 | Tile columns                      |
| num-tile-rows              | uint    | 1                 | Tile rows                         |
| color-siting               | uint    | 0 (cosited)       | Chroma sample siting              |

### Examples

**Predefined profile 'rgb3' - 8-bit RGB pixel-interleaved (from Table 5):**

From ISO 23001-17 Table 5: `{'rgb3', [{4,7},{5,7},{6,7}], 0, 1}`, i.e.
components R, G, B each 8-bit (bit_depth_minus_one=7), no subsampling
(sampling_type=0), pixel interleaved (interleave_type=1). All parameters
are implicit from the profile.

```
video/x-raw, format=GENERIC,
             generic-spec=(string)"isobmff-uncv",
             profile=(string)rgb3
```

**Profile 0 (fully generic) - 10-bit YCbCr 4:4:4 planar:**

Based on ISO 23001-17 section 5.2.4 component model. Component types Y=1,
Cb=2, Cr=3 each at 10-bit depth, no subsampling (sampling_type=0), component
interleaved i.e. planar (interleave_type=0). This combination has no
predefined profile, so profile="gene" and component-definition is required.

```
video/x-raw, format=GENERIC,
             generic-spec=(string)"isobmff-uncv",
             profile=(string)gene,
             component-definition=<(uint)1, (uint)2, (uint)3>,
             components=<(uint)0, (uint)10, (uint)0, (uint)0,
                         (uint)1, (uint)10, (uint)0, (uint)0,
                         (uint)2, (uint)10, (uint)0, (uint)0>,
             sampling-type=(uint)0,
             interleave-type=(uint)0
```

# API Changes

## New APIs

**gst_video_info_get_extensions()**
```c
const GstStructure * gst_video_info_get_extensions (const GstVideoInfo *info);
```
Returns the extensions GstStructure from a GstVideoInfo, or NULL if no
extensions are present. The returned structure is owned by the GstVideoInfo
and must not be freed by the caller. This accessor keeps the internal storage
mechanism opaque, allowing future changes without API breaks.

**gst_video_info_get_generic_params()**
```c
const GstGenericVideoParams *
gst_video_info_get_generic_params (const GstVideoInfo *info);
```
Convenience accessor that returns the unified GENERIC format parameters from
a GstVideoInfo, or NULL if the format is not GENERIC or the extensions are not
present. Equivalent to looking up "generic:params" in the extensions
GstStructure and extracting the GBoxed value.

**gst_video_info_clear()**
```c
void gst_video_info_clear (GstVideoInfo *info);
```
Clears a GstVideoInfo structure, releasing any associated resources. When
extensions are present, unrefs the extensions GstStructure. Should be called
on stack-allocated GstVideoInfo to clean up internal resources. Safe to call
on GstVideoInfo without extensions.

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
gboolean gst_video_format_generic_pack (const GstVideoFormatInfo *info,
                                        GstVideoPackFlags flags,
                                        const gpointer src, gint sstride,
                                        gpointer data, gint stride,
                                        GstVideoChromaSite chroma_site,
                                        gint y, gint width,
                                        const GstStructure *extensions);

gboolean gst_video_format_generic_unpack (const GstVideoFormatInfo *info,
                                          GstVideoPackFlags flags,
                                          gpointer dest, gint dstride,
                                          const gpointer data, gint stride,
                                          GstVideoChromaSite chroma_site,
                                          gint y, gint width,
                                          const GstStructure *extensions);
```
Convert between generic format and a canonical unpacked format. The
`extensions` parameter is the GstStructure obtained from
`gst_video_info_get_extensions()`, from which the functions extract the
"generic:params" GBoxed to determine the format layout.

These functions return FALSE if the parameter combination described in
the extensions is not supported (e.g., an unknown component format or an
unsupported interleave mode). Callers must check the return value.

### Canonical Unpack Format Selection

The unpack destination format is determined by the GENERIC format's color model,
which is derived from the component definitions:

- **YCbCr components** -> unpack to AYUV64 (16-bit per component)
- **RGB components** -> unpack to ARGB64 (16-bit per component)
- **Grayscale** -> unpack to AYUV64 (16-bit per component)
- **Float components** -> unpack to ARGB128 (32-bits per component).

The pack function performs the inverse mapping. The canonical format is chosen
to match GStreamer's existing pack/unpack conventions, ensuring that
videoconvert and other conversion elements work without special-casing.

## Modified Existing APIs

**gst_video_info_copy()**
Extended to properly handle extensions. When extensions are present, the
GstStructure is ref'd (not deep-copy) since extensions are immutable after
negotiation. This makes the copy safe and efficient through refcounting.

**gst_video_info_free()**
Extended to call gst_video_info_clear() before freeing the GstVideoInfo.

**gst_video_info_from_caps()**
Returns FALSE when encountering format=GENERIC in caps. Code must use
gst_video_info_from_caps_extended() to support generic formats.

**gst_video_info_init()**
Extended to call gst_video_info_clear() first if extensions are present,
preventing leaks when re-initializing a GstVideoInfo that previously held
GENERIC format data.

**gst_video_info_to_caps()**
When format is GENERIC, checks if the generic format corresponds to a
non-generic format and uses the non-generic caps representation if possible.
Otherwise produces caps with format=GENERIC and generic-spec field.

# Negotiation

## Element Support Levels

Elements can support GENERIC formats at three levels:

Transparent: Pass-through without understanding (queue, identity, videorate)
Inspection: Can parse extensions but not process (typefind, debuggers)
Processing: Full support for specific generic specifications (videoconvert using pack/unpack), isomp4mux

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

## GstVideoInfo Copy Safety

Existing code may copy GstVideoInfo through several patterns:

| Pattern                           | Location                      | Current behavior          |
|-----------------------------------|-------------------------------|---------------------------|
| `g_memdup2(info, sizeof(...))`    | `gst_video_info_copy()`      | Shallow pointer copy      |
| `frame->info = *info`            | `gst_video_frame_map_id()`   | Struct assignment = memcpy|
| `memset(info, 0, sizeof(...))`   | `gst_video_info_init()`      | Zeroes extension pointer  |
| Embedded in_info / out_info       | `GstVideoFilter`             | Base class struct assign  |
| Direct struct copy by user code   | Third-party applications      | Shallow pointer copy      |

### Safety Through the Gatekeeper Pattern

The primary safety mechanism is that **unaware code never encounters a GENERIC
GstVideoInfo**:

- `gst_video_info_from_caps()` returns FALSE for GENERIC caps
- Only `gst_video_info_from_caps_extended()` creates GENERIC GstVideoInfo
- Elements that don't advertise GENERIC support won't negotiate GENERIC caps
- Therefore old elements never receive a GstVideoInfo with extensions

### Safety Through Reference Counting

For GENERIC-aware code that does copy GstVideoInfo, the extensions GstStructure
is reference-counted. All GStreamer internal functions that copy GstVideoInfo
will be updated to properly handle extensions:

- `gst_video_info_copy()` - refs the extensions GstStructure on the new copy
- `gst_video_frame_map_id()` - refs extensions after `frame->info = *info`
- `gst_video_info_init()` - unrefs existing extensions before memset
- `gst_video_info_clear()` - unrefs extensions and NULLs the pointer
- `gst_video_converter_new()`/`gst_video_converter_free()` - refs extensions
  after struct assignment of in_info/out_info, unrefs on free
- `gst_video_info_dma_drm_from_video_info()` - refs extensions after
  `drm_info->vinfo = *info`

### Remaining Risk: Third-Party/Application Struct Copies

Third-party code and applications written before GENERIC existed are **not
at risk**: the gatekeeper pattern ensures they never encounter a GstVideoInfo
with extensions. Since `gst_video_info_from_caps()` returns FALSE for GENERIC
caps, and old elements don't advertise GENERIC support, `_gst_reserved[3]`
remains NULL in any GstVideoInfo they handle. Copying NULL via struct
assignment or memcpy is safe. For example, the following application-level
code embeds GstVideoInfo in structs and populates it via
`gst_video_info_from_caps()`, which rejects GENERIC -- so these are safe:
- `gst-plugins-good/tests/examples/cairo/cairo_overlay.c` - GstVideoInfo
  embedded in CairoOverlayState struct
- `gst-plugins-base/tests/examples/overlaycomposition/overlaycomposition.c` -
  GstVideoInfo embedded in OverlayState struct
- `gst-plugins-bad/tests/examples/cuda/template-plugin/cuda-transform-ip-template.c` -
  GstVideoInfo embedded in element struct

The risk applies only to **new GENERIC-aware code** that copies GstVideoInfo
by struct assignment or memcpy instead of using `gst_video_info_copy()`.
Such a copy produces a shallow copy of the extensions pointer without
incrementing the reference count, which can lead to use-after-free if one
copy's extensions are freed.

Mitigation: GENERIC-aware code should use `gst_video_info_copy()` instead
of struct assignment. The GENERIC GstVideoFormatInfo's pack/unpack function
pointers validate that extensions are present and log a warning if the
extensions pointer is NULL when format is GENERIC, helping detect this class
of bug.

## Video Base Class Integration

### GstVideoEncoder / GstVideoDecoder

These base classes use GstVideoCodecState which heap-allocates GstVideoInfo.
The base classes manage the lifecycle through their API
(`gst_video_encoder_get_output_state()`, etc.). Internal updates are needed
to ref extensions when copying GstVideoInfo within the state management code,
but no API changes are required.

Subclasses access GENERIC parameters through the getter API:
```c
static gboolean
my_encoder_set_format (GstVideoEncoder *encoder, GstVideoCodecState *state)
{
  const GstGenericVideoParams *params;

  params = gst_video_info_get_generic_params (&state->info);
  if (params) {
    /* Handle GENERIC format */
  }
  return TRUE;
}
```

### GstVideoFilter

GstVideoFilter embeds `GstVideoInfo in_info` and `GstVideoInfo out_info`
directly in the struct. The base class sets these via internal code that
currently uses struct assignment during caps negotiation (in set_caps).

Required changes:
- The base class `set_caps` implementation must ref extensions after
  assigning in_info / out_info
- The base class `finalize` / state-change-to-NULL must call
  `gst_video_info_clear()` on in_info and out_info

### GstVideoFrame Limitations

GstVideoFrame embeds GstVideoInfo directly and has fixed-size arrays:
```c
gpointer data[GST_VIDEO_MAX_PLANES];   /* GST_VIDEO_MAX_PLANES = 4 */
GstMapInfo map[GST_VIDEO_MAX_PLANES];
```

This creates two constraints for GENERIC formats:

1. **Embedded GstVideoInfo copy:** `gst_video_frame_map_id()` performs
   `frame->info = *info` (struct assignment). This is updated to ref the
   extensions GstStructure. `gst_video_frame_unmap()` is updated to unref.

2. **Maximum 4 planes:** GENERIC formats are limited to GST_VIDEO_MAX_PLANES
   (4) planes when used with GstVideoFrame. Formats with more components
   must map multiple components into fewer planes. Elements that need to
   handle GENERIC formats with >4 planes should use GstVideoMeta and direct
   GstBuffer mapping instead of GstVideoFrame. Increasing
   GST_VIDEO_MAX_PLANES is an ABI break and is out of scope for this design.

## ABI Stability

The extensions pointer replaces one slot in GstVideoInfo._gst_reserved[].
The GstStructure stored at this location serves as an open-ended extension
point. No further _gst_reserved[] slots are consumed, and additional data
is carried as keys within the GstStructure. This maintains ABI compatibility
while providing unlimited extensibility for heap-allocated data.

# Appendix: Floating Point And Complex Number Components

This section describes how floating point and complex number components are
represented within the GENERIC format. The component_format field in the per-component caps
definition (field offset 2 in the components array) already distinguishes
integer, float, and complex types. No new GstVideoFormatInfo flags
(GST_VIDEO_FORMAT_FLAG_FLOAT, GST_VIDEO_FORMAT_FLAG_COMPLEX) are required
for GENERIC -- those flags would only be needed for future concrete
GstVideoFormat enum entries and can be added independently.

## Floating Point Components

When component_format is 2 (float IEEE 754), the bit depth determines
the precision:
- 16-bit: half precision (IEEE 754 binary16)
- 32-bit: single precision (IEEE 754 binary32)
- 64-bit: double precision (IEEE 754 binary64)

## Complex Number Components

When component_format is 3 (complex float), each component is a pair of
floating-point values (real + imaginary). The bit depth specifies the total
size of the pair (e.g., 64-bit = two 32-bit floats). This supports scientific
imaging, radar data, and frequency domain representations.

Complex formats use the same interleave-type caps field as other formats.
The component layout (interleaved RIRI... vs planar RRR...III...) follows
from the interleave-type value.
