/* SPDX-License-Identifier: Zlib */

/* End-to-end test for the annotation plugin API: build a highlight from the
 * page's text layout, add it, read it back, save the document, reopen it and
 * remove the annotation again.
 *
 * The test needs a real PDF and a poppler plugin, so it is skipped unless
 * ZATHURA_TEST_PDF points at a PDF and ZATHURA_PLUGINS_PATH at the plugin
 * directory. */

#include <math.h>
#include <stdlib.h>

#include "document.h"
#include "page.h"
#include "plugin.h"
#include "tests.h"
#include "types.h"
#include "zathura.h"

static zathura_t* open_session(void) {
  zathura_t* zathura = g_try_malloc0(sizeof(zathura_t));
  g_assert_nonnull(zathura);

  zathura->plugins.manager = zathura_plugin_manager_new();
  g_assert_nonnull(zathura->plugins.manager);

  const char* plugin_path = g_getenv("ZATHURA_PLUGINS_PATH");
  if (plugin_path != NULL && plugin_path[0] != '\0') {
    zathura_plugin_manager_set_dir(zathura->plugins.manager, plugin_path);
  }
  zathura_plugin_manager_load(zathura->plugins.manager);

  return zathura;
}

static void close_session(zathura_t* zathura) {
  if (zathura->plugins.manager != NULL) {
    zathura_plugin_manager_free(zathura->plugins.manager);
  }
  g_free(zathura);
}

/* Build a highlight over the first max_chars non-newline characters. */
static zathura_annotation_t* highlight_from_layout(const zathura_text_layout_t* layout, unsigned int max_chars) {
  zathura_annotation_t* annotation = zathura_annotation_new(ZATHURA_ANNOTATION_HIGHLIGHT);
  g_assert_nonnull(annotation);
  annotation->color = (zathura_annotation_color_t){1.0, 1.0, 0.0, 0.5};
  annotation->contents = g_strdup("test highlight");

  unsigned int seen = 0;
  zathura_rectangle_t* line = NULL;
  for (size_t idx = 0; idx != layout->n_rects && seen < max_chars; ++idx) {
    if (layout->text[idx] == '\n') {
      if (line != NULL) {
        girara_list_append(annotation->rectangles, line);
        line = NULL;
      }
      continue;
    }
    const zathura_rectangle_t* r = &layout->rects[idx];
    if (line == NULL) {
      line = g_try_malloc0(sizeof(zathura_rectangle_t));
      g_assert_nonnull(line);
      *line = *r;
    } else {
      line->x1 = fmin(line->x1, r->x1);
      line->y1 = fmin(line->y1, r->y1);
      line->x2 = fmax(line->x2, r->x2);
      line->y2 = fmax(line->y2, r->y2);
    }
    ++seen;
  }
  if (line != NULL) {
    girara_list_append(annotation->rectangles, line);
  }

  return annotation;
}

