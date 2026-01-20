/* GStreamer CSS parser
 * Copyright (c) 2025 Collabora Ltd.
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

#ifdef HAVE_LIBCSS

#include "gstcssparse.h"
#include <pango/pango.h>
#include <libxml2/libxml/HTMLparser.h>
#include <libxml2/libxml/xmlstring.h>

/* Define logging category */
GST_DEBUG_CATEGORY_STATIC (gst_css_parse_debug);
#define GST_CAT_DEFAULT gst_css_parse_debug

/* Stub URL resolution function */
static css_error
gst_cssparse_resolve_url (void *pw, const char *base, lwc_string * rel,
    lwc_string ** abs)
{
  GST_CAT_DEBUG (GST_CAT_DEFAULT,
      "URL resolution not implemented for WebVTT CSS");
  return CSS_INVALID;
}

/* Stub color resolution function */
static css_error
gst_cssparse_resolve_color (void *pw, lwc_string * name, css_color * color)
{
  GST_CAT_DEBUG (GST_CAT_DEFAULT,
      "Color resolution not implemented for WebVTT CSS");
  *color = 0;                   /* Black as fallback */
  return CSS_OK;
}

/* Stub font resolution function */
static css_error
gst_cssparse_resolve_font (void *pw, lwc_string * name,
    css_system_font * system_font)
{
  GST_CAT_DEBUG (GST_CAT_DEFAULT,
      "Font resolution not implemented for WebVTT CSS");
  return CSS_INVALID;
}

/* Forward declaration of the select handler */
static css_select_handler gst_cssparse_select_handler;

static css_error
gst_cssparse_node_has_id (void *pw, void *node, lwc_string * id, bool *match);

static css_error gst_cssparse_node_id (void *pw, void *node, lwc_string ** id);

/* Custom string replace function */
static gchar *
replace_string (const gchar * input, const gchar * find, const gchar * replace)
{
  GString *result = g_string_new (NULL);
  const gchar *ptr = input;
  const gchar *next;
  gsize find_len = strlen (find);

  while ((next = strstr (ptr, find)) != NULL) {
    g_string_append_len (result, ptr, next - ptr);
    g_string_append (result, replace);
    ptr = next + find_len;
  }
  g_string_append (result, ptr);
  return g_string_free (result, FALSE);
}

/* Selection handler functions */
static css_error
gst_cssparse_node_name (void *pw, void *node, css_qname * qname)
{
  lwc_string *node_name = (lwc_string *) node;
  qname->name = lwc_string_ref (node_name);
  GST_CAT_LOG (GST_CAT_DEFAULT, "Node name requested: returning '%s'",
      lwc_string_data (node_name));
  return CSS_OK;
}

static css_error
gst_cssparse_node_classes (void *pw, void *node, lwc_string *** classes,
    uint32_t * n_classes)
{
  lwc_string *node_name = (lwc_string *) node;
  const char *node_data = lwc_string_data (node_name);

  /* If node_name starts with "class:", treat the rest as a class name */
  if (strncmp (node_data, "class:", 6) == 0) {
    const char *class_name = node_data + 6;
    *classes = g_new (lwc_string *, 1);
    lwc_intern_string (class_name, strlen (class_name), &(*classes)[0]);
    *n_classes = 1;
    GST_CAT_DEBUG (GST_CAT_DEFAULT, "Returning class: '%s'", class_name);
  } else {
    *classes = NULL;
    *n_classes = 0;
    GST_CAT_DEBUG (GST_CAT_DEFAULT, "No classes for node: '%s'", node_data);
  }
  return CSS_OK;
}

static css_error
gst_cssparse_named_ancestor_node (void *pw, void *node, const css_qname * qname,
    void **ancestor)
{
  *ancestor = NULL;
  return CSS_OK;
}

static css_error
gst_cssparse_named_parent_node (void *pw, void *node, const css_qname * qname,
    void **parent)
{
  *parent = NULL;
  return CSS_OK;
}

static css_error
gst_cssparse_named_sibling_node (void *pw, void *node, const css_qname * qname,
    void **sibling)
{
  *sibling = NULL;
  GST_CAT_LOG (GST_CAT_DEFAULT, "Named sibling node requested: returning NULL");
  return CSS_OK;
}

static css_error
gst_cssparse_named_generic_sibling_node (void *pw, void *node,
    const css_qname * qname, void **sibling)
{
  *sibling = NULL;
  GST_CAT_LOG (GST_CAT_DEFAULT,
      "Named generic sibling node requested: returning NULL");
  return CSS_OK;
}

static css_error
gst_cssparse_parent_node (void *pw, void *node, void **parent)
{
  *parent = NULL;
  return CSS_OK;
}

static css_error
gst_cssparse_sibling_node (void *pw, void *node, void **sibling)
{
  *sibling = NULL;
  return CSS_OK;
}


static css_error
gst_cssparse_node_has_name (void *pw, void *node, const css_qname * qname,
    bool *match)
{
  lwc_string *node_name = (lwc_string *) node;
  const char *node_data = lwc_string_data (node_name);

  /* If node_name starts with "class:", compare against "cue" */
  const char *tag_name =
      strncmp (node_data, "class:", 6) == 0 ? "cue" : node_data;

  GST_LOG ("Checking node name: selector='%s', node='%s' (raw='%s')",
      lwc_string_data (qname->name), tag_name, node_data);

  if (strchr (lwc_string_data (qname->name), ' ')
      || strchr (lwc_string_data (qname->name), ':')) {
    GST_CAT_WARNING (GST_CAT_DEFAULT,
        "Complex selector '%s' not supported in WebVTT",
        lwc_string_data (qname->name));
    *match = false;
    return CSS_OK;
  }

  lwc_string *tag_string;
  lwc_error err = lwc_intern_string (tag_name, strlen (tag_name), &tag_string);
  if (err != lwc_error_ok) {
    GST_CAT_WARNING (GST_CAT_DEFAULT, "Failed to intern string '%s': %d",
        tag_name, err);
    *match = false;
    return CSS_OK;
  }

  bool equal;
  err = lwc_string_caseless_isequal (qname->name, tag_string, &equal);
  *match = (err == lwc_error_ok && equal);
  lwc_string_unref (tag_string);        /* Unreference the interned string */

  GST_CAT_LOG (GST_CAT_DEFAULT, "Node has name '%s' vs node '%s': %d",
      lwc_string_data (qname->name), tag_name, *match);
  if (!*match) {
    GST_CAT_LOG (GST_CAT_DEFAULT, "Failed to match selector '%s' for node '%s'",
        lwc_string_data (qname->name), tag_name);
  }
  return CSS_OK;
}


static css_error
gst_cssparse_node_has_class (void *pw, void *node, lwc_string * clz,
    bool *match)
{
  lwc_string *node_name = (lwc_string *) node;
  const char *node_data = lwc_string_data (node_name);

  if (strncmp (node_data, "class:", 6) == 0) {
    const char *class_name = node_data + 6;
    lwc_string *class_string;
    lwc_error err =
        lwc_intern_string (class_name, strlen (class_name), &class_string);
    if (err != lwc_error_ok) {
      GST_CAT_WARNING (GST_CAT_DEFAULT, "Failed to intern string '%s': %d",
          class_name, err);
      *match = false;
      return CSS_OK;
    }

    bool equal;
    err = lwc_string_caseless_isequal (clz, class_string, &equal);
    *match = (err == lwc_error_ok && equal);
    lwc_string_unref (class_string);    /* Unreference the interned string */

    GST_CAT_DEBUG (GST_CAT_DEFAULT, "Node has class '%s' vs '%s': %d",
        lwc_string_data (clz), class_name, *match);
  } else {
    *match = false;
    GST_CAT_DEBUG (GST_CAT_DEFAULT, "No class for node: '%s'", node_data);
  }
  return CSS_OK;
}

