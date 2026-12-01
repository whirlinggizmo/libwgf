#ifndef WGF_UI_PRIV_H
#define WGF_UI_PRIV_H

#include <stdbool.h>
#include <stdint.h>

/* The ui module's own, for tests and tools. */

/* Where the box, panel, or button `id` was laid out in the last wgf_ui_end, in logical
 * pixels; false for an id it hasn't laid out. */
bool wgf_ui_priv_get_bounds(const char *id, float *x, float *y, float *width, float *height);

/* Where the last wgf_ui_end drew its `line`th line of text (of the first 8), its top left in
 * logical pixels; false past them. */
bool wgf_ui_priv_get_text_line(int line, float *x, float *y);

/* What the laid out element `id` (Clay's) is, and what its children require, across and down,
 * with its padding and gaps; its id's text, not terminated. False for no element, text, or
 * one with no children. Debug builds only: wgf_ui_clay_impl.c, where Clay's tree is. */
bool wgf_ui_priv_clay_children_need(uint32_t id, float *width, float *height, float *need_width, float *need_height,
                                    const char **name, int *name_length);

/* How many elements and measured words the layout of the UI begun (else the screen's) contains now:
 * grown as a frame outgrows it. */
void wgf_ui_priv_get_layout_size(int *elements, int *words);

/* Where a document's element (a wgf_element_t) was laid out in the last
 * wgf_ui_draw_documents, its border box in logical pixels; false for a handle that isn't
 * an element. */
bool wgf_ui_priv_document_element_bounds(uint32_t element, float *x, float *y, float *width, float *height);

/* The font (a wgf_font_t) text of `family` at `weight` and `italic` draws in: the family's
 * face set nearest it (wgf_ui_set_document_font_face), or 0 for none, the default's. */
uint32_t wgf_ui_priv_document_face_font(const char *family, int weight, bool italic);

/* What documents drew this frame past triangles, for tests: gradients, clip mask parts,
 * layers pushed, layers composited, layers saved (as a texture or a mask), and layers
 * refused (drawn inside an application's render target, where one can't be). */
void wgf_ui_priv_document_draw_counts(int counts[6]);

#endif