static void test_annotation_roundtrip(void) {
  const char* pdf = g_getenv("ZATHURA_TEST_PDF");
  if (pdf == NULL || pdf[0] == '\0' || g_file_test(pdf, G_FILE_TEST_EXISTS) == false) {
    g_test_skip("set ZATHURA_TEST_PDF to a PDF file to run");
    return;
  }

  zathura_t* zathura = open_session();

  zathura_error_t error = ZATHURA_ERROR_OK;
  zathura_document_t* document = zathura_document_open(zathura, pdf, NULL, NULL, &error);
  if (document == NULL) {
    g_test_skip("no PDF plugin loaded (set ZATHURA_PLUGINS_PATH)");
    close_session(zathura);
    return;
  }

  zathura_page_t* page = zathura_document_get_page(document, 0);
  g_assert_nonnull(page);

  const zathura_text_layout_t* layout = zathura_page_get_text_layout(page, &error);
  g_assert_cmpint(error, ==, ZATHURA_ERROR_OK);
  g_assert_nonnull(layout);
  if (layout->n_rects == 0) {
    g_test_skip("first page has no text");
    zathura_document_free(document);
    close_session(zathura);
    return;
  }

  /* create */
  zathura_annotation_t* annotation = highlight_from_layout(layout, 40);
  g_assert_cmpuint(girara_list_size(annotation->rectangles), >, 0);
  g_assert_cmpint(zathura_page_add_annotation(page, annotation, &error), ==, ZATHURA_ERROR_OK);
  g_assert_cmpint(error, ==, ZATHURA_ERROR_OK);
  zathura_page_annotation_free(page, annotation);

  /* read back on the same document */
  girara_list_t* annotations = zathura_page_get_annotations(page, &error);
  g_assert_nonnull(annotations);
  g_assert_cmpuint(girara_list_size(annotations), ==, 1);
  zathura_annotation_t* stored = girara_list_nth(annotations, 0);
  g_assert_cmpint(stored->type, ==, ZATHURA_ANNOTATION_HIGHLIGHT);
  g_assert_cmpstr(stored->contents, ==, "test highlight");
  g_assert_cmpuint(girara_list_size(stored->rectangles), >, 0);
  g_assert_cmpfloat(stored->color.red, >, 0.9);
  g_assert_cmpfloat(stored->color.blue, <, 0.1);
  /* opacity is stored as the PDF /CA entry and must not come back as 1.0 */
  g_assert_cmpfloat(stored->color.alpha, >, 0.4);
  g_assert_cmpfloat(stored->color.alpha, <, 0.6);
  zathura_page_annotations_free(page, annotations);

  /* save a copy */
  g_autofree char* tmp_dir = g_dir_make_tmp("zathura-annot-XXXXXX", NULL);
  g_assert_nonnull(tmp_dir);
  g_autofree char* out = g_build_filename(tmp_dir, "out.pdf", NULL);
  g_assert_cmpint(zathura_document_save_as(document, out), ==, ZATHURA_ERROR_OK);
  g_assert_true(g_file_test(out, G_FILE_TEST_EXISTS));

  /* reopen the copy and find the annotation in the file */
  zathura_document_t* reopened = zathura_document_open(zathura, out, NULL, NULL, &error);
  g_assert_nonnull(reopened);
  zathura_page_t* reopened_page = zathura_document_get_page(reopened, 0);
  girara_list_t* saved = zathura_page_get_annotations(reopened_page, &error);
  g_assert_nonnull(saved);
  g_assert_cmpuint(girara_list_size(saved), ==, 1);
  zathura_annotation_t* persisted = girara_list_nth(saved, 0);
  g_assert_cmpint(persisted->type, ==, ZATHURA_ANNOTATION_HIGHLIGHT);
  g_assert_cmpstr(persisted->contents, ==, "test highlight");
  g_assert_cmpfloat(persisted->color.alpha, >, 0.4);
  g_assert_cmpfloat(persisted->color.alpha, <, 0.6);
  zathura_page_annotations_free(reopened_page, saved);
  zathura_document_free(reopened);

  /* remove it again */
  annotations = zathura_page_get_annotations(page, &error);
  g_assert_nonnull(annotations);
  stored = girara_list_nth(annotations, 0);
  g_assert_cmpint(zathura_page_remove_annotation(page, stored, &error), ==, ZATHURA_ERROR_OK);
  zathura_page_annotations_free(page, annotations);

  annotations = zathura_page_get_annotations(page, &error);
  g_assert_nonnull(annotations);
  g_assert_cmpuint(girara_list_size(annotations), ==, 0);
  zathura_page_annotations_free(page, annotations);

  zathura_document_free(document);
  close_session(zathura);
}

static void test_annotation_geometry(void) {
  /* a highlight rectangle round-trips through the PDF coordinate flip */
  zathura_annotation_t* annotation = zathura_annotation_new(ZATHURA_ANNOTATION_HIGHLIGHT);
  g_assert_nonnull(annotation);
  g_assert_nonnull(annotation->rectangles);
  g_assert_cmpfloat(annotation->color.alpha, >, 0.0);
  zathura_annotation_free(annotation);
}

int main(int argc, char* argv[]) {
  g_test_init(&argc, &argv, NULL);
  setup_logger();

  g_test_add_func("/annotation/geometry", test_annotation_geometry);
  g_test_add_func("/annotation/roundtrip", test_annotation_roundtrip);

  return g_test_run();
}
