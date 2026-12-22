/* ha_warn_calc.c: reading the BOM warnings, and above all how cancellations are read. */
#include <string.h>

#include "ha_warn_calc.h"
#include "test.h"

#define RS "\x1e"
#define US "\x1f"
#define NOW 1000000L

/* One bulletin in the display's wire format: id, type, short title, sub title, issue, expiry, phase, severity,
 * enrichment, summary, details, advice, next issue, validity. */
#define REC(id, type, phase, sev, expires, details) \
    id US type US "Title" US "Sub" US "900000" US expires US phase US sev US "complete" US "Sum" US details US "Adv" US "Next" US "Valid"

static ha_warnings_t ws;

/* The bulletin the Rutherglen sensor really held on 22 Dec 2026: the list-level phase and severity say "cancelled"
 * for all of Victoria, but the heatwave warning was still in force for three districts. */
#define HEAT_DETAILS "Severe heatwave warning for: East Gippsland, West and South Gippsland and South West\n" \
                     "Cancel heatwave warning for: North East, Northern Country, Wimmera and North Central"

static void a_mixed_bulletin_is_active_whatever_its_phase_says(void)
{
    CHECK_INT(ha_warn_parse(REC("IDV21013", "heatwave_warning", "cancelled", "CAN", "2000000", HEAT_DETAILS), NULL, &ws), 1);
    CHECK_STR(ws.w[0].id, "IDV21013");
    CHECK_STR(ws.w[0].phase, "cancelled");
    CHECK(!ws.w[0].cancelled);          /* phase and CAN are not trusted on their own */
    CHECK(ws.w[0].partial);
    CHECK(!ws.w[0].uncertain);
    CHECK(ha_warn_is_active(&ws.w[0], NOW));
}

static void a_bulletin_that_only_cancels_is_not_active(void)
{
    CHECK_INT(ha_warn_parse(REC("IDV21013", "heatwave_warning", "cancelled", "CAN", "2000000",
                                "Cancel heatwave warning for: North East, Northern Country"), NULL, &ws), 1);
    CHECK(ws.w[0].cancelled);
    CHECK(!ws.w[0].partial);
    CHECK(!ha_warn_is_active(&ws.w[0], NOW));
}

static void my_district_cancelled_while_active_elsewhere(void)
{
    ha_warn_parse(REC("IDV21013", "heatwave_warning", "cancelled", "CAN", "2000000", HEAT_DETAILS), "North East", &ws);
    CHECK(ws.w[0].cancelled);           /* cancelled for me, though still in force in other districts */
    CHECK(ws.w[0].cancelled_mine);
    CHECK(ws.w[0].partial);
    CHECK(!ha_warn_is_active(&ws.w[0], NOW));
    /* ...the same bulletin for someone in an area it still covers: */
    ha_warn_parse(REC("IDV21013", "heatwave_warning", "cancelled", "CAN", "2000000", HEAT_DETAILS), "south west", &ws);
    CHECK(!ws.w[0].cancelled);
    CHECK(ws.w[0].mine);
    CHECK(ws.w[0].partial);
    CHECK(ha_warn_is_active(&ws.w[0], NOW));
}

static void a_district_the_text_never_names_stays_active(void)
{
    /* Only ever used to switch a warning off when the text says so: silence is not a cancellation. */
    ha_warn_parse(REC("IDV21013", "heatwave_warning", "alert", "STD", "2000000", HEAT_DETAILS), "Mallee", &ws);
    CHECK(!ws.w[0].cancelled);
    CHECK(!ws.w[0].mine);
    CHECK(!ws.w[0].cancelled_mine);
}

static void several_districts_in_my_area_setting(void)
{
    ha_warn_parse(REC("A", "heatwave_warning", "cancelled", "CAN", "2000000", HEAT_DETAILS), "Mallee; Wimmera , x", &ws);
    CHECK(ws.w[0].cancelled_mine);
}

static void a_plain_area_list_is_in_force(void)
{
    /* The sheep graziers bulletin: just the districts, no "warning for:" wording. */
    ha_warn_parse(REC("IDV29000", "sheep_graziers_warning", "alert", "STD", "2000000",
                      "Wimmera, North Central, North East, South West, Central, West and South Gippsland and East Gippsland forecast districts"),
                  "North East", &ws);
    CHECK(!ws.w[0].cancelled);
    CHECK(ws.w[0].mine);
    CHECK(!ws.w[0].partial);
}

