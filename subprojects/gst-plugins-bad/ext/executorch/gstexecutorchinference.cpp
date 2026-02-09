/*
 * GStreamer gstreamer-executorchinference
 * Copyright (C) 2025 Collabora Ltd.
 *
 * gstexecutorchinference.cpp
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
 * SECTION:element-executorchinference
 * @short_description: Run inference using ExecuTorch models in a GStreamer pipeline.
 *
 * This element loads an ExecuTorch model and performs per-buffer inference on incoming
 * video frames. It converts video frames into a tensor that is fed to the model, and the
 * output tensor is attached as meta data to the buffer.
 *
 * The element expects input frames to be in RGB format and at the size specified via the
 * "input-width" and "input-height" properties (default 224x224). If the frame dimensions do
 * not match the expected size, the element will produce an error.
 *
 * ## Example launch command:
 *
 * GST_DEBUG="executorchinference:5,classifiertensordecoder:7" \
 * gst-launch-1.0 filesrc location=path/to/dog.jpg ! \
 * jpegdec ! videoconvert ! videoscale ! video/x-raw,width=224,height=224,format=RGB ! \
 * executorchinference model=mobilenetv2.pte input-height=224 input-width=224 ! \ 
 * classifiertensordecoder ! fakesink
 */

#ifdef HAVE_CONFIG_H
#include "config.h"
#endif

#include <vector>
#include <memory>

#include <executorch/runtime/core/evalue.h>
#include <executorch/runtime/core/portable_type/tensor.h>
#include <executorch/runtime/platform/runtime.h>
#include <executorch/extension/data_loader/file_data_loader.h>
#include <executorch/extension/runner_util/inputs.h>
#include <executorch/runtime/executor/method.h>
#include <executorch/runtime/executor/program.h>
#include <executorch/runtime/core/event_tracer.h>
#include <executorch/extension/evalue_util/print_evalue.h>
#include <executorch/runtime/core/exec_aten/util/scalar_type_util.h>

#include "gstexecutorchinference.h"


GST_DEBUG_CATEGORY_STATIC (executorch_inference_debug);
#define GST_CAT_DEFAULT executorch_inference_debug

GST_ELEMENT_REGISTER_DEFINE (executorch_inference, "executorchinference",
    GST_RANK_PRIMARY, GST_TYPE_EXECUTORCH_INFERENCE);

/* GstExecuTorchInference properties */
enum
{
  PROP_0,
  PROP_MODEL,
  PROP_INPUT_HEIGHT,
  PROP_INPUT_WIDTH,
};

static GstStaticPadTemplate gst_executorch_inference_src_template =
GST_STATIC_PAD_TEMPLATE ("src",
    GST_PAD_SRC,
    GST_PAD_ALWAYS,
    GST_STATIC_CAPS ("video/x-raw")
    );

static GstStaticPadTemplate gst_executorch_inference_sink_template =
GST_STATIC_PAD_TEMPLATE ("sink",
    GST_PAD_SINK,
    GST_PAD_ALWAYS,
    GST_STATIC_CAPS ("video/x-raw")
    );

static gboolean gst_executorch_inference_set_caps (GstBaseTransform * trans,
    GstCaps * incaps, GstCaps * outcaps);
static GstCaps *gst_executorch_inference_transform_caps (GstBaseTransform *
    trans, GstPadDirection direction, GstCaps * caps, GstCaps * filter_caps);
static gboolean gst_executorch_load_model_and_initialize (GstExecuTorchInference
    * self);
static void gst_executorch_inference_set_property (GObject * object,
    guint prop_id, const GValue * value, GParamSpec * pspec);
static void gst_executorch_inference_get_property (GObject * object,
    guint prop_id, GValue * value, GParamSpec * pspec);
static gboolean gst_executorch_inference_process (GstBaseTransform * trans,
    GstBuffer * buf);
static GstFlowReturn gst_executorch_inference_transform_ip (GstBaseTransform *
    trans, GstBuffer * buf);
static gboolean gst_executorch_inference_start (GstBaseTransform * trans);
static void gst_executorch_inference_finalize (GObject * object);
static bool video_frame_to_tensor_data (GstExecuTorchInference * self,
    const GstVideoFrame * frame, std::vector < float >&tensor_data);