static css_error
gst_cssparse_node_has_attribute (void *pw, void *node, const css_qname * qname,
    bool *match)
{
  *match = false;
  return CSS_OK;
}

static css_error
gst_cssparse_node_has_attribute_equal (void *pw, void *node,
    const css_qname * qname, lwc_string * value, bool *match)
{
  *match = false;
  return CSS_OK;
}

static css_error
gst_cssparse_node_has_attribute_dashmatch (void *pw, void *node,
    const css_qname * qname, lwc_string * value, bool *match)
{
  *match = false;
  return CSS_OK;
}

static css_error
gst_cssparse_node_has_attribute_includes (void *pw, void *node,
    const css_qname * qname, lwc_string * value, bool *match)
{
  *match = false;
  return CSS_OK;
}

static css_error
gst_cssparse_node_has_attribute_prefix (void *pw, void *node,
    const css_qname * qname, lwc_string * value, bool *match)
{
  *match = false;
  return CSS_OK;
}

static css_error
gst_cssparse_node_has_attribute_suffix (void *pw, void *node,
    const css_qname * qname, lwc_string * value, bool *match)
{
  *match = false;
  return CSS_OK;
}

static css_error
gst_cssparse_node_has_attribute_substring (void *pw, void *node,
    const css_qname * qname, lwc_string * value, bool *match)
{
  *match = false;
  return CSS_OK;
}

static css_error
gst_cssparse_node_is_root (void *pw, void *node, bool *match)
{
  *match = true;
  return CSS_OK;
}

static css_error
gst_cssparse_node_count_siblings (void *pw, void *node, bool same_name,
    bool last, int32_t * count)
{
  *count = 0;
  return CSS_OK;
}

static css_error
gst_cssparse_node_is_empty (void *pw, void *node, bool *match)
{
  *match = false;
  return CSS_OK;
}

static css_error
gst_cssparse_node_is_link (void *pw, void *node, bool *match)
{
  *match = false;
  return CSS_OK;
}

static css_error
gst_cssparse_node_is_visited (void *pw, void *node, bool *match)
{
  *match = false;
  return CSS_OK;
}

static css_error
gst_cssparse_node_is_hover (void *pw, void *node, bool *match)
{
  *match = false;
  return CSS_OK;
}

static css_error
gst_cssparse_node_is_active (void *pw, void *node, bool *match)
{
  *match = false;
  return CSS_OK;
}

static css_error
gst_cssparse_node_is_focus (void *pw, void *node, bool *match)
{
  *match = false;
  return CSS_OK;
}

static css_error
gst_cssparse_node_is_enabled (void *pw, void *node, bool *match)
{
  *match = true;
  return CSS_OK;
}

static css_error
gst_cssparse_node_is_disabled (void *pw, void *node, bool *match)
{
  *match = false;
  return CSS_OK;
}

static css_error
gst_cssparse_node_is_checked (void *pw, void *node, bool *match)
{
  *match = false;
  return CSS_OK;
}

static css_error
gst_cssparse_node_is_target (void *pw, void *node, bool *match)
{
  *match = false;
  return CSS_OK;
}

static css_error
gst_cssparse_node_is_lang (void *pw, void *node, lwc_string * lang, bool *match)
{
  *match = false;
  return CSS_OK;
}

static css_error
gst_cssparse_node_presentational_hint (void *pw, void *node, uint32_t * n_hints,
    css_hint ** hints)
{
  *n_hints = 0;
  *hints = NULL;
  return CSS_OK;
}

static css_error
gst_cssparse_ua_default_for_property (void *pw, uint32_t property,
    css_hint * hint)
{
  if (property == CSS_PROP_COLOR) {
    hint->data.color = 0x00000000;      /* Black */
    hint->status = CSS_COLOR_COLOR;
  } else if (property == CSS_PROP_FONT_FAMILY) {
    hint->data.strings = NULL;
    hint->status = CSS_FONT_FAMILY_SANS_SERIF;
  } else if (property == CSS_PROP_QUOTES) {
    hint->data.strings = NULL;
    hint->status = CSS_QUOTES_NONE;
  } else if (property == CSS_PROP_VOICE_FAMILY) {
    hint->data.strings = NULL;
    hint->status = 0;
  } else {
    return CSS_INVALID;
  }
  return CSS_OK;
}

static css_error
gst_cssparse_set_libcss_node_data (void *pw, void *node, void *libcss_node_data)
{
  css_libcss_node_data_handler (&gst_cssparse_select_handler, CSS_NODE_DELETED,
      pw, node, NULL, libcss_node_data);
  return CSS_OK;
}

static css_error
gst_cssparse_get_libcss_node_data (void *pw, void *node,
    void **libcss_node_data)
{
  *libcss_node_data = NULL;
  return CSS_OK;
}

/* Static handler definition */
static css_select_handler gst_cssparse_select_handler = {
  .handler_version = CSS_SELECT_HANDLER_VERSION_1,
  .node_name = gst_cssparse_node_name,
  .node_classes = gst_cssparse_node_classes,
  .node_id = gst_cssparse_node_id,
  .named_ancestor_node = gst_cssparse_named_ancestor_node,
  .named_parent_node = gst_cssparse_named_parent_node,
  .named_sibling_node = gst_cssparse_named_sibling_node,
  .named_generic_sibling_node = gst_cssparse_named_generic_sibling_node,
  .parent_node = gst_cssparse_parent_node,
  .sibling_node = gst_cssparse_sibling_node,
  .node_has_name = gst_cssparse_node_has_name,
  .node_has_class = gst_cssparse_node_has_class,
  .node_has_id = gst_cssparse_node_has_id,
  .node_has_attribute = gst_cssparse_node_has_attribute,
  .node_has_attribute_equal = gst_cssparse_node_has_attribute_equal,
  .node_has_attribute_dashmatch = gst_cssparse_node_has_attribute_dashmatch,
  .node_has_attribute_includes = gst_cssparse_node_has_attribute_includes,
  .node_has_attribute_prefix = gst_cssparse_node_has_attribute_prefix,
  .node_has_attribute_suffix = gst_cssparse_node_has_attribute_suffix,
  .node_has_attribute_substring = gst_cssparse_node_has_attribute_substring,
  .node_is_root = gst_cssparse_node_is_root,
  .node_count_siblings = gst_cssparse_node_count_siblings,
  .node_is_empty = gst_cssparse_node_is_empty,
  .node_is_link = gst_cssparse_node_is_link,
  .node_is_visited = gst_cssparse_node_is_visited,
  .node_is_hover = gst_cssparse_node_is_hover,
  .node_is_active = gst_cssparse_node_is_active,
  .node_is_focus = gst_cssparse_node_is_focus,
  .node_is_enabled = gst_cssparse_node_is_enabled,
  .node_is_disabled = gst_cssparse_node_is_disabled,
  .node_is_checked = gst_cssparse_node_is_checked,
  .node_is_target = gst_cssparse_node_is_target,
  .node_is_lang = gst_cssparse_node_is_lang,
  .node_presentational_hint = gst_cssparse_node_presentational_hint,
  .ua_default_for_property = gst_cssparse_ua_default_for_property,
  .set_libcss_node_data = gst_cssparse_set_libcss_node_data,
  .get_libcss_node_data = gst_cssparse_get_libcss_node_data
};

