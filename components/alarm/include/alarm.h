/* One daily alarm (its setting kept in NVS), one countdown timer (not kept over a restart), and their sound.
 * The speaker is on GPIO43 (the TXD pin of the UART2 connector, switch SW1 on UART2). */
#pragma once

#include <stdbool.h>

/* Loads the saved alarm and sets up the tone output. Reads flash: call from a task with an internal-RAM stack. */
void alarm_init(void);

/* The set time (07:00 if never set); returns whether the alarm is on. */
bool alarm_get(int *hour, int *minute);

/* Changes and saves the alarm. Safe from the LVGL task (the flash write happens in its own short-lived task). */
void alarm_set(bool on, int hour, int minute);

/* True once when the clock reaches the alarm time. Call about once a second. */
bool alarm_due(void);

/* The countdown timer. It runs on the monotonic clock, so a time correction doesn't move it. */
void alarm_timer_start(int seconds);
void alarm_timer_cancel(void);
int alarm_timer_remaining(void);     /* whole seconds left, rounded up; 0 when not running */
bool alarm_timer_due(void);          /* true once when it runs out. Call about once a second. */

/* The tones. The chosen one is used by both the alarm and the timer, and is kept in NVS. */
int alarm_tone_count(void);
int alarm_tone_get(void);
const char *alarm_tone_name(int tone);
void alarm_tone_set(int tone);       /* saves it; safe from the LVGL task */

/* The chosen tone: repeating, starting soft and getting louder, until stopped... */
void alarm_sound_start(void);
/* ...or played through once, to hear what it is like. */
void alarm_sound_preview(void);
void alarm_sound_stop(void);