/**
 * GstExecuTorchInference:
 *
 * ExecuTorch Inference element.
 */
struct _GstExecuTorchInference
{
  GstBaseTransform parent;

  gchar *model_path;

  std::unique_ptr < executorch::runtime::Method > method;
  std::unique_ptr < executorch::extension::FileDataLoader > data_loader;
  std::unique_ptr < executorch::runtime::Program > program;
  std::vector < std::unique_ptr < uint8_t[] >> planned_buffers;
  std::vector < executorch::runtime::Span < uint8_t >> planned_spans;
  std::unique_ptr < executorch::runtime::HierarchicalAllocator >
      planned_memory;
  std::unique_ptr < executorch::runtime::MemoryManager > memory_manager;
  std::unique_ptr < executorch::runtime::MemoryAllocator > method_allocator;
  std::unique_ptr < executorch::runtime::MemoryAllocator > temp_allocator;

  uint8_t *method_allocator_pool;
  uint8_t *temp_allocator_pool;

  GstVideoInfo in_info;
  float input_tensor_offset;
  float input_tensor_scale;

  std::unique_ptr < executorch::runtime::MethodMeta > method_meta;

  guint input_height;
  guint input_width;

  GPtrArray *m_tensor_templates;

  GstCaps *model_incaps;
  GstCaps *model_outcaps;
};

G_DEFINE_TYPE (GstExecuTorchInference, gst_executorch_inference,
    GST_TYPE_BASE_TRANSFORM);

static void
gst_executorch_inference_finalize (GObject * object)
{
  GstExecuTorchInference *self = GST_EXECUTORCH_INFERENCE (object);

  g_free (self->method_allocator_pool);
  g_free (self->temp_allocator_pool);
  g_free (self->model_path);

  self->planned_buffers.clear ();
  self->planned_spans.clear ();

  g_ptr_array_unref (self->m_tensor_templates);
  gst_clear_caps (&self->model_incaps);
  gst_clear_caps (&self->model_outcaps);
  G_OBJECT_CLASS (gst_executorch_inference_parent_class)->finalize (object);
}

static void
gst_executorch_inference_class_init (GstExecuTorchInferenceClass * klass)
{
  GObjectClass *gobject_class = (GObjectClass *) klass;

  GstElementClass *element_class = (GstElementClass *) klass;
  GstBaseTransformClass *basetransform_class = (GstBaseTransformClass *) klass;

  gobject_class->set_property = gst_executorch_inference_set_property;
  gobject_class->get_property = gst_executorch_inference_get_property;
  gobject_class->finalize = gst_executorch_inference_finalize;

  GST_DEBUG_CATEGORY_INIT (executorch_inference_debug, "executorchinference", 0,
      "ExecuTorch Inference element");

  /**
   * GstExecuTorchInference:model
   *
   * Model
   *
   * Since: 1.28
   */
  g_object_class_install_property (gobject_class, PROP_MODEL,
      g_param_spec_string ("model",
          "Model File",
          "Path to the ExecuTorch model file (e.g., a .pte file). "
          "The model file must be accessible and follow the ExecuTorch format.",
          "",
          static_cast < GParamFlags >
          (G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS)));

  /**
   * GstExecuTorchInference:input-height
   *
   * Input Height
   *
   * Since: 1.28
   */
  g_object_class_install_property (gobject_class, PROP_INPUT_HEIGHT,
      g_param_spec_uint ("input-height",
          "Input Height",
          "Height of the input frames",
          1, G_MAXUINT, 224,
          static_cast < GParamFlags >
          (G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS)));

  /**
   * GstExecuTorchInference:input-width
   *
   * Input Width
   *
   * Since: 1.28
   */
  g_object_class_install_property (gobject_class, PROP_INPUT_WIDTH,
      g_param_spec_uint ("input-width",
          "Input Width",
          "Width of the input frames",
          1, G_MAXUINT, 224,
          static_cast < GParamFlags >
          (G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS)));

  gst_element_class_set_static_metadata (element_class,
      "executorchinference",
      "Filter/Video",
      "Run inference using executorch model and create output tensor",
      "Vineet Suryan <vineet.suryan@collabora.com>");

  gst_element_class_add_pad_template (element_class,
      gst_static_pad_template_get (&gst_executorch_inference_src_template));
  gst_element_class_add_pad_template (element_class,
      gst_static_pad_template_get (&gst_executorch_inference_sink_template));
  basetransform_class->transform_ip =
      GST_DEBUG_FUNCPTR (gst_executorch_inference_transform_ip);
  basetransform_class->start =
      GST_DEBUG_FUNCPTR (gst_executorch_inference_start);
  basetransform_class->transform_caps =
      GST_DEBUG_FUNCPTR (gst_executorch_inference_transform_caps);
  basetransform_class->set_caps =
      GST_DEBUG_FUNCPTR (gst_executorch_inference_set_caps);
}

