/* Clay, compiled once for the ui module. Vendored code, compiled as it comes. */
#define CLAY_IMPLEMENTATION
#define CLAY_DISABLE_DEBUG_VIEW /* libwgf never shows it: about 45 KB of code, unlinked (deps/clay/clay.h) */
#include "clay.h"

#ifndef NDEBUG
#include "wgf_ui_priv.h"

/* libwgf's own, not Clay's: what a laid out element's children require, read from Clay's tree,
 * here where its types are (wgf_ui_priv.h). */
bool wgf_ui_priv_clay_children_need(uint32_t id, float *width, float *height, float *need_width, float *need_height,
                                    const char **name, int *name_length)
{
    const Clay_LayoutElementHashMapItem *item = Clay__GetHashMapItem(id);
    const Clay_LayoutElement *box = item != NULL ? item->layoutElement : NULL;
    const Clay_LayoutConfig *layout;
    Clay_LayoutElementArray *elements = &Clay_GetCurrentContext()->layoutElements;
    float along = 0.0f, across = 0.0f;
    bool row;
    int i;
    if (box == NULL || box->isTextElement || box->children.length == 0) return false;
    layout = &box->config.layout;
    row = layout->layoutDirection == CLAY_LEFT_TO_RIGHT;
    for (i = 0; i < box->children.length; i++) {
        const Clay_LayoutElement *child = Clay_LayoutElementArray_Get(elements, box->children.elements[i]);
        const float w = child->dimensions.width, h = child->dimensions.height;
        along += row ? w : h;
        if ((row ? h : w) > across) across = row ? h : w;
    }
    along += (float)layout->childGap * (float)(box->children.length - 1);
    *width = box->dimensions.width;
    *height = box->dimensions.height;
    *need_width = (row ? along : across) + (float)(layout->padding.left + layout->padding.right);
    *need_height = (row ? across : along) + (float)(layout->padding.top + layout->padding.bottom);
    *name = item->elementId.stringId.chars;
    *name_length = item->elementId.stringId.length;
    return true;
}
#endif