static css_error
gst_cssparse_node_id (void *pw, void *node, lwc_string ** id)
{
  GstCssParse *cssparse = (GstCssParse *) (pw);
  if (cssparse->current_cue_id) {
    lwc_intern_string (cssparse->current_cue_id,
        strlen (cssparse->current_cue_id), id);
    GST_CAT_DEBUG (GST_CAT_DEFAULT, "Node ID requested: returning '%s'",
        cssparse->current_cue_id);
  } else {
    *id = NULL;
    GST_CAT_DEBUG (GST_CAT_DEFAULT, "Node ID requested: no ID set");
  }
  return CSS_OK;
}


/* Node ID matching function */
static css_error
gst_cssparse_node_has_id (void *pd, void *node, lwc_string * id, bool *match)
{
  GstCssParse *cssparse = (GstCssParse *) pd;
  *match = false;

  if (!cssparse->current_cue_id) {
    GST_LOG ("No current cue ID set, cannot match ID '%s'",
        lwc_string_data (id));
    return CSS_OK;
  }

  const char *selector_id = lwc_string_data (id);
  if (selector_id[0] == '#') {
    selector_id++;              // Skip '#' prefix
  }

  GST_CAT_DEBUG (GST_CAT_DEFAULT,
      "Checking ID selector: requested_id='%s', current_cue_id='%s'",
      selector_id, cssparse->current_cue_id);

  lwc_string *cue_id_str, *current_cue_id_str;
  lwc_error err =
      lwc_intern_string (selector_id, strlen (selector_id), &cue_id_str);
  if (err != lwc_error_ok) {
    GST_LOG ("Failed to intern selector ID '%s': %d", selector_id, err);
    return CSS_OK;
  }

  err =
      lwc_intern_string (cssparse->current_cue_id,
      strlen (cssparse->current_cue_id), &current_cue_id_str);
  if (err != lwc_error_ok) {
    GST_LOG ("Failed to intern current cue ID '%s': %d",
        cssparse->current_cue_id, err);
    lwc_string_unref (cue_id_str);
    return CSS_OK;
  }

  bool equal;
  err = lwc_string_caseless_isequal (cue_id_str, current_cue_id_str, &equal);
  *match = (err == lwc_error_ok && equal);

  GST_LOG
      ("ID comparison: selector='%s' (len=%zu), cue_id='%s' (len=%zu), match=%d, err=%d",
      lwc_string_data (cue_id_str), lwc_string_length (cue_id_str),
      lwc_string_data (current_cue_id_str),
      lwc_string_length (current_cue_id_str), *match, err);

  lwc_string_unref (cue_id_str);
  lwc_string_unref (current_cue_id_str);

  if (!*match) {
    GST_CAT_WARNING (GST_CAT_DEFAULT,
        "ID '%s' did not match current cue ID '%s'", selector_id,
        cssparse->current_cue_id);
  }

  return CSS_OK;
}

void
gst_cssparse_init (GstCssParse * cssparse)
{
  css_error code;
  css_stylesheet_params params = {
    .params_version = CSS_STYLESHEET_PARAMS_VERSION_1,
    .level = CSS_LEVEL_3,
    .charset = "UTF-8",
    .url = "webvtt://localhost",
    .title = NULL,
    .allow_quirks = false,
    .inline_style = false,
    .resolve = gst_cssparse_resolve_url,
    .resolve_pw = NULL,
    .import = NULL,
    .import_pw = NULL,
    .color = gst_cssparse_resolve_color,
    .color_pw = NULL,
    .font = gst_cssparse_resolve_font,
    .font_pw = NULL
  };

  GST_DEBUG_CATEGORY_INIT (gst_css_parse_debug, "cssparse", 0,
      "CSS Parser for WebVTT");

  code = css_stylesheet_create (&params, &cssparse->stylesheet);
  if (code != CSS_OK) {
    GST_CAT_ERROR (GST_CAT_DEFAULT, "Failed to create stylesheet: %d", code);
    cssparse->stylesheet = NULL;
  } else {
    GST_CAT_DEBUG (GST_CAT_DEFAULT, "CSS stylesheet initialized");
  }

  code = css_select_ctx_create (&cssparse->select_ctx);
  if (code != CSS_OK) {
    GST_CAT_ERROR (GST_CAT_DEFAULT, "Failed to create selection context: %d",
        code);
    cssparse->select_ctx = NULL;
  } else {
    GST_CAT_DEBUG (GST_CAT_DEFAULT, "CSS selection context initialized");
    code =
        css_select_ctx_append_sheet (cssparse->select_ctx, cssparse->stylesheet,
        CSS_ORIGIN_AUTHOR, NULL);
    if (code != CSS_OK) {
      GST_CAT_WARNING (GST_CAT_DEFAULT,
          "Failed to append stylesheet to selection context: %d", code);
      css_select_ctx_destroy (cssparse->select_ctx);
      cssparse->select_ctx = NULL;
    }
  }

  gst_cssparse_reinit (cssparse);

}

void
gst_cssparse_reinit (GstCssParse * cssparse)
{
  g_return_if_fail (cssparse != NULL);

  GST_CAT_DEBUG (GST_CAT_DEFAULT, "Reinitializing GstCssParse");

  /* Free allocated strings */
  g_free (cssparse->current_cue_id);
  if (cssparse->font_family) {
    lwc_string_unref (cssparse->font_family);
  }
  g_free (cssparse->align);
  g_free (cssparse->position);
  g_free (cssparse->area);
  g_free (cssparse->border);
  g_free (cssparse->region_scroll);
  g_free (cssparse->cue_align);
  g_free (cssparse->line);

  /* Reset fields to initial state */
  cssparse->current_cue_id = NULL;
  cssparse->font_family = NULL;
  cssparse->color = 0;
  cssparse->background_color = 0;
  cssparse->font_size = 0;
  cssparse->font_size_unit = CSS_UNIT_PX;
  cssparse->text_indent = 0;
  cssparse->text_indent_unit = CSS_UNIT_PX;
  cssparse->font_weight = CSS_FONT_WEIGHT_NORMAL;
  cssparse->align = NULL;
  cssparse->position = NULL;
  cssparse->area = NULL;
  cssparse->padding = 0;
  cssparse->padding_unit = CSS_UNIT_PX;
  cssparse->border = NULL;
  cssparse->region_width = 100.0;
  cssparse->region_lines = 3;
  cssparse->regionanchor_x = 0.0;
  cssparse->regionanchor_y = 0.0;
  cssparse->viewportanchor_x = 0.0;
  cssparse->viewportanchor_y = 0.0;
  cssparse->region_scroll = g_strdup ("none");
  cssparse->cue_align = NULL;
  cssparse->line = NULL;
  cssparse->video_width = 1920;
  cssparse->video_height = 1080;

  GST_CAT_DEBUG (GST_CAT_DEFAULT, "GstCssParse reinitialized");
}

void
gst_cssparse_set_cue_id (GstCssParse * cssparse, const gchar * cue_id)
{
  g_return_if_fail (cssparse != NULL);

  g_free (cssparse->current_cue_id);
  cssparse->current_cue_id = cue_id ? g_strdup (cue_id) : NULL;
  GST_CAT_DEBUG (GST_CAT_DEFAULT, "Set current_cue_id to '%s'",
      GST_STR_NULL (cssparse->current_cue_id));
}