static void
gst_executorch_inference_set_property (GObject * object,
    guint prop_id, const GValue * value, GParamSpec * pspec)
{
  GstExecuTorchInference *self = GST_EXECUTORCH_INFERENCE (object);

  switch (prop_id) {
    case PROP_MODEL:
      g_free (self->model_path);
      self->model_path = g_value_dup_string (value);
      GST_DEBUG_OBJECT (self, "Model property set to %s", self->model_path);
      break;
    case PROP_INPUT_HEIGHT:
      self->input_height = g_value_get_uint (value);
      GST_DEBUG_OBJECT (self, "Input height property set to %d",
          self->input_height);
      break;
    case PROP_INPUT_WIDTH:
      self->input_width = g_value_get_uint (value);
      GST_DEBUG_OBJECT (self, "Input width property set to %d",
          self->input_width);
      break;
  }
}

static void
gst_executorch_inference_get_property (GObject * object,
    guint prop_id, GValue * value, GParamSpec * pspec)
{
  GstExecuTorchInference *self = GST_EXECUTORCH_INFERENCE (object);
  switch (prop_id) {
    case PROP_MODEL:
      g_value_set_string (value, self->model_path);
      break;
    case PROP_INPUT_HEIGHT:
      g_value_set_int (value, self->input_height);
      break;
    case PROP_INPUT_WIDTH:
      g_value_set_int (value, self->input_width);
      break;
    default:
      G_OBJECT_WARN_INVALID_PROPERTY_ID (object, prop_id, pspec);
      break;
  }
}

static GstTensorDataType
gst_executorch_convert_data_type (::executorch::aten::ScalarType t)
{
  switch (t) {
    case::executorch::aten::ScalarType::Byte:
      return GST_TENSOR_DATA_TYPE_UINT8;
    case::executorch::aten::ScalarType::Char:
      return GST_TENSOR_DATA_TYPE_INT8;
    case::executorch::aten::ScalarType::Short:
      return GST_TENSOR_DATA_TYPE_INT16;
    case::executorch::aten::ScalarType::Int:
      return GST_TENSOR_DATA_TYPE_INT32;
    case::executorch::aten::ScalarType::Long:
      return GST_TENSOR_DATA_TYPE_INT64;
    case::executorch::aten::ScalarType::Half:
      return GST_TENSOR_DATA_TYPE_FLOAT16;
    case::executorch::aten::ScalarType::Float:
      return GST_TENSOR_DATA_TYPE_FLOAT32;
    case::executorch::aten::ScalarType::Double:
      return GST_TENSOR_DATA_TYPE_FLOAT64;
    default:
      GST_FIXME ("Unsupported ExecuTorch scalar type %s",::executorch::
          runtime::toString (t));
      g_assert_not_reached ();
      return GST_TENSOR_DATA_TYPE_FLOAT32;
  }
}


static void
gst_executorch_inference_init (GstExecuTorchInference * self)
{
  self->method = nullptr;
  self->data_loader = nullptr;
  self->program = nullptr;
  self->planned_memory = nullptr;
  self->memory_manager = nullptr;
  self->method_allocator = nullptr;
  self->temp_allocator = nullptr;
  self->method_allocator_pool = nullptr;
  self->temp_allocator_pool = nullptr;
  self->planned_buffers.clear ();
  self->planned_spans.clear ();

  gst_video_info_init (&self->in_info);
  self->input_tensor_offset = 0.0f;
  self->input_tensor_scale = 255.0f;

  self->input_height = 224;
  self->input_width = 224;

  self->m_tensor_templates = g_ptr_array_new_with_free_func ((GDestroyNotify)
      gst_tensor_free);
  self->model_incaps = NULL;
  self->model_outcaps = NULL;
}

