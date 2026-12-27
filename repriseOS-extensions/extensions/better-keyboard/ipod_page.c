/* SPDX-License-Identifier: GPL-3.0-only */

/* ipod_page.h, for osos 2.0.5. Where something is not as expected here, a page keeps the
 * black bar, and its rows the nearest type of the core. */

#include "ipod_page.h"
#include "osos-2.0.5.h"
#include "rv_sites.h"
#include "rv_ui.h"

/* The events of the silver bar's template, as Settings > About > Legal names them. */
#define BAR_EVENTS 0x0dad01a7u
/* The core numbers its own templates, layouts and titles from here. */
#define OF_CORE(id) ((id) >> 24 == 0x71)
/* Helvetica in the iPod's units: the two bold types, and the smaller one of a row's second
 * line and of title bars. */
static const uint8_t sizes[PAGE_TYPES] = {[PAGE_TITLE] = 0x48, [PAGE_KEY] = 0x4b};
#define LINE_SIZE 0x3a
/* A method of one of the iPod's C++ objects, at `offset` in its table. */
#define METHOD(object, offset, type) \
    ((type)RV_FIELD(RV_FIELD(object, 0, void *), offset, void *))

static uint32_t canvas; /* the template that all canvases share */

/* Runs when the page's layout is about to be shown for the first time. RepriseOS makes the
 * layout of a canvas from that of Settings > Brightness, in memory. The iPod's pages with
 * a silver bar differ from it in three words only: the bar's template, that template's
 * events, and the view in it that has the title. */
static uint32_t silver_bar(void *layout, const void *next)
{
    uint32_t **part = RV_FIELD(layout, Layout_instances, uint32_t **);
    uint32_t **end = RV_FIELD(layout, Layout_instances_end, uint32_t **), bytes, *views;

    for (; part < end; part++) {
        uint32_t *template = &RV_FIELD(*part, SsinInstance_template, uint32_t);

        if (OF_CORE(*template))
            canvas = *template;
        if (*template != RES_StatusBar_Template)
            continue;
        views = ResourceBank_GetResource(UI_GetResourceBank(), Resource_VCvs,
                                         RV_FIELD(*part, SsinInstance_view_bindings, uint32_t),
                                         &bytes);
        /* A count, then the size and the id of the first view. */
        if (!views || views[0] != 1 || views[2] != RES_StatusBar_Title_Text)
            continue;
        views[2] = RES_StatusBarWhite_Text;
        *template = RES_StatusBarWhite_Template;
        RV_FIELD(*part, SsinInstance_layout_events_id, uint32_t) = BAR_EVENTS;
    }
    return rv_hook_next(next, (uint32_t)layout, 0, 0, 0, 0, 0);
}

void page_push(rv_extension_handle self, const char *name)
{
    static const struct rv_hook hook =
        RV_HOOK_FILTER(RV_SITE_UI_LoadLayoutEvents_call, silver_bar);
    int bound = rv_hook_bind(self, &hook) == RV_OK;

    rv_ui_push(self, name, NULL);
    if (bound)
        rv_hook_unbind(self, &hook);
}

void page_retitle(void)
{
    uint32_t layout = RV_FIELD(UI_GetLayoutManager(), LayoutManager_layout, uint32_t);

    if (OF_CORE(layout))
        Model_Notify(SettingsModel_GetInstance(), Property_String, layout + 1);
}

/* A drawing context on the canvas with `type` in it, made as the core makes the one its
 * own drawing functions use. 0 when the canvas's view is not to be found. */
static int with_type(uint32_t *context, enum page_type type)
{
    static uint32_t fonts[PAGE_TYPES][2];
    static void *view;
    uint32_t *font = fonts[type];

    if (!view && canvas) {
        void *owner = RV_FIELD(UI_GetLayoutManager(), LayoutManager_template_owner, void *);
        void *template = UI_FindTemplateView(owner, canvas);

        view = template ? View_FindViewById(template, canvas + 1) : NULL;
    }
    if (!view)
        return 0;
    if (!font[0])
        Font_Construct(font, "Helvetica", sizes[type], 1);
    GraphicsContext_ConstructDefault(context);
    View_BindGraphicsContext(view, context);
    GraphicsContext_SetFont(context, font);
    return 1;
}

