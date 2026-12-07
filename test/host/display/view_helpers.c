// Helpers shared by the display host test files: find text in a view, and
// build a view (checking that every label fits) from an input or a scenario.

#include "view_helpers.h"

#include <stdio.h>
#include <string.h>

#include "check.h"
#include "fit.h"

const dm_text_t *find(const dm_view_t *v, const char *text)
{
    for (int i = 0; i < v->text_count; i++) {
        if (strcmp(v->texts[i].text, text) == 0) {
            return &v->texts[i];
        }
    }
    return NULL;
}

bool has(const dm_view_t *v, const char *text)
{
    return find(v, text) != NULL;
}

bool has_prefix(const dm_view_t *v, const char *prefix)
{
    for (int i = 0; i < v->text_count; i++) {
        if (strncmp(v->texts[i].text, prefix, strlen(prefix)) == 0) {
            return true;
        }
    }
    return false;
}

dm_view_t build(const dm_input_t *in, dm_page_t page)
{
    dm_view_t v;
    dm_build(in, page, &v);
    char where[64];
    snprintf(where, sizeof(where), "screen %d page %d", v.screen, page);
    CHECK_EQ(fit_check(&v, where), 0);
    return v;
}

const scenario_t *scenario(const char *id)
{
    for (int i = 0; i < SCENARIO_COUNT; i++) {
        if (strcmp(SCENARIOS[i].id, id) == 0) {
            return &SCENARIOS[i];
        }
    }
    fprintf(stderr, "no scenario %s\n", id);
    return &SCENARIOS[0];
}

dm_view_t build_id(const char *id)
{
    const scenario_t *s = scenario(id);
    dm_input_t in = scenario_input(s);
    return build(&in, s->page);
}