/* Parse CSS data */
css_error
gst_cssparse_parse (GstCssParse * cssparse, const gchar * css_data)
{
  if (!cssparse->stylesheet || !cssparse->select_ctx) {
    GST_CAT_WARNING (GST_CAT_DEFAULT,
        "No stylesheet or selection context initialized");
    return CSS_INVALID;
  }

  if (css_data && css_data[0] != '\0') {
    GST_CAT_LOG (GST_CAT_DEFAULT, "Parsing CSS data (length: %zu): '%.*s'",
        strlen (css_data), (int) MIN (strlen (css_data), 200), css_data);

    /* Preprocess CSS only if necessary */
    gchar *processed_css;
    if (strstr (css_data, "::cue") || strstr (css_data, "\\(#")) {
      GST_CAT_DEBUG (GST_CAT_DEFAULT,
          "Preprocessing CSS for ::cue or escaped IDs");
      processed_css = g_strdup (css_data);
      gchar *temp_css;
      GError *error = NULL;

      temp_css = processed_css;
      processed_css = replace_string (temp_css, "::cue", "cue");
      GST_LOG ("CSS after ::cue replacement: '%s'", processed_css);
      g_free (temp_css);

      temp_css = processed_css;
      GRegex *regex = g_regex_new ("\\(#([^)]+)\\)", G_REGEX_DEFAULT,
          G_REGEX_MATCH_DEFAULT, &error);
      if (!regex) {
        GST_CAT_WARNING (GST_CAT_DEFAULT, "Failed to create regex: %s",
            error->message);
        g_error_free (error);
        processed_css = g_strdup (temp_css);
      } else {
        processed_css = g_regex_replace (regex, temp_css, -1, 0, "#\\1",
            G_REGEX_DEFAULT, &error);
        GST_LOG ("CSS after ID regex replacement: '%s'", processed_css);
        g_regex_unref (regex);
        if (!processed_css) {
          GST_CAT_WARNING (GST_CAT_DEFAULT, "Regex replacement failed: %s",
              error->message);
          g_error_free (error);
          processed_css = g_strdup (temp_css);
        }
      }
      g_free (temp_css);
    } else {
      GST_CAT_DEBUG (GST_CAT_DEFAULT, "No preprocessing needed for CSS");
      processed_css = g_strdup (css_data);
    }

    GST_CAT_LOG (GST_CAT_DEFAULT, "Processed CSS: '%s'", processed_css);

    size_t data_len = strlen (processed_css);
    char *css_copy = g_strndup (processed_css, data_len);
    GST_CAT_LOG (GST_CAT_DEFAULT, "CSS copy created, length: %zu", data_len);

    css_error code = css_stylesheet_append_data (cssparse->stylesheet,
        (const uint8_t *) css_copy,
        data_len);
    g_free (css_copy);
    g_free (processed_css);

    if (code == CSS_OK || code == CSS_NEEDDATA) {
      GST_CAT_LOG (GST_CAT_DEFAULT,
          "Appending CSS data returned %d, finalizing", code);
      code = css_stylesheet_data_done (cssparse->stylesheet);
      GST_CAT_DEBUG (GST_CAT_DEFAULT, "Parsed WebVTT CSS: %s",
          code == CSS_OK ? "success" : "failed");
      if (code != CSS_OK) {
        GST_CAT_WARNING (GST_CAT_DEFAULT, "Failed to finalize CSS data: %d",
            code);
        return code;
      }
    } else {
      GST_CAT_WARNING (GST_CAT_DEFAULT, "Failed to append CSS: %d", code);
      if (code == CSS_NEEDDATA) {
        GST_CAT_ERROR (GST_CAT_DEFAULT,
            "libcss requires more data to parse CSS");
      }
      return code;
    }
  }

  css_unit_ctx unit_ctx = {
    .viewport_width = cssparse->video_width,
    .viewport_height = cssparse->video_height
  };

  lwc_string *node_name;
  lwc_intern_string ("cue", 3, &node_name);
  void *node = node_name;

  css_media media = {
    .type = CSS_MEDIA_SCREEN
  };

  css_select_results *results;
  GST_CAT_DEBUG (GST_CAT_DEFAULT, "Selecting style for cue ID: %s",
      GST_STR_NULL (cssparse->current_cue_id));
  css_error code =
      css_select_style (cssparse->select_ctx, node, &unit_ctx, &media, NULL,
      &gst_cssparse_select_handler, cssparse, &results);
  if (code == CSS_OK && results->styles[CSS_PSEUDO_ELEMENT_NONE]) {
    css_computed_style *style = results->styles[CSS_PSEUDO_ELEMENT_NONE];
    GST_CAT_LOG (GST_CAT_DEFAULT,
        "Style selected for cue ID: %s, populating GstCssParse struct",
        GST_STR_NULL (cssparse->current_cue_id));

    // Extract font-size with logging
    css_fixed font_size;
    css_unit font_size_unit;
    uint8_t font_size_type =
        css_computed_font_size (style, &font_size, &font_size_unit);
    if (font_size_type == CSS_FONT_SIZE_DIMENSION && font_size > 0) {
      cssparse->font_size = font_size;
      cssparse->font_size_unit = font_size_unit;
      GST_CAT_DEBUG (GST_CAT_DEFAULT, "Parsed font size: %f %s",
          (float) font_size / (1 << 10),
          font_size_unit == CSS_UNIT_PX ? "px" : "unknown");
    } else {
      cssparse->font_size = 16 << 10;   // Default to 16px
      cssparse->font_size_unit = CSS_UNIT_PX;
      GST_CAT_WARNING (GST_CAT_DEFAULT,
          "No valid font-size for cue ID %s, defaulting to 16px",
          GST_STR_NULL (cssparse->current_cue_id));
    }

    // Extract text-align with logging
    g_free (cssparse->align);
    cssparse->align = NULL;
    uint8_t align_type = css_computed_text_align (style);
    if (align_type == CSS_TEXT_ALIGN_LEFT) {
      cssparse->align = g_strdup ("left");
      GST_CAT_DEBUG (GST_CAT_DEFAULT, "Text align: left");
    } else if (align_type == CSS_TEXT_ALIGN_RIGHT) {
      cssparse->align = g_strdup ("right");
      GST_CAT_DEBUG (GST_CAT_DEFAULT, "Text align: right");
    } else if (align_type == CSS_TEXT_ALIGN_CENTER) {
      cssparse->align = g_strdup ("center");
      GST_CAT_DEBUG (GST_CAT_DEFAULT, "Text align: center");
    } else {
      GST_CAT_WARNING (GST_CAT_DEFAULT,
          "No text-align for cue ID %s, defaulting to NULL",
          GST_STR_NULL (cssparse->current_cue_id));
    }

    /* Extract text-indent */
    css_fixed indent;
    css_unit indent_unit;
    uint8_t indent_type =
        css_computed_text_indent (style, &indent, &indent_unit);
    if (indent_type == CSS_TEXT_INDENT_SET) {
      cssparse->text_indent = indent;
      cssparse->text_indent_unit = indent_unit;
      GST_CAT_DEBUG (GST_CAT_DEFAULT, "Text indent: %f %s",
          (float) indent / (1 << 10),
          indent_unit == CSS_UNIT_PX ? "px" : "unknown");
    } else {
      cssparse->text_indent = 0;
      cssparse->text_indent_unit = CSS_UNIT_PX;
      GST_CAT_DEBUG (GST_CAT_DEFAULT, "No text-indent set, defaulting to 0px");
    }

    /* Extract color */
    css_color color;
    uint8_t color_type = css_computed_color (style, &color);
    if (color_type == CSS_COLOR_COLOR) {
      cssparse->color = color;
      GST_CAT_DEBUG (GST_CAT_DEFAULT, "Color: 0x%08x", color);
    } else {
      cssparse->color = 0x00000000;
      GST_CAT_DEBUG (GST_CAT_DEFAULT, "No color set, defaulting to black");
    }

    /* Extract background-color */
    css_color bg_color;
    uint8_t bg_color_type = css_computed_background_color (style, &bg_color);
    if (bg_color_type == CSS_BACKGROUND_COLOR_COLOR) {
      cssparse->background_color = bg_color;
      GST_CAT_DEBUG (GST_CAT_DEFAULT, "Background color: 0x%08x", bg_color);
    } else {
      cssparse->background_color = 0x00000000;
      GST_CAT_DEBUG (GST_CAT_DEFAULT,
          "No background-color set, defaulting to transparent");
    }

    /* Log selected properties for debugging */
    GST_LOG ("Selected color: 0x%08x (type=%d)", color, color_type);
    GST_LOG ("Selected font-size: %f %s (type=%d)",
        (float) font_size / (1 << 10),
        font_size_unit == CSS_UNIT_PX ? "px" : "unknown", font_size_type);

    /* Extract font-family */
    lwc_string **font_families;
    uint8_t font_family_type = css_computed_font_family (style, &font_families);
    if (cssparse->font_family) {
      lwc_string_unref (cssparse->font_family);
      cssparse->font_family = NULL;
    }
    if (font_families && font_families[0]) {
      cssparse->font_family = lwc_string_ref (font_families[0]);
      GST_CAT_DEBUG (GST_CAT_DEFAULT, "Font family: %s",
          lwc_string_data (font_families[0]));
    } else if (font_family_type == CSS_FONT_FAMILY_SANS_SERIF) {
      lwc_intern_string ("sans-serif", 10, &cssparse->font_family);
      GST_CAT_DEBUG (GST_CAT_DEFAULT, "Font family: sans-serif");
    } else if (font_family_type == CSS_FONT_FAMILY_SERIF) {
      lwc_intern_string ("serif", 5, &cssparse->font_family);
      GST_CAT_DEBUG (GST_CAT_DEFAULT, "Font family: serif");
    } else if (font_family_type == CSS_FONT_FAMILY_MONOSPACE) {
      lwc_intern_string ("monospace", 9, &cssparse->font_family);
      GST_CAT_DEBUG (GST_CAT_DEFAULT, "Font family: monospace");
    } else {
      lwc_intern_string ("sans-serif", 10, &cssparse->font_family);
      GST_CAT_DEBUG (GST_CAT_DEFAULT,
          "No font-family set, defaulting to sans-serif");
    }

    /* Extract font-weight */
    uint8_t font_weight_type = css_computed_font_weight (style);
    if (font_weight_type == CSS_FONT_WEIGHT_BOLD) {
      cssparse->font_weight = CSS_FONT_WEIGHT_BOLD;
      GST_CAT_DEBUG (GST_CAT_DEFAULT, "Font weight: bold");
    } else if (font_weight_type == CSS_FONT_WEIGHT_NORMAL) {
      cssparse->font_weight = CSS_FONT_WEIGHT_NORMAL;
      GST_CAT_DEBUG (GST_CAT_DEFAULT, "Font weight: normal");
    } else {
      cssparse->font_weight = CSS_FONT_WEIGHT_NORMAL;
      GST_CAT_DEBUG (GST_CAT_DEFAULT,
          "No font-weight set, defaulting to normal");
    }

    /* Position (not supported by libcss; stubbed out) */
    g_free (cssparse->position);
    cssparse->position = NULL;
    GST_CAT_DEBUG (GST_CAT_DEFAULT,
        "Position not supported by libcss, defaulting to NULL");

    /* Extract area (width and height) */
    g_free (cssparse->area);
    cssparse->area = NULL;
    css_fixed width, height;
    css_unit width_unit, height_unit;
    uint8_t width_type = css_computed_width (style, &width, &width_unit);
    uint8_t height_type = css_computed_height (style, &height, &height_unit);
    if (width_type == CSS_WIDTH_SET && height_type == CSS_HEIGHT_SET &&
        width_unit == CSS_UNIT_PCT && height_unit == CSS_UNIT_PCT) {
      cssparse->area = g_strdup_printf ("%.1f%%,%.1f%%",
          (float) width / (1 << 10), (float) height / (1 << 10));
      GST_CAT_DEBUG (GST_CAT_DEFAULT, "Area: %s", cssparse->area);
    } else {
      GST_CAT_DEBUG (GST_CAT_DEFAULT,
          "No area (width/height) set, defaulting to NULL");
    }

    /* Extract padding */
    css_fixed padding;
    css_unit padding_unit;
    uint8_t padding_type =
        css_computed_padding_top (style, &padding, &padding_unit);
    GST_CAT_DEBUG (GST_CAT_DEFAULT, "Padding type: %d, unit: %d, value: %f",
        padding_type, padding_unit, (float) padding / (1 << 10));
    if (padding_type == CSS_PADDING_SET && padding_unit == CSS_UNIT_PX
        && padding > 0) {
      cssparse->padding = padding;
      cssparse->padding_unit = padding_unit;
      GST_CAT_DEBUG (GST_CAT_DEFAULT, "Padding set: %f px",
          (float) padding / (1 << 10));
    } else {
      cssparse->padding = 0;
      cssparse->padding_unit = CSS_UNIT_PX;
      GST_CAT_DEBUG (GST_CAT_DEFAULT,
          "No valid padding set, defaulting to 0px");
    }

    /* Extract border */
    g_free (cssparse->border);
    cssparse->border = NULL;
    css_fixed border_width;
    css_unit border_width_unit;
    css_color border_color;
    uint8_t border_style = css_computed_border_top_style (style);
    uint8_t border_width_type =
        css_computed_border_top_width (style, &border_width,
        &border_width_unit);
    uint8_t border_color_type =
        css_computed_border_top_color (style, &border_color);
    if (border_width_type == CSS_BORDER_WIDTH_WIDTH
        && border_style == CSS_BORDER_STYLE_SOLID
        && border_color_type == CSS_COLOR_COLOR
        && border_width_unit == CSS_UNIT_PX) {
      guint32 a = (border_color >> 24) & 0xff;
      guint32 r = (border_color >> 16) & 0xff;
      guint32 g = (border_color >> 8) & 0xff;
      guint32 b = (border_color >> 0) & 0xff;
      cssparse->border = g_strdup_printf ("%.1fpx solid #%02X%02X%02X%02X",
          (float) border_width / (1 << 10), r, g, b, a);
      GST_CAT_DEBUG (GST_CAT_DEFAULT, "Border: %s", cssparse->border);
    } else {
      GST_CAT_DEBUG (GST_CAT_DEFAULT, "No border set, defaulting to NULL");
    }

    css_select_results_destroy (results);
    GST_CAT_DEBUG (GST_CAT_DEFAULT,
        "Ignoring unsupported CSS properties (e.g., border-radius)");
  } else {
    GST_CAT_WARNING (GST_CAT_DEFAULT,
        "Failed to select style for cue ID: %s, code: %d",
        GST_STR_NULL (cssparse->current_cue_id), code);
    cssparse->text_indent = 0;
    cssparse->text_indent_unit = CSS_UNIT_PX;
    cssparse->color = 0x00000000;
    cssparse->background_color = 0x00000000;
    cssparse->font_size = 16 << 10;
    cssparse->font_size_unit = CSS_UNIT_PX;
    if (cssparse->font_family) {
      lwc_string_unref (cssparse->font_family);
    }
    lwc_intern_string ("sans-serif", 10, &cssparse->font_family);
    cssparse->font_weight = CSS_FONT_WEIGHT_NORMAL;
    g_free (cssparse->align);
    cssparse->align = NULL;
    g_free (cssparse->position);
    cssparse->position = NULL;
    g_free (cssparse->area);
    cssparse->area = NULL;
    cssparse->padding = 0;
    cssparse->padding_unit = CSS_UNIT_PX;
    g_free (cssparse->border);
    cssparse->border = NULL;
  }

  lwc_string_unref (node_name);
  GST_CAT_DEBUG (GST_CAT_DEFAULT, "Exiting gst_cssparse_parse");

  g_free (cssparse->current_cue_id);
  cssparse->current_cue_id = NULL;
  GST_CAT_DEBUG (GST_CAT_DEFAULT, "Cleared current_cue_id after styling");

  return code;
}