static gboolean
gst_executorch_inference_start (GstBaseTransform * trans)
{
  GstExecuTorchInference *self = GST_EXECUTORCH_INFERENCE (trans);
  GST_DEBUG_OBJECT (self, "Starting element: loading model from %s",
      self->model_path);

  // Allocate memory pools
  self->method_allocator_pool = static_cast < uint8_t * >(g_malloc (4 * 1024U * 1024U));        // 4 MB
  self->temp_allocator_pool = static_cast < uint8_t * >(g_malloc (1024U * 1024U));      // 1 MB

  // Initialize the ExecuTorch runtime
  executorch::runtime::runtime_init ();

  if (!gst_executorch_load_model_and_initialize (self)) {
    GST_ERROR_OBJECT (self, "Failed to initialize ExecuTorch model");
    g_free (self->method_allocator_pool);
    self->method_allocator_pool = nullptr;
    g_free (self->temp_allocator_pool);
    self->temp_allocator_pool = nullptr;
    return FALSE;
  }

  gst_base_transform_set_passthrough (GST_BASE_TRANSFORM (self), FALSE);
  return TRUE;
}

static gboolean
gst_executorch_inference_process (GstBaseTransform * trans, GstBuffer * buf)
{
  GstExecuTorchInference *self = GST_EXECUTORCH_INFERENCE (trans);
  GstVideoFrame frame;
  bool frame_mapped = false;

  try {
    if (!self->method) {
      GST_ERROR_OBJECT (self, "Model not loaded; cannot execute inference");
      return FALSE;
    }

    if (!gst_video_frame_map (&frame, &self->in_info, buf, GST_MAP_READ)) {
      GST_ERROR_OBJECT (self, "Failed to map input buffer as video frame");
      return FALSE;
    }
    frame_mapped = true;

    std::vector < float >input_data;
    if (!video_frame_to_tensor_data (self, &frame, input_data)) {
      gst_video_frame_unmap (&frame);
      return FALSE;
    }
    gst_video_frame_unmap (&frame);
    frame_mapped = false;

    auto tensor_meta = self->method_meta->input_tensor_meta (0);
    if (!tensor_meta.ok ()) {
      GST_ERROR_OBJECT (self, "Failed to get input tensor meta");
      return FALSE;
    }
    auto input_meta = *tensor_meta;

    auto input_meta_sizes = input_meta.sizes ();
    if (input_meta_sizes.size () != 4) {
      GST_ERROR_OBJECT (self, "Expected input tensor to have rank 4, got %zu",
          input_meta_sizes.size ());
      return GST_FLOW_ERROR;
    }
    if (input_meta_sizes[2] != self->input_height
        || input_meta_sizes[3] != self->input_width) {
      GST_ERROR_OBJECT (self,
          "Input tensor size mismatch: expected %dx%d, got %dx%d",
          self->input_height, self->input_width, input_meta_sizes[2],
          input_meta_sizes[3]);
      return FALSE;
    }
    executorch::runtime::etensor::Tensor::SizesType sizes[] =
        { 1, 3, self->input_height, self->input_width };
    executorch::runtime::etensor::Tensor::DimOrderType dim_order[] =
        { 0, 1, 2, 3 };

    executorch::runtime::etensor::TensorImpl impl (tensor_meta->scalar_type (),
        4, sizes,
        reinterpret_cast < uint8_t * >(input_data.data ()), dim_order);
    executorch::runtime::etensor::Tensor t (&impl);

    auto set_input_error = self->method->set_input (t, 0);
    if (set_input_error != executorch::runtime::Error::Ok) {
      GST_ERROR_OBJECT (self, "Failed to set input tensor");
      return FALSE;
    }

    auto status = self->method->execute ();
    if (status != executorch::runtime::Error::Ok) {
      GST_ERROR_OBJECT (self, "Model execution failed: 0x%" PRIx32,
          (uint32_t) status);
      return FALSE;
    }

    std::vector < executorch::runtime::EValue >
        outputs (self->method->outputs_size ());
    auto out_status =
        self->method->get_outputs (outputs.data (), outputs.size ());
    if (out_status != executorch::runtime::Error::Ok) {
      GST_ERROR_OBJECT (self, "Failed to retrieve ExecuTorch outputs");
      return FALSE;
    }

    if (outputs.empty ()) {
      GST_WARNING_OBJECT (self, "No outputs returned");
      return TRUE;
    }

    gsize num_tensors = (gsize) self->method_meta->num_outputs ();
    g_assert (num_tensors == self->m_tensor_templates->len);
    GstTensor **tensors =
        (GstTensor **) g_malloc0_n (num_tensors, sizeof (gpointer));

    for (size_t i = 0; i < num_tensors; ++i) {
      executorch::runtime::EValue & evalue = outputs[i];
      if (evalue.tag != executorch::runtime::Tag::Tensor) {
        GST_WARNING_OBJECT (self,
            "Skipping non-tensor output at index %zu; tag=%d", i,
            (int) evalue.tag);
        continue;
      }
      auto output_tensor = evalue.toTensor ();
      size_t rank = static_cast < size_t >(output_tensor.dim ());
      tensors[i] = gst_tensor_alloc (rank);
      memcpy (tensors[i], g_ptr_array_index (self->m_tensor_templates, i),
          sizeof (GstTensor));
      tensors[i]->num_dims = rank;
      for (gsize j = 0; j < rank; j++) {
        tensors[i]->dims[j] = static_cast < gsize > (output_tensor.size (j));
      }

      size_t numel = 1;
      for (size_t d = 0; d < rank; d++) {
        numel *= static_cast < size_t >(output_tensor.size (d));
      }
      size_t element_size =
          executorch::runtime::elementSize (output_tensor.scalar_type ());
      size_t buffer_size = numel * element_size;
      tensors[i]->data = gst_buffer_new_allocate (NULL, buffer_size, NULL);
      const void *data_ptr = output_tensor.data_ptr ();
      gst_buffer_fill (tensors[i]->data, 0, data_ptr, buffer_size);
    }

    // Attach the output tensors as GstTensorMeta to the output GstBuffer
    GstTensorMeta *tmeta = gst_buffer_add_tensor_meta (buf);
    gst_tensor_meta_set (tmeta, num_tensors, tensors);
    if (!tmeta)
      return FALSE;

    return TRUE;
  }
  catch (const std::exception & e)
  {
    GST_ERROR_OBJECT (self,
        "Exception caught in gstexecutorch inference process: %s", e.what ());
    if (frame_mapped) {
      gst_video_frame_unmap (&frame);
    }
    return FALSE;
  }
  catch ( ...) {
    GST_ERROR_OBJECT (self,
        "Unknown exception caught in gstexecutorch inference process");
    if (frame_mapped) {
      gst_video_frame_unmap (&frame);
    }
    return FALSE;
  }
}