void page_text(enum page_type type, int x, int y, rv_color color, const char *text)
{
    uint32_t context[GraphicsContext_bytes / 4];
    uint8_t rgba[4] = {(uint8_t)(color >> 16), (uint8_t)(color >> 8), (uint8_t)color,
                       (uint8_t)(color >> 24)};

    if (!with_type(context, type)) {
        rv_gfx_text(x, y, RV_FONT_LARGE, color, text);
        return;
    }
    GraphicsContext_SetTextPen(context, x, y + GraphicsContext_GetFontAscent(context));
    GraphicsContext_SetColor(context, rgba);
    GraphicsContext_SetDrawMode(context, GraphicsDrawMode_Text);
    GraphicsContext_DrawUtf8(context, text);
}

int page_measure(enum page_type type, const char *text)
{
    uint32_t context[GraphicsContext_bytes / 4];

    return with_type(context, type) ? GraphicsContext_MeasureUtf8(context, text)
                                    : rv_gfx_measure(RV_FONT_LARGE, text);
}

int page_line_height(enum page_type type)
{
    uint32_t context[GraphicsContext_bytes / 4];

    return with_type(context, type) ? GraphicsContext_GetFontAscent(context) +
                                          GraphicsContext_GetFontDescent(context)
                                    : rv_gfx_line_height(RV_FONT_LARGE);
}

int page_steps(const struct rv_input *input)
{
    enum { AWAY_US = 1000000 };
    static int32_t was, row;
    static uint32_t last;
    /* All that the wheel has moved since the iPod's start, forwards less backwards. A
     * step is half way between two rows, so a click of a wheel that has clicks is one. */
    int32_t at = RV_FIELD(ADDR_WheelState, WheelState_position, int32_t);
    int32_t now = (at + 4) >> 3, steps;
    uint32_t time = Clock_GetMicroseconds();

    /* Another page has had the wheel meanwhile: this turn began at the row behind it. */
    if (time - last > AWAY_US && (at - was > 8 || was - at > 8))
        row = (at + (input->delta > 0 ? -1 : 8)) >> 3;
    steps = now - row;
    /* Turned fast, it moves by more: the core's count says by how much. */
    if ((steps > 0 && input->delta / 2 > steps) || (steps < 0 && input->delta / 2 < steps))
        steps = input->delta / 2;
    was = at;
    row = now;
    last = time;
    return steps;
}

void page_letters(const char *text)
{
    void *fonts = (void *)FontCache_Instance[2], *set;
    uint32_t i, made;

    /* The iPod is making letters itself, for a new language or library. */
    if (!fonts || !SelectionModel_GlyphsReady(UI_GetSelectionModel()))
        return;
    for (i = 0; i < RV_FIELD(fonts, Array_count, uint32_t); i++) {
        void *entry = NULL, *font;
        int size;

        if (!METHOD(fonts, Array_get_method, int (*)(void *, int, void **))(fonts, (int)i, &entry) ||
            !entry)
            continue;
        size = RV_FIELD(entry, ScaledFontEntry_size, int16_t);
        font = RV_FIELD(entry, ScaledFontEntry_font, void *);
        if ((size != sizes[PAGE_TITLE] && size != sizes[PAGE_KEY] && size != LINE_SIZE) || !font ||
            !METHOD(font, Font_uses_glyph_set_method, int (*)(void *))(font) ||
            !METHOD(font, Font_open_method, int (*)(void *))(font))
            continue;
        set = METHOD(font, Font_glyph_set_method, void *(*)(void *))(font);
        if (set && text)
            BitSet_AddUtf8(set, text);
        else if (set)
            METHOD(font, Font_build_glyphs_method, int (*)(void *, uint32_t, uint32_t *))(
                font, GlyphStrikeKind_Append, &made);
    }
    /* Letters that these fonts lack (Chinese, Japanese) have gone on to the fonts for them. */
    if (!text)
        FontCache_BuildAllGlyphs(GlyphStrikeKind_Append);
}
