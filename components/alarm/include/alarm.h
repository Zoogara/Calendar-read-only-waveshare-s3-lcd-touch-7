/* One daily alarm: its setting (kept in NVS), when it is due, and the sound.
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

/* The rising notes, repeating until stopped. */
void alarm_sound_start(void);
void alarm_sound_stop(void);