static GstFlowReturn
gst_executorch_inference_transform_ip (GstBaseTransform * trans,
    GstBuffer * buf)
{
  if (!gst_base_transform_is_passthrough (trans) &&
      !gst_executorch_inference_process (trans, buf)) {
    GST_ELEMENT_ERROR (trans, STREAM, FAILED, (NULL),
        ("ExecuTorch inference processing failed"));
    return GST_FLOW_ERROR;
  }
  return GST_FLOW_OK;
}

static gboolean
gst_executorch_load_model_and_initialize (GstExecuTorchInference * self)
{
  const char *model_path = self->model_path;
  GstAnalyticsModelInfo *modelinfo = NULL;
  gchar *tensor_name = NULL;
  GstStructure *tensors_s = NULL;
  GValue v_tensors_set = G_VALUE_INIT;
  size_t num_outputs;

  auto loader_result = executorch::extension::FileDataLoader::from (model_path);
  if (!loader_result.ok ()) {
    GST_ERROR_OBJECT (self, "Failed to load model file: %s", model_path);
    return FALSE;
  }
  self->data_loader =
      std::make_unique < executorch::extension::FileDataLoader >
      (std::move (loader_result.get ()));

  auto program_result =
      executorch::runtime::Program::load (self->data_loader.get ());
  if (!program_result.ok ()) {
    GST_ERROR_OBJECT (self, "Failed to parse model file: %s", model_path);
    return FALSE;
  }
  self->program =
      std::make_unique < executorch::runtime::Program >
      (std::move (program_result.get ()));

  auto method_name_result = self->program->get_method_name (0);
  if (!method_name_result.ok ()) {
    GST_ERROR_OBJECT (self, "No methods found in model file: %s", model_path);
    return FALSE;
  }
  const char *method_name = *method_name_result;

  auto method_meta_result = self->program->method_meta (method_name);
  if (!method_meta_result.ok ()) {
    GST_ERROR_OBJECT (self, "Failed to get method meta for %s", method_name);
    return FALSE;
  }
  self->method_meta =
      std::make_unique < executorch::runtime::MethodMeta >
      (std::move (method_meta_result.get ()));

  size_t num_planned = self->method_meta->num_memory_planned_buffers ();
  for (size_t id = 0; id < num_planned; ++id) {
    size_t buffer_size =
        static_cast <
        size_t >(self->method_meta->memory_planned_buffer_size (id).get ());
    self->planned_buffers.push_back (std::make_unique < uint8_t[] >
        (buffer_size));
    self->planned_spans.push_back ( {
        self->planned_buffers.back ().get (), buffer_size});
  }
  self->planned_memory =
      std::make_unique < executorch::runtime::HierarchicalAllocator >
      (executorch::runtime::HierarchicalAllocator ( {
          self->planned_spans.data (), self->planned_spans.size ()})
      );
  self->method_allocator =
      std::make_unique < executorch::runtime::MemoryAllocator >
      (4 * 1024U * 1024U, self->method_allocator_pool);
  self->temp_allocator =
      std::make_unique < executorch::runtime::MemoryAllocator > (1024U * 1024U,
      self->temp_allocator_pool);
  self->memory_manager =
      std::make_unique < executorch::runtime::MemoryManager >
      (self->method_allocator.get (), self->planned_memory.get (),
      self->temp_allocator.get ()
      );

  auto method_result =
      self->program->load_method (method_name, self->memory_manager.get (),
      /* event_tracer= */ nullptr);
  if (!method_result.ok ()) {
    GST_ERROR_OBJECT (self, "Failed to load method %s", method_name);
    return FALSE;
  }
  self->method =
      std::make_unique < executorch::runtime::Method >
      (std::move (method_result.get ()));

  modelinfo = gst_analytics_modelinfo_load (self->model_path);
  if (!modelinfo) {
    GST_ERROR_OBJECT (self, "Can't find modelinfo for %s", self->model_path);
    return FALSE;
  }

  gst_clear_caps (&self->model_incaps);
  self->model_incaps = gst_caps_new_empty_simple ("video/x-raw");
  if (self->input_width && self->input_height) {
    gst_caps_set_simple (self->model_incaps,
        "width", G_TYPE_INT, self->input_width,
        "height", G_TYPE_INT, self->input_height, NULL);
  }

  gst_clear_caps (&self->model_outcaps);
  num_outputs = self->method_meta->num_outputs ();

  if (num_outputs != 0) {
    tensors_s = gst_structure_new_empty ("tensorgroups");
    g_value_init (&v_tensors_set, GST_TYPE_UNIQUE_LIST);
  }

  for (size_t i = 0; i < num_outputs; ++i) {
    auto tensor_info = *self->method_meta->output_tensor_meta (i);
    auto sizes = tensor_info.sizes ();
    auto dtype = tensor_info.scalar_type ();
    gsize dims_count = sizes.size ();
    gsize *dims = (gsize *) g_malloc0_n (dims_count, sizeof (gsize));
    for (gsize j = 0; j < dims_count; j++)
      dims[j] = (gsize) sizes[j];
    GstTensorDataType data_type = gst_executorch_convert_data_type (dtype);

    tensor_name = gst_analytics_modelinfo_find_tensor_name (modelinfo,
        MODELINFO_DIRECTION_OUTPUT, i, NULL, data_type, dims_count, dims);

    if (tensor_name == NULL) {
      GST_ERROR_OBJECT (self,
          "Model info file doesn't contain info for output_tensor[%zu] matching the"
          " type %s", i, gst_tensor_data_type_get_name (data_type));
      g_free (dims);
      g_ptr_array_set_size (self->m_tensor_templates, 0);
      gst_analytics_modelinfo_free (modelinfo);
      return FALSE;
    }

    GstTensor *t = gst_tensor_alloc (dims_count);

    gchar *id = gst_analytics_modelinfo_get_id (modelinfo, tensor_name);
    GstTensorDimOrder dims_order =
        gst_analytics_modelinfo_get_dims_order (modelinfo, tensor_name);
    const gchar *dims_order_str =
        dims_order ==
        GST_TENSOR_DIM_ORDER_COL_MAJOR ? "col-major" : "row-major";

    GST_DEBUG_OBJECT (self,
        "Mapping output_tensor[%zu] of type %s to id %s (%s)", i,
        gst_tensor_data_type_get_name (data_type), id, dims_order_str);

    t->id = gst_analytics_modelinfo_get_quark_id (modelinfo, tensor_name);
    t->layout = GST_TENSOR_LAYOUT_CONTIGUOUS;
    t->data_type = data_type;
    t->dims_order = dims_order;
    memcpy (t->dims, dims, sizeof (gsize) * t->num_dims);

    GstStructure *tensor_desc = gst_structure_new_empty ("tensor/strided");
    GValue val_dims = G_VALUE_INIT, val = G_VALUE_INIT;
    GValue val_caps = G_VALUE_INIT;
    GValue val_dt = G_VALUE_INIT;

    gst_value_array_init (&val_dims, t->num_dims);
    g_value_init (&val, G_TYPE_INT);
    g_value_init (&val_caps, GST_TYPE_CAPS);
    g_value_init (&val_dt, G_TYPE_STRING);

    for (gsize k = 0; k < t->num_dims; k++) {
      g_value_set_int (&val, t->dims[k] ? t->dims[k] : 0);
      gst_value_array_append_value (&val_dims, &val);
    }

    gst_structure_set (tensor_desc, "dims-order", G_TYPE_STRING, dims_order_str,
        "tensor-id", G_TYPE_STRING, id, NULL);
    gst_structure_take_value (tensor_desc, "dims", &val_dims);
    g_value_unset (&val);

    g_value_set_string (&val_dt, gst_tensor_data_type_get_name (t->data_type));
    gst_structure_take_value (tensor_desc, "type", &val_dt);

    GstCaps *tensor_caps = gst_caps_new_full (tensor_desc, NULL);
    gst_value_set_caps (&val_caps, tensor_caps);
    gst_caps_unref (tensor_caps);
    gst_value_unique_list_append_and_take_value (&v_tensors_set, &val_caps);

    /* On last tensor, finalize output caps */
    if (i == (num_outputs - 1)) {
      gchar *gid = gst_analytics_modelinfo_get_group_id (modelinfo);
      gst_structure_set_value (tensors_s, gid, &v_tensors_set);
      g_free (gid);

      self->model_outcaps = gst_caps_new_simple ("video/x-raw", "tensors",
          GST_TYPE_STRUCTURE, tensors_s, NULL);
    }

    g_free (dims);
    g_free (id);
    g_ptr_array_add (self->m_tensor_templates, t);
    g_free (tensor_name);
  }

  gst_analytics_modelinfo_free (modelinfo);
  return TRUE;
}