/* Helper function to process a libxml2 node and append to markup */
static void
process_node (GstCssParse * cssparse, xmlNodePtr node, GString * markup)
{
  xmlNodePtr child;
  GString *span_attrs = NULL;
  gboolean has_styles = FALSE;

  if (node->type == XML_TEXT_NODE) {
    /* Append text content, escaping it for Pango */
    xmlChar *content = xmlNodeGetContent (node);
    if (content) {
      gchar *escaped = g_markup_escape_text ((const gchar *) content, -1);
      g_string_append (markup, escaped);
      GST_CAT_DEBUG (GST_CAT_DEFAULT, "Appended text node: '%s'", escaped);
      g_free (escaped);
      xmlFree (content);
    }
    return;
  }

  if (node->type == XML_ELEMENT_NODE) {
    /* Handle <c.classname> tags (e.g., c.normalSubtitle1, c.parent.child) */
    const xmlChar *tag_name = node->name;
    if (xmlStrncmp (tag_name, (const xmlChar *) "c", 1) == 0) {
      /* Extract class name from tag (e.g., c.normalSubtitle1 -> normalSubtitle1) */
      const char *class_data = (const char *) tag_name;
      if (xmlStrlen (tag_name) > 2 && tag_name[1] == '.') {
        class_data += 2;        /* Skip "c." */
        /* Split class names on dots (e.g., parent.child -> parent, child) */
        gchar **class_list = g_strsplit (class_data, ".", -1);
        span_attrs = g_string_new (" ");
        has_styles = TRUE;

        /* Track applied attributes to avoid duplicates */
        GHashTable *applied_attrs =
            g_hash_table_new_full (g_str_hash, g_str_equal, g_free, NULL);

        /* Reference line height (5.33% of viewport height) */
        gfloat ref_line_height = 0.0533 * cssparse->video_height;
        gfloat max_font_size = ref_line_height * 0.3;   // Cap at 30% of line height

        for (int i = g_strv_length (class_list) - 1; i >= 0; i--) {
          if (class_list[i][0] == '\0')
            continue;
          /* Create node_name as "class:<classname>" */
          gchar *node_str = g_strdup_printf ("class:%s", class_list[i]);
          lwc_string *node_name;
          lwc_error lwc_err =
              lwc_intern_string (node_str, strlen (node_str), &node_name);
          g_free (node_str);
          if (lwc_err != lwc_error_ok) {
            GST_CAT_WARNING (GST_CAT_DEFAULT,
                "Failed to intern class name '%s': %d", class_list[i], lwc_err);
            continue;
          }

          css_select_results *results;
          css_media media = {.type = CSS_MEDIA_SCREEN };
          css_unit_ctx unit_ctx = {.viewport_width =
                cssparse->video_width,.viewport_height = cssparse->video_height
          };

          GST_CAT_DEBUG (GST_CAT_DEFAULT, "Selecting style for class '%s'",
              class_list[i]);
          css_error code =
              css_select_style (cssparse->select_ctx, node_name, &unit_ctx,
              &media, NULL, &gst_cssparse_select_handler, cssparse, &results);

          if (code == CSS_OK && results
              && results->styles[CSS_PSEUDO_ELEMENT_NONE]) {
            css_computed_style *style =
                results->styles[CSS_PSEUDO_ELEMENT_NONE];

            /* Map CSS properties to Pango attributes */
            css_color color;
            if (css_computed_color (style, &color) == CSS_COLOR_COLOR
                && color != 0) {
              if (!g_hash_table_contains (applied_attrs, "foreground")) {
                guint32 a = (color >> 24) & 0xff;
                guint32 r = (color >> 16) & 0xff;
                guint32 g = (color >> 8) & 0xff;
                guint32 b = (color >> 0) & 0xff;
                g_string_append_printf (span_attrs,
                    "foreground=\"#%02X%02X%02X%02X\" ", r, g, b, a);
                g_hash_table_insert (applied_attrs, g_strdup ("foreground"),
                    NULL);
                GST_CAT_DEBUG (GST_CAT_DEFAULT,
                    "Applied color: #%02X%02X%02X%02X for class '%s' (raw: 0x%08x)",
                    r, g, b, a, class_list[i], color);
              }
            }

            css_color bg_color;
            if (css_computed_background_color (style,
                    &bg_color) == CSS_BACKGROUND_COLOR_COLOR && bg_color != 0) {
              if (!g_hash_table_contains (applied_attrs, "background")) {
                guint32 a = (bg_color >> 24) & 0xff;
                guint32 r = (bg_color >> 16) & 0xff;
                guint32 g = (bg_color >> 8) & 0xff;
                guint32 b = (bg_color >> 0) & 0xff;
                g_string_append_printf (span_attrs,
                    "background=\"#%02X%02X%02X%02X\" ", r, g, b, a);
                g_hash_table_insert (applied_attrs, g_strdup ("background"),
                    NULL);
                GST_CAT_DEBUG (GST_CAT_DEFAULT,
                    "Applied background: #%02X%02X%02X%02X for class '%s' (raw: 0x%08x)",
                    r, g, b, a, class_list[i], bg_color);
              }
            }

            css_fixed font_size;
            css_unit font_size_unit;
            if (css_computed_font_size (style, &font_size,
                    &font_size_unit) == CSS_FONT_SIZE_DIMENSION
                && font_size > 0) {
              if (!g_hash_table_contains (applied_attrs, "size")) {
                gfloat size = (gfloat) font_size / (1 << 10);
                if (font_size_unit == CSS_UNIT_PX) {
                  size = MIN (size, max_font_size);     // Cap at ~28.8px
                } else if (font_size_unit == CSS_UNIT_PCT) {
                  size = (size / 100.0) * ref_line_height;      // Scale % relative to line height
                  size = MIN (size, max_font_size);
                } else if (font_size_unit == CSS_UNIT_EM) {
                  size *= 16.0; // Assume base font size of 16px
                  size = MIN (size, max_font_size);
                }
                g_string_append_printf (span_attrs, "size=\"%d\" ",
                    (int) (size * 1024));
                g_hash_table_insert (applied_attrs, g_strdup ("size"), NULL);
                GST_CAT_DEBUG (GST_CAT_DEFAULT,
                    "Applied scaled font size: %.1fpx for class '%s'", size,
                    class_list[i]);
              }
            } else if (!g_hash_table_contains (applied_attrs, "size")) {
              /* Apply default font size if none specified */
              gfloat size = 16.0;
              g_string_append_printf (span_attrs, "size=\"%d\" ",
                  (int) (size * 1024));
              g_hash_table_insert (applied_attrs, g_strdup ("size"), NULL);
              GST_CAT_DEBUG (GST_CAT_DEFAULT,
                  "Applied default font size: %.1fpx for class '%s'", size,
                  class_list[i]);
            }

            uint8_t font_weight = css_computed_font_weight (style);
            if (font_weight == CSS_FONT_WEIGHT_BOLD) {
              if (!g_hash_table_contains (applied_attrs, "weight")) {
                g_string_append (span_attrs, "weight=\"bold\" ");
                g_hash_table_insert (applied_attrs, g_strdup ("weight"), NULL);
                GST_CAT_DEBUG (GST_CAT_DEFAULT,
                    "Applied bold weight for class '%s'", class_list[i]);
              }
            }

            lwc_string **font_families;
            css_computed_font_family (style, &font_families);
            if (font_families && font_families[0]) {
              if (!g_hash_table_contains (applied_attrs, "font")) {
                g_string_append_printf (span_attrs, "font=\"%s\" ",
                    lwc_string_data (font_families[0]));
                g_hash_table_insert (applied_attrs, g_strdup ("font"), NULL);
                GST_CAT_DEBUG (GST_CAT_DEFAULT,
                    "Applied font family: %s for class '%s'",
                    lwc_string_data (font_families[0]), class_list[i]);
              }
            }

            css_select_results_destroy (results);
          } else {
            GST_CAT_WARNING (GST_CAT_DEFAULT,
                "Failed to select style for class '%s', code: %d",
                class_list[i], code);
          }
          lwc_string_unref (node_name);
        }
        g_strfreev (class_list);
        g_hash_table_destroy (applied_attrs);
      }
    }
  }

  /* Process child nodes */
  if (has_styles) {
    g_string_append (markup, "<span");
    g_string_append (markup, span_attrs->str);
    g_string_append_c (markup, '>');
  }

  for (child = node->children; child; child = child->next) {
    process_node (cssparse, child, markup);
  }

  if (has_styles) {
    g_string_append (markup, "</span>");
    g_string_free (span_attrs, TRUE);
  }
}