static void a_heading_on_its_own_line_covers_the_lines_after_it(void)
{
    ha_warn_parse(REC("A", "heatwave_warning", "alert", "STD", "2000000",
                      "Severe heatwave warning for:\nEast Gippsland\nCancel heatwave warning for:\nNorth East\nWimmera"),
                  "Wimmera", &ws);
    CHECK(ws.w[0].partial);
    CHECK(ws.w[0].cancelled_mine);      /* Wimmera sits under the cancelling heading */
    char in[200], can[200];
    CHECK_INT(ha_warn_split(ws.w[0].details, in, sizeof(in), can, sizeof(can)), 2);
    CHECK_STR(in, "Severe heatwave warning for:\nEast Gippsland");
    CHECK_STR(can, "Cancel heatwave warning for:\nNorth East\nWimmera");
}

static void splitting_the_details(void)
{
    char in[300], can[300];
    CHECK_INT(ha_warn_split(HEAT_DETAILS, in, sizeof(in), can, sizeof(can)), 1);
    CHECK_STR(in, "Severe heatwave warning for: East Gippsland, West and South Gippsland and South West");
    CHECK_STR(can, "Cancel heatwave warning for: North East, Northern Country, Wimmera and North Central");
    CHECK_INT(ha_warn_split("", in, sizeof(in), can, sizeof(can)), 0);
    CHECK_STR(in, "");
    CHECK_INT(ha_warn_split("Cancel x for: y\r\n\n  CANCEL z  ", NULL, 0, can, sizeof(can)), 0);
    CHECK_STR(can, "Cancel x for: y\nCANCEL z");
    CHECK_INT(ha_warn_split("Some districts", in, 8, NULL, 0), 1);
    CHECK_STR(in, "Some di");           /* cut to fit */
}

static void without_details_the_bulletin_stays_active_but_uncertain(void)
{
    ha_warn_parse(REC("A", "heatwave_warning", "cancelled", "CAN", "2000000", ""), NULL, &ws);
    CHECK(!ws.w[0].cancelled);
    CHECK(ws.w[0].uncertain);
    CHECK(ha_warn_is_active(&ws.w[0], NOW));
    ha_warn_parse(REC("A", "heatwave_warning", "alert", "STD", "2000000", ""), NULL, &ws);
    CHECK(!ws.w[0].uncertain);          /* an ordinary alert with no details is just an alert */
    ha_warn_parse(REC("A", "heatwave_warning", "", "CAN", "2000000", ""), NULL, &ws);
    CHECK(ws.w[0].uncertain);           /* all codes CAN, whatever the phase */
    ha_warn_parse(REC("A", "heatwave_warning", "", "CAN,STD", "2000000", ""), NULL, &ws);
    CHECK(!ws.w[0].uncertain);
}

static void expiry_ends_a_warning(void)
{
    ha_warn_parse(REC("A", "flood_warning", "alert", "STD", "1000100", "Murray River"), NULL, &ws);
    CHECK(ha_warn_is_active(&ws.w[0], NOW));
    CHECK(!ha_warn_is_active(&ws.w[0], 1000100));        /* at its expiry */
    CHECK(!ha_warn_is_active(&ws.w[0], 1000101));
    CHECK(ha_warn_is_active(&ws.w[0], 5));
    ha_warn_parse(REC("A", "flood_warning", "alert", "STD", "0", "Murray River"), NULL, &ws);
    CHECK_INT(ws.w[0].expires, 0);
    CHECK(ha_warn_is_active(&ws.w[0], 999999999));       /* no expiry given: current */
}

static void counting_and_urgent(void)
{
    char text[4000];
    snprintf(text, sizeof(text), "%s" RS "%s" RS "%s" RS "%s",
             REC("A", "heatwave_warning", "cancelled", "CAN", "2000000", "Cancel heatwave warning for: X"),
             REC("B", "sheep_graziers_warning", "alert", "STD", "2000000", "Wimmera"),
             REC("C", "flood_warning", "alert", "STD", "500", "Murray"),       /* expired */
             REC("D", "tropical_cyclone_warning", "alert", "STD", "2000000", "Coast"));
    CHECK_INT(ha_warn_parse(text, NULL, &ws), 4);
    bool urgent = false;
    CHECK_INT(ha_warn_count_active(&ws, NOW, &urgent), 2);
    CHECK(urgent);
    CHECK_INT(ha_warn_count_active(&ws, NOW, NULL), 2);
    ha_warn_parse(REC("B", "sheep_graziers_warning", "alert", "STD", "2000000", "Wimmera"), NULL, &ws);
    CHECK_INT(ha_warn_count_active(&ws, NOW, &urgent), 1);
    CHECK(!urgent);
}