static GstCaps *
gst_executorch_inference_transform_caps (GstBaseTransform * trans,
    GstPadDirection direction, GstCaps * caps, GstCaps * filter_caps)
{
  GstExecuTorchInference *self = GST_EXECUTORCH_INFERENCE (trans);
  GstCaps *other_caps, *restrictions;

  if (self->model_incaps == NULL) {
    other_caps = gst_caps_ref (caps);
    goto done;
  }

  GST_DEBUG_OBJECT (self, "Applying caps restrictions: %" GST_PTR_FORMAT,
      self->model_incaps);

  if (direction == GST_PAD_SINK) {
    restrictions = gst_caps_intersect_full (caps, self->model_incaps,
        GST_CAPS_INTERSECT_FIRST);
    other_caps = gst_caps_intersect (restrictions, self->model_outcaps);
    gst_caps_unref (restrictions);
  } else if (direction == GST_PAD_SRC) {
    GstCaps *tmp_caps = gst_caps_copy (caps);

    if (!gst_caps_is_empty (tmp_caps)) {
      GstStructure *tstruct = gst_caps_get_structure (tmp_caps, 0);
      gst_structure_remove_field (tstruct, "tensors");
    }

    other_caps = gst_caps_intersect_full (tmp_caps, self->model_incaps,
        GST_CAPS_INTERSECT_FIRST);
    gst_caps_unref (tmp_caps);
  }

done:
  if (filter_caps) {
    GstCaps *tmp = gst_caps_intersect_full (other_caps, filter_caps,
        GST_CAPS_INTERSECT_FIRST);
    gst_caps_replace (&other_caps, tmp);
    gst_caps_unref (tmp);
  }

  return other_caps;
}

