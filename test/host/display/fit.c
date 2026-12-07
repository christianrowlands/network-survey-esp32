#include "fit.h"

#include <stdio.h>
#include <string.h>

#include "font_metrics.h"

// Next code point of a UTF-8 string, 0 at the end, -1 if malformed.
static long next_cp(const char **s)
{
    const unsigned char *p = (const unsigned char *)*s;
    if (*p == 0) {
        return 0;
    }
    if (*p < 0x80) {
        *s += 1;
        return *p;
    }
    if ((*p & 0xF0) == 0xE0 && (p[1] & 0xC0) == 0x80 && (p[2] & 0xC0) == 0x80) {
        *s += 3;
        return ((long)(p[0] & 0x0F) << 12) | ((long)(p[1] & 0x3F) << 6) | (p[2] & 0x3F);
    }
    return -1;
}

static int slot_of(long cp)
{
    if (cp >= 0x20 && cp < 0x7F) {
        return (int)(cp - 0x20);
    }
    for (int i = 0; i < (int)(sizeof(FM_SYM_CODEPOINTS) / sizeof(FM_SYM_CODEPOINTS[0])); i++) {
        if (FM_SYM_CODEPOINTS[i] == (uint32_t)cp) {
            return FM_ASCII_SLOTS + i;
        }
    }
    return -1;
}

int fit_width(dm_font_t font, const char *text)
{
    const fm_font_t *f = &FM_FONTS[font];
    int slots[64], n = 0;
    for (;;) {
        long cp = next_cp(&text);
        if (cp == 0) {
            break;
        }
        int s = cp < 0 ? -1 : slot_of(cp);
        if (s < 0 || n >= 64) {
            return -1;
        }
        slots[n++] = s;
    }
    int w = 0;
    for (int i = 0; i < n; i++) {
        int adv = f->adv[slots[i]];
        if (i + 1 < n) {
            int l = f->left[slots[i]], r = f->right[slots[i + 1]];
            if (l > 0 && r > 0) {
                adv += f->kern[(l - 1) * f->right_classes + (r - 1)];  // kern_scale 16
            }
        }
        w += (adv + 8) >> 4;
    }
    return w;
}

int fit_line_height(dm_font_t font)
{
    return FM_FONTS[font].line_height;
}

typedef struct {
    int x1, y1, x2, y2;  // inclusive
} rect_t;

static rect_t text_rect(const dm_text_t *t, int w)
{
    rect_t r;
    if (t->max_w > 0 && w > t->max_w) {
        w = t->max_w;
    }
    switch (t->align) {
    case DM_ALIGN_RIGHT:
        r.x1 = t->x - w;
        break;
    case DM_ALIGN_CENTER:
        r.x1 = 170 / 2 - w / 2;  // lv_obj_align TOP_MID
        break;
    default:
        r.x1 = t->x;
        break;
    }
    r.x2 = r.x1 + w - 1;
    r.y1 = t->y;
    r.y2 = t->y + fit_line_height((dm_font_t)t->font) - 1;
    return r;
}

int fit_check(const dm_view_t *v, const char *where)
{
    int problems = 0;
    rect_t rects[DM_MAX_TEXTS];
    if (v->overflow) {
        fprintf(stderr, "%s: a view list overflowed\n", where);
        problems++;
    }
    for (int i = 0; i < v->text_count; i++) {
        const dm_text_t *t = &v->texts[i];
        int w = fit_width((dm_font_t)t->font, t->text);
        if (w < 0) {
            fprintf(stderr, "%s: \"%s\" has a glyph the font lacks\n", where, t->text);
            problems++;
            w = 0;
        }
        rects[i] = text_rect(t, w);
        bool panel = t->group == DM_GROUP_PANEL;
        int left = panel ? 18 : 8, right = panel ? 152 : 162;
        if (rects[i].x1 < left || rects[i].x2 >= right || rects[i].y1 < 0 || rects[i].y2 >= 320) {
            fprintf(stderr, "%s: \"%s\" (%d px at %d) runs out of x %d..%d: %d..%d\n", where, t->text, w,
                    t->font, left, right, rects[i].x1, rects[i].x2);
            problems++;
        }
        for (int j = 0; j < i; j++) {
            const rect_t *a = &rects[i], *b = &rects[j];
            if (a->x1 <= b->x2 && b->x1 <= a->x2 && a->y1 <= b->y2 && b->y1 <= a->y2) {
                fprintf(stderr, "%s: \"%s\" overlaps \"%s\"\n", where, t->text, v->texts[j].text);
                problems++;
            }
        }
    }
    for (int i = 0; i < v->box_count; i++) {
        const dm_box_t *b = &v->boxes[i];
        if (b->x < 0 || b->y < 0 || b->x + b->w > 170 || b->y + b->h > 320) {
            fprintf(stderr, "%s: box %d off screen\n", where, i);
            problems++;
        }
    }
    return problems;
}
