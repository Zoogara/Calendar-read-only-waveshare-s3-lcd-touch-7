#pragma once
/*
 * Bureau of Meteorology warnings, as the Home Assistant BOM integration's "<prefix>warnings" sensor lists them
 * (https://github.com/bremor/bureau_of_meteorology/blob/main/docs/warning-markdown-cards.md), reduced to what the
 * display needs. No ESP-IDF dependencies, so it is tested on the host (tests/host/test_warn.c).
 *
 * The thing to get right is CANCELLATION. The sensor lists warning *bulletins*, and one bulletin can both keep a
 * warning going in some districts and cancel it in others. Its list-level "phase" ("cancelled") and severity code
 * ("CAN") describe the bulletin as a whole and are NOT reliable for that: a real heatwave bulletin read
 *
 *     phase: cancelled, severity_code: [CAN]
 *     details: "Severe heatwave warning for: East Gippsland, West and South Gippsland and South West
 *               Cancel heatwave warning for: North East, Northern Country, Wimmera and North Central"
 *
 * while the warning was still current for three districts. So a bulletin is judged from the lines of its
 * enrichment "details" text, one area statement per line: a line saying "cancel" is a cancellation, any other line
 * is a warning that is in force for those areas. The bulletin counts as active only while at least one line is in
 * force, and only until its expiry time. If the details are missing (enrichment off or failed) the bulletin is
 * shown, marked uncertain: hiding a real warning is worse than showing a cancelled one.
 *
 * An optional "my district" (config page, e.g. "North East") sharpens that: a bulletin that cancels the warning for
 * the configured district and does not mention it among the districts still in force is treated as cancelled, even
 * though it is active elsewhere. It is only ever used to switch a warning OFF when the text says so explicitly;
 * a bulletin that doesn't name the district at all stays active.
 */

#include <stdbool.h>
#include <stddef.h>
#include <time.h>

#define HA_WARN_MAX 6

typedef struct {
    char id[16];
    char type[32];          /* BOM family, e.g. "heatwave_warning" */
    char title[48];         /* short title, e.g. "Heatwave Warning" */
    char sub[96];           /* sub title: the areas, as BOM words them */
    char phase[16];         /* the list-level phase; NOT to be used alone (see above) */
    char sev[20];           /* severity codes joined with commas, e.g. "CAN" */
    char enrich[16];        /* enrichment_status */
    time_t issue, expires;  /* 0 = not supplied */
    char summary[920];
    char details[720];      /* one area statement per line: the districts in force and the districts cancelled */
    char advice[720];
    char next[96];          /* BOM's wording for the next planned bulletin */
    char valid[96];

    /* Worked out when parsed: */
    bool cancelled;         /* nothing in it is still in force (for the configured district, if there is one) */
    bool partial;           /* in force for some areas, cancelled for others */
    bool uncertain;         /* no area details: could be cancelled wholly or in part */
    bool mine;              /* the configured district is among the areas in force */
    bool cancelled_mine;    /* the configured district is cancelled while the warning continues elsewhere */
} ha_warning_t;

typedef struct {
    int count;
    ha_warning_t w[HA_WARN_MAX];
} ha_warnings_t;

/* Parses the text the display's template renders: bulletins separated by 0x1E, fields by 0x1F, in the order
 * id, type, short title, sub title, issue (epoch seconds), expiry (epoch seconds), phase, severity codes,
 * enrichment status, summary, details, safety advice, next issue, validity. Replaces *out; returns the number of
 * bulletins kept (at most HA_WARN_MAX; a bulletin that appears twice keeps its later issue). Text is cut to fit and
 * is cut on a UTF-8 character boundary. my_area may be NULL or blank. A leading '?' means the sensor was unavailable:
 * returns -1 and leaves *out untouched. */
int ha_warn_parse(const char *text, const char *my_area, ha_warnings_t *out);

/* Splits a bulletin's details into the lines for areas still in force and the lines that cancel, each joined by
 * newlines. Either may be NULL. Returns the number of lines in force. */
int ha_warn_split(const char *details, char *in_force, size_t in_force_sz, char *cancelled, size_t cancelled_sz);

/* Not yet past its expiry (an unknown expiry counts as current). */
bool ha_warn_is_current(const ha_warning_t *w, time_t now);

/* Current and not cancelled: what the icon counts. */
bool ha_warn_is_active(const ha_warning_t *w, time_t now);

/* How many bulletins are active; *urgent is set when one of them is a tropical cyclone or tsunami warning. */
int ha_warn_count_active(const ha_warnings_t *ws, time_t now, bool *urgent);