static void parsing_fields_and_limits(void)
{
    CHECK_INT(ha_warn_parse("", NULL, &ws), 0);
    CHECK_INT(ha_warn_parse(RS RS, NULL, &ws), 0);
    CHECK_INT(ha_warn_parse(NULL, NULL, &ws), -1);
    ha_warn_parse("keep", NULL, &ws);
    ws.count = 5;
    CHECK_INT(ha_warn_parse("?", NULL, &ws), -1);       /* sensor unavailable: leaves what it had */
    CHECK_INT(ws.count, 5);

    ha_warn_parse(REC("IDQ1", "severe_thunderstorm_warning", "alert", "STD", "2000000", "Brisbane"), NULL, &ws);
    CHECK_STR(ws.w[0].type, "severe_thunderstorm_warning");
    CHECK_STR(ws.w[0].title, "Title");
    CHECK_STR(ws.w[0].sub, "Sub");
    CHECK_INT(ws.w[0].issue, 900000);
    CHECK_INT(ws.w[0].expires, 2000000);
    CHECK_STR(ws.w[0].summary, "Sum");
    CHECK_STR(ws.w[0].advice, "Adv");
    CHECK_STR(ws.w[0].next, "Next");
    CHECK_STR(ws.w[0].valid, "Valid");
    CHECK_STR(ws.w[0].enrich, "complete");

    /* Missing trailing fields are blank, text is cut, and the cut doesn't split a UTF-8 character. */
    ha_warn_parse("X" US "t" US "T" US "Sub", NULL, &ws);
    CHECK_INT(ws.count, 1);
    CHECK_STR(ws.w[0].details, "");
    CHECK_INT(ws.w[0].expires, 0);
    char big[200];
    memset(big, 'a', sizeof(big));
    memcpy(big + 45, "\xC3\xA9\xC3\xA9", 4);               /* two e-acutes across the 48-byte title limit */
    big[199] = '\0';
    char rec[400];
    snprintf(rec, sizeof(rec), "I" US "t" US "%s", big);
    ha_warn_parse(rec, NULL, &ws);
    CHECK_INT(strlen(ws.w[0].title), 47);                   /* "a"*45 + one e-acute would be 47 bytes: 45 + 2 */
    CHECK_INT((unsigned char)ws.w[0].title[45], 0xC3);
    CHECK_INT((unsigned char)ws.w[0].title[46], 0xA9);
}

static void reissued_bulletins_and_the_cap(void)
{
    char text[3000];
    snprintf(text, sizeof(text), "%s" RS "%s",
             "A" US "heatwave_warning" US "Old" US "S" US "100" US "2000000" US "alert" US "STD",
             "A" US "heatwave_warning" US "New" US "S" US "200" US "2000000" US "alert" US "STD");
    CHECK_INT(ha_warn_parse(text, NULL, &ws), 1);
    CHECK_STR(ws.w[0].title, "New");
    snprintf(text, sizeof(text), "%s" RS "%s",
             "A" US "heatwave_warning" US "New" US "S" US "200" US "2000000" US "alert" US "STD",
             "A" US "heatwave_warning" US "Old" US "S" US "100" US "2000000" US "alert" US "STD");
    CHECK_INT(ha_warn_parse(text, NULL, &ws), 1);
    CHECK_STR(ws.w[0].title, "New");

    text[0] = '\0';
    for (int i = 0; i < HA_WARN_MAX + 3; i++) {
        char r[64];
        snprintf(r, sizeof(r), "W%d" US "heatwave_warning" RS, i);
        strcat(text, r);
    }
    CHECK_INT(ha_warn_parse(text, NULL, &ws), HA_WARN_MAX);
    CHECK_STR(ws.w[HA_WARN_MAX - 1].id, "W5");
}

void test_warn(void)
{
    RUN(a_mixed_bulletin_is_active_whatever_its_phase_says);
    RUN(a_bulletin_that_only_cancels_is_not_active);
    RUN(my_district_cancelled_while_active_elsewhere);
    RUN(a_district_the_text_never_names_stays_active);
    RUN(several_districts_in_my_area_setting);
    RUN(a_plain_area_list_is_in_force);
    RUN(a_heading_on_its_own_line_covers_the_lines_after_it);
    RUN(splitting_the_details);
    RUN(without_details_the_bulletin_stays_active_but_uncertain);
    RUN(expiry_ends_a_warning);
    RUN(counting_and_urgent);
    RUN(parsing_fields_and_limits);
    RUN(reissued_bulletins_and_the_cap);
}