static gboolean
gst_executorch_inference_set_caps (GstBaseTransform * trans, GstCaps * incaps,
    GstCaps * outcaps)
{
  GstExecuTorchInference *self = GST_EXECUTORCH_INFERENCE (trans);
  if (!gst_video_info_from_caps (&self->in_info, incaps)) {
    GST_ERROR_OBJECT (self, "Failed to get video info from input caps");
    return FALSE;
  }

  guint caps_width = GST_VIDEO_INFO_WIDTH (&self->in_info);
  guint caps_height = GST_VIDEO_INFO_HEIGHT (&self->in_info);

  GST_DEBUG_OBJECT (self, "Input caps set: width=%d, height=%d, format=%s",
      caps_width,
      caps_height,
      gst_video_format_to_string (GST_VIDEO_INFO_FORMAT (&self->in_info)));
  return TRUE;
}

static bool
video_frame_to_tensor_data (GstExecuTorchInference * self,
    const GstVideoFrame * frame, std::vector < float >&tensor_data)
{
  guint width = (guint) GST_VIDEO_INFO_WIDTH (&self->in_info);
  guint height = (guint) GST_VIDEO_INFO_HEIGHT (&self->in_info);

  const int num_elements = 3 * width * height;
  tensor_data.resize (num_elements);

  uint8_t *src_data = static_cast < uint8_t * >(frame->data[0]);
  int stride = GST_VIDEO_FRAME_PLANE_STRIDE (frame, 0);
  int channels = 3;

  for (guint y = 0; y < height; y++) {
    for (guint x = 0; x < width; x++) {
      int pixel_index = y * stride + x * channels;
      uint8_t r, g, b;
      switch (GST_VIDEO_INFO_FORMAT (&self->in_info)) {
        case GST_VIDEO_FORMAT_RGB:
          r = src_data[pixel_index];
          g = src_data[pixel_index + 1];
          b = src_data[pixel_index + 2];
          break;
        case GST_VIDEO_FORMAT_BGR:
          b = src_data[pixel_index];
          g = src_data[pixel_index + 1];
          r = src_data[pixel_index + 2];
          break;
        case GST_VIDEO_FORMAT_RGBA:
          r = src_data[pixel_index];
          g = src_data[pixel_index + 1];
          b = src_data[pixel_index + 2];
          break;
        case GST_VIDEO_FORMAT_BGRA:
          b = src_data[pixel_index];
          g = src_data[pixel_index + 1];
          r = src_data[pixel_index + 2];
          break;
        default:
          GST_ERROR_OBJECT (self, "Unsupported video format");
          return false;
      }
      float r_norm =
          (static_cast <
          float >(r) + self->input_tensor_offset) /self->input_tensor_scale;
      float g_norm =
          (static_cast <
          float >(g) + self->input_tensor_offset) /self->input_tensor_scale;
      float b_norm =
          (static_cast <
          float >(b) + self->input_tensor_offset) /self->input_tensor_scale;
      int idx = y * width + x;
      tensor_data[idx] = r_norm;
      tensor_data[width * height + idx] = g_norm;
      tensor_data[2 * width * height + idx] = b_norm;
    }
  }

  return true;
}