/* Convert parsed XML content to Pango markup */
gchar *
gst_cssparse_to_pango_markup (GstCssParse * cssparse, const char *text)
{
  if (!cssparse || !text || !cssparse->select_ctx) {
    GST_CAT_WARNING (GST_CAT_DEFAULT,
        "Invalid input: cssparse=%p, text=%s, select_ctx=%p", cssparse,
        text ? text : "<null>", cssparse ? cssparse->select_ctx : NULL);
    return g_strdup (text ? text : "");
  }

  GST_LOG ("Processing text: '%s'", text);

  /* Wrap text in a root element for parsing */
  char *wrapped_text = g_strdup_printf ("<root>%s</root>", text);
  xmlDocPtr doc =
      xmlReadMemory (wrapped_text, strlen (wrapped_text), NULL, "UTF-8",
      XML_PARSE_RECOVER | XML_PARSE_NOERROR | XML_PARSE_NOWARNING |
      XML_PARSE_NONET);
  g_free (wrapped_text);

  if (!doc) {
    GST_CAT_WARNING (GST_CAT_DEFAULT, "Failed to parse text with libxml2");
    return g_strdup (text);
  }

  GString *markup = g_string_new (NULL);

  /* Determine if WebVTT comment is needed */
  gboolean needs_vtt_comment = FALSE;
  gboolean has_cue_specific_padding = (cssparse->padding != 0
      && cssparse->padding_unit == CSS_UNIT_PX
      && cssparse->current_cue_id != NULL && *cssparse->current_cue_id);
  if (cssparse->align && *cssparse->align) {
    GST_LOG ("WebVTT comment needed due to CSS align: '%s'", cssparse->align);
    needs_vtt_comment = TRUE;
  } else if (cssparse->cue_align && *cssparse->cue_align) {
    GST_LOG ("WebVTT comment needed due to WebVTT cue align: '%s'",
        cssparse->cue_align);
    needs_vtt_comment = TRUE;
  } else if (cssparse->position && *cssparse->position) {
    GST_LOG ("WebVTT comment needed due to position: '%s'", cssparse->position);
    needs_vtt_comment = TRUE;
  } else if (cssparse->line && *cssparse->line) {
    GST_LOG ("WebVTT comment needed due to line: '%s'", cssparse->line);
    needs_vtt_comment = TRUE;
  } else if (has_cue_specific_padding) {
    GST_LOG ("WebVTT comment needed due to cue-specific padding: %dpx",
        (int) ((float) cssparse->padding / 1024));
    needs_vtt_comment = TRUE;
  } else {
    GST_LOG
        ("No explicit alignment, position, or cue-specific padding; skipping WebVTT comment");
  }

  /* Add WebVTT comment for positioning only if needed */
  if (needs_vtt_comment) {
    GString *vtt_comment = g_string_new ("<!--vtt");
    g_string_append_printf (vtt_comment, " width=\"%.1f%%\"",
        cssparse->region_width);
    g_string_append_printf (vtt_comment, " lines=\"%d\"",
        cssparse->region_lines);
    g_string_append_printf (vtt_comment, " regionanchor=\"%.1f%%,%.1f%%\"",
        cssparse->regionanchor_x, cssparse->regionanchor_y);

    gfloat viewport_x = 50.0;   // Default center
    gfloat viewport_y = 90.0;   // Default bottom
    const char *align_value = "center";

    /* Prioritize CSS text-align, fall back to WebVTT cue align */
    if (cssparse->align && *cssparse->align) {
      align_value = cssparse->align;
      GST_LOG ("Using CSS text-align: '%s'", align_value);
    } else if (cssparse->cue_align && *cssparse->cue_align) {
      align_value = cssparse->cue_align;
      GST_LOG ("Falling back to WebVTT cue align: '%s'", align_value);
    }

    /* Map alignment to viewport_x */
    if (g_strcmp0 (align_value, "right") == 0
        || g_strcmp0 (align_value, "end") == 0) {
      viewport_x = 100.0;       // Right edge
    } else if (g_strcmp0 (align_value, "left") == 0
        || g_strcmp0 (align_value, "start") == 0) {
      viewport_x = 0.0;         // Left edge
    } else if (g_strcmp0 (align_value, "center") == 0
        || g_strcmp0 (align_value, "middle") == 0) {
      viewport_x = 50.0;        // Center
    }

    /* Override viewport_x with explicit position if provided */
    if (cssparse->position && *cssparse->position) {
      char *endptr;
      viewport_x = g_ascii_strtod (cssparse->position, &endptr);
      if (*endptr == '%') {
        GST_LOG ("Parsed position: %.1f%%", viewport_x);
      } else {
        GST_WARNING
            ("Invalid position format: '%s', using align-based viewport_x: %.1f%%",
            cssparse->position, viewport_x);
      }
    }

    /* Override viewport_y with explicit line if provided */
    if (cssparse->line && *cssparse->line) {
      char *endptr;
      viewport_y = g_ascii_strtod (cssparse->line, &endptr);
      if (*endptr == '%') {
        GST_LOG ("Parsed line: %.1f%%", viewport_y);
      } else {
        GST_WARNING
            ("Invalid line format: '%s', using default viewport_y: %.1f%%",
            cssparse->line, viewport_y);
      }
    }

    GST_DEBUG ("Final viewport anchor: x=%.1f%%, y=%.1f%%, align='%s'",
        viewport_x, viewport_y, align_value);
    g_string_append_printf (vtt_comment, " viewportanchor=\"%.1f%%,%.1f%%\"",
        viewport_x, viewport_y);

    if (cssparse->region_scroll && *cssparse->region_scroll) {
      g_string_append_printf (vtt_comment, " scroll=\"%s\"",
          cssparse->region_scroll);
    }
    g_string_append_printf (vtt_comment, " align=\"%s\"", align_value);
    g_string_append_printf (vtt_comment, " cue_align=\"%s\"", align_value);
    if (cssparse->position && *cssparse->position) {
      g_string_append_printf (vtt_comment, " position=\"%s\"",
          cssparse->position);
    }
    if (cssparse->area && *cssparse->area) {
      g_string_append_printf (vtt_comment, " area=\"%s\"", cssparse->area);
    }
    if (has_cue_specific_padding) {
      int padding = (int) ((float) cssparse->padding / 1024);
      g_string_append_printf (vtt_comment, " padding=\"%dpx\"", padding);
    }
    g_string_append (vtt_comment, "-->");
    g_string_append (markup, vtt_comment->str);
    GST_LOG ("Added WebVTT comment: '%s'", vtt_comment->str);
    g_string_free (vtt_comment, TRUE);
  }

  /* Apply global ::cue styles */
  GString *span_attrs = g_string_new (" ");
  gboolean has_styles = FALSE;

  /* Track applied attributes */
  GHashTable *applied_attrs =
      g_hash_table_new_full (g_str_hash, g_str_equal, g_free, NULL);

  /* Reference line height (5.33% of viewport height) */
  gfloat ref_line_height = 0.0533 * cssparse->video_height;
  gfloat max_font_size = ref_line_height * 0.3; /* Cap at 30% of line height */

  /* Apply color */
  if (cssparse->color != 0) {
    guint32 a = (cssparse->color >> 24) & 0xff;
    guint32 r = (cssparse->color >> 16) & 0xff;
    guint32 g = (cssparse->color >> 8) & 0xff;
    guint32 b = (cssparse->color >> 0) & 0xff;
    g_string_append_printf (span_attrs, "foreground=\"#%02x%02x%02x%02x\" ", r,
        g, b, a);
    has_styles = TRUE;
    g_hash_table_insert (applied_attrs, g_strdup ("foreground"), NULL);
    GST_CAT_DEBUG (GST_CAT_DEFAULT, "Applied ::cue color: #%02x%02x%02x%02x", r,
        g, b, a);
  }

  /* Apply background color */
  if (cssparse->background_color != 0) {
    guint32 a = (cssparse->background_color >> 24) & 0xff;
    guint32 r = (cssparse->background_color >> 16) & 0xff;
    guint32 g = (cssparse->background_color >> 8) & 0xff;
    guint32 b = (cssparse->background_color >> 0) & 0xff;
    g_string_append_printf (span_attrs, "background=\"#%02x%02x%02x%02x\" ", r,
        g, b, a);
    has_styles = TRUE;
    g_hash_table_insert (applied_attrs, g_strdup ("background"), NULL);
    GST_CAT_DEBUG (GST_CAT_DEFAULT,
        "Applied ::cue background: #%02x%02x%02x%02x", r, g, b, a);
  }

  /* Apply font size with capping */
  if (cssparse->font_size > 0) {
    gfloat size = (gfloat) cssparse->font_size / 1024;  /* 10-bit fixed-point */
    if (cssparse->font_size_unit == CSS_UNIT_PX) {
      size = MIN (size, max_font_size);
    } else if (cssparse->font_size_unit == CSS_UNIT_PCT) {
      size = (size / 100.0) * ref_line_height;
      size = MIN (size, max_font_size);
    } else if (cssparse->font_size_unit == CSS_UNIT_EM) {
      size *= 16.0;
      size = MIN (size, max_font_size);
    }
    g_string_append_printf (span_attrs, "size=\"%d\" ", (int) (size * 1024));
    has_styles = TRUE;
    g_hash_table_insert (applied_attrs, g_strdup ("size"), NULL);
    GST_CAT_DEBUG (GST_CAT_DEFAULT, "Applied capped font size: %.1fpx", size);
  } else {
    gfloat size = 16.0;
    g_string_append_printf (span_attrs, "size=\"%d\" ", (int) (size * 1024));
    has_styles = TRUE;
    g_hash_table_insert (applied_attrs, g_strdup ("size"), NULL);
    GST_CAT_DEBUG (GST_CAT_DEFAULT, "Applied default font size: %.1fpx", size);
  }

  /* Apply font weight */
  if (cssparse->font_weight == CSS_FONT_WEIGHT_BOLD) {
    g_string_append (span_attrs, "weight=\"bold\" ");
    has_styles = TRUE;
    g_hash_table_insert (applied_attrs, g_strdup ("weight"), NULL);
    GST_CAT_DEBUG (GST_CAT_DEFAULT, "Applied ::cue bold weight");
  }

  /* Apply font family */
  if (cssparse->font_family) {
    g_string_append_printf (span_attrs, "font=\"%s\" ",
        lwc_string_data (cssparse->font_family));
    has_styles = TRUE;
    g_hash_table_insert (applied_attrs, g_strdup ("font"), NULL);
    GST_CAT_DEBUG (GST_CAT_DEFAULT, "Applied ::cue font family: %s",
        lwc_string_data (cssparse->font_family));
  }

  /* Apply padding as rise, only if cue-specific */
  if (has_cue_specific_padding) {
    int padding = (int) ((float) cssparse->padding / 1024);
    g_string_append_printf (span_attrs, "rise=\"%d\" ", padding * 1024);
    has_styles = TRUE;
    g_hash_table_insert (applied_attrs, g_strdup ("rise"), NULL);
    GST_CAT_DEBUG (GST_CAT_DEFAULT, "Applied ::cue padding: %dpx", padding);
  }

  /* Process the document */
  xmlNodePtr root = xmlDocGetRootElement (doc);
  if (root) {
    if (has_styles) {
      g_string_append (markup, "<span");
      g_string_append (markup, span_attrs->str);
      g_string_append_c (markup, '>');
    }
    process_node (cssparse, root, markup);
    if (has_styles) {
      g_string_append (markup, "</span>");
    }
  } else {
    GST_CAT_WARNING (GST_CAT_DEFAULT, "No root element in parsed document");
    g_string_append (markup, text);
  }

  g_string_free (span_attrs, TRUE);
  g_hash_table_destroy (applied_attrs);
  xmlFreeDoc (doc);
  xmlCleanupParser ();

  /* Validate Pango markup */
  GError *error = NULL;
  PangoAttrList *attr_list = NULL;
  char *parsed_text = NULL;
  if (!pango_parse_markup (markup->str, -1, 0, &attr_list, &parsed_text, NULL,
          &error)) {
    GST_CAT_WARNING (GST_CAT_DEFAULT, "Invalid Pango markup: %s (input: %s)",
        error->message, markup->str);
    g_error_free (error);
    g_string_free (markup, TRUE);
    return g_strdup (text);
  } else {
    GST_CAT_DEBUG (GST_CAT_DEFAULT, "Valid Pango markup: %s", markup->str);
  }
  if (attr_list) {
    pango_attr_list_unref (attr_list);
  }
  g_free (parsed_text);

  GST_LOG ("Generated Pango markup: '%s'", markup->str);
  return g_string_free (markup, FALSE);
}









void
gst_cssparse_free (GstCssParse * cssparse)
{
  if (cssparse->stylesheet) {
    css_stylesheet_destroy (cssparse->stylesheet);
    cssparse->stylesheet = NULL;
    GST_CAT_DEBUG (GST_CAT_DEFAULT, "CSS stylesheet destroyed");
  }
  if (cssparse->select_ctx) {
    css_select_ctx_destroy (cssparse->select_ctx);
    cssparse->select_ctx = NULL;
    GST_CAT_DEBUG (GST_CAT_DEFAULT, "CSS selection context destroyed");
  }
  g_free (cssparse->current_cue_id);
  if (cssparse->font_family) {
    lwc_string_unref (cssparse->font_family);
  }
  g_free (cssparse->align);
  g_free (cssparse->position);
  g_free (cssparse->area);
  g_free (cssparse->border);
  g_free (cssparse->region_scroll);
  g_free (cssparse->cue_align);
  g_free (cssparse->line);
  g_free (cssparse);
}

#endif /* HAVE_LIBCSS */
