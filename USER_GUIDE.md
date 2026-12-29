# User guide

A quick tour of everything the calendar display does and every setting it
has. For building, wiring and the background behind each feature, see
[README.md](README.md).

## Getting around the calendar

- **Views** - the rail down the left switches between **Month**, **Week**,
  **Day** and **Up next** (a list of what's coming, soonest first).
- **Tap a day** in Month (or Week) view to open it in Day view. Day view scrolls to the day's next timed
  event (the one on now, if there is one; events already over are ignored), so it is on screen when it opens. With nothing
  left to come, today opens a few hours before the current time and other days at the top.
- **Legend chips** (one per calendar, in its colour) - tap to hide or show
  that calendar. This lasts until the next restart.
- **Alarm** - tap the time on the clock screen. Set the hour and minute, then **Set alarm**; it rings daily until you choose **Alarm off**. Tap anywhere to stop it (no snooze; it gives up after 10 minutes). The **Tone** button picks the sound (Chime, Bells, Marimba, Beeps or Birds) and plays it once; the timer uses it too. It starts soft and gets louder. Needs a speaker, see the README.
- **Timer** - the same screen's **Timer** tab: set hours, minutes and seconds, then **Start**. The time left shows under the date on the clock; open the tab again to stop it. It does not survive a restart.
- **Sync now** by tapping "updated HH:MM" at the top right (see
  *Top bar*). If a calendar can't be reached, the display keeps showing its
  last events until the next successful sync.
- Past events are drawn paler than upcoming ones.

The calendar syncs every few minutes on its own (see *Refresh interval*).
Events the calendar's owner declined, and cancelled events, aren't shown.

## Top bar

Left to right:

| Item | What it does |
|---|---|
| **‹ ›** | Step back / forward a month, week or day, depending on the view |
| Title | What's showing: the month, the week's dates or the day |
| Weather icon | The current conditions. Tap it to open the weather panel without waiting for the clock. Only there while there is weather to show (Home Assistant set up, and answering within the last 45 minutes) |
| Padlock | Locks the screen now. Only there when a PIN is set - see *Screen lock* |
| Clock icon | Turns the ambient clock on or off until the next restart. Dimmed = off: the display goes straight to the screensaver when idle instead |
| Gear | Opens the menu: **Display** (settings dialog), **Weather clock** / **Classic clock** (switches the ambient clock face), **Setup**, **Update** - see below |
| Time / "updated HH:MM" | The current time, and when the calendar last synced underneath. **Tap the time to go back to the clock screen** (without locking). **Tap "updated" to sync now.** A **⚠** before "updated" means the last sync missed a calendar; it retries within 20 seconds |

**Gear menu:** above its buttons it shows a status block:

- **IP address** - where to point a browser at the config page, or the update script.
- **Wi-Fi** - the network and its signal strength (closer to 0 dBm is stronger; -30 is
  excellent, -70 is poor).
- **Uptime** - how long since the last restart.
- **Firmware** - the version running (a git describe, e.g. `v1.0-141-g1a2b3c4`).
- **Internal memory** - free, and the largest single free block. After a week or so the
  largest block can shrink until a wireless update is refused (see the README, *Wireless
  logging and updates*).
- **Last sync** - when the calendar last synced, and whether a calendar failed.
- **Clock face** - which ambient clock is showing: *classic*, or *clock with weather*.

The second button flips the ambient clock face the moment you tap it - no restart - and is
labelled with the face you would switch *to* (**Weather clock** while the classic clock is
showing, **Classic clock** while the weather one is). The choice is saved at once.

Then the buttons:

- **Display** - the settings dialog (see below).
- **Setup** - erases the saved Wi-Fi and calendar settings and restarts into
  the setup portal. Asks first.
- **Update** - reminds you how to update: open the config page in a browser and
  use **Firmware update** to upload the new `.bin`. Once you click **Upload and install** the page locks until it
  gets an answer - the display installs one file at a time and can take up to two minutes, so wait for the message
  and don't reload or click again.

## When nobody's using it

- **Ambient clock** - after the *Screen timeout* without a touch, the
  calendar gives way to a large clock, each digit in one of your calendars'
  colours, dimmer at night (outside the *Week/day view* hours). The date
  shows top left; the **weather** - an icon for the current conditions (a
  night version after sunset) and the outside temperature - top right. A
  small **bell** bottom left means a reminder is waiting.
  Prefer more on screen? Switch to the **clock with weather** face (gear menu →
  **Weather clock**, or *Ambient clock style* on the config page): a smaller clock
  with the current weather, a wind compass showing the last 24 hours of wind, a
  24-hour temperature graph, and today's and tomorrow's forecast. Along the bottom are
  today's fire danger rating and UV maximum, coloured when they call for care. When the BOM drops today's fire
  danger later in the day, tomorrow's is shown, marked "Tmrw". If you set the **total fire ban sensor prefix**
  (Victoria Fire Danger, e.g. `sensor.north_east_total_fire_ban_`), a small red fire-off icon appears beside the fire
  rating while a total fire ban is declared for that day.
  When a Bureau of Meteorology warning is active, a **warning triangle** appears top right;
  tap it to read each warning, the areas it covers
  and the safety advice. A warning that has been cancelled, or has expired, does not count -
  and if a bulletin cancels it for some districts only, the screen shows which. Set your
  *forecast district* (e.g. `North East`) on the config page so a warning cancelled for
  your district stops counting even where it continues elsewhere. This needs the BOM
  integration's *Warning enrichment* option switched on.
  The clock, date and weather shift a few pixels every 10 minutes to
  protect the panel. The weather disappears if Home Assistant hasn't
  answered for 45 minutes.
- **Tap the date** on the clock for *On this day* - notable events in
  history for today's date, from Wikipedia: the year and headline of
  each, with a sentence underneath. Drag to scroll. Touch an entry for
  its link (see *Links* below); the ✕ at the top right closes the list.
- **Tap the weather** on the clock for the weather panel, headed with the
  place and date, and the current time at the right. From the top: the temperature now and what it feels like,
  wind (direction, speed, gusts), rain and air pressure, and - if you have an indoor air quality monitor set up - its rating,
  carbon dioxide and PM2.5 (the line turns amber when the rating isn't "good"); **Today** and
  **Tomorrow** with an icon, min / max, the chance and amount of rain and the
  full forecast (late in the day, once the day's minimum has passed, Today
  becomes **Remainder of today**); and a line each for the five days after.
  Scroll on for:
  - **Next 24 hours** - a strip you swipe sideways, one cell per hour: the
    time, an icon, the temperature, the chance of rain and, when some is
    forecast, the amount. The current hour is highlighted and a line marks
    midnight.
  - **Fire danger** (only with the total fire ban sensor prefix set, under Home
    Assistant) - the Victoria Fire Danger integration's four-day outlook:
    today, tomorrow and the two days after, each with its rating (coloured when
    it calls for care) and, on a day with a total fire ban, a red fire-off icon
    and "Total fire ban".
  - **Last 24 hours** - the temperature as a line (blue is your sensor,
    orange the BOM's), with the low and high and when they happened (a time
    from before midnight is marked "(yesterday)").
  - **Wind, last 24 hours** - speed (blue) and gust (orange) lines, with an
    arrow for each hour pointing the way the wind is blowing (orange when the
    hour averages 12 km/h or more, a dot when it was calm). Underneath: the
    latest speed and direction, the highest gust and when (also marked
    "(yesterday)" if it was before midnight), and
    **Trending ENE (4h)** - the direction over the last four hours, so a
    recent shift shows up.
  - **Last 14 days** - each day's high and low as bars, then each day's
    rainfall.

  A small amber warning triangle at the top right means the hourly strip or a
  graph couldn't be loaded fully last time. A tap, or a minute untouched,
  closes the panel.
- **News feeds:** with a feed address set on the config web page (*News
  feeds*), an RSS icon and its short label sit in the bottom-left corner
  (feed 1) and bottom-right (feed 2). Tap one to read that feed: a
  heading for each story with a few lines of text under it - no pictures.
  Drag to scroll. Leave an address blank and that icon doesn't appear. They
  refresh about every 20 minutes. A feed's address is usually shown on its
  site's RSS page; https:// addresses are best (nearly all news sites
  redirect plain http to https anyway). The bell moves to the right of the
  bottom-left icon when feed 1 is set. Touch a story for its link (see
  *Links* below); the ✕ at the top right closes the list.
- The weather panel closes with a tap; the *On this day* and news-feed
  lists with their ✕ (or a tap on their heading or the empty background);
  all after a minute untouched, and go back to the clock - not the calendar.
  They also work while the screen is locked.
- **Screensaver** - the dark screen with the backlight off, used instead of
  the clock when nobody's in front of the display: straight away at the
  *Screen timeout* if nobody's there, or after 5 minutes if they walk away
  while the clock is showing. It's also what you get at the timeout when the
  clock is switched off (top-bar clock icon). Someone returning brings the
  clock back, never the calendar. All of this needs the optional presence
  sensor; without one the display never sees anyone, so it always goes to
  the screensaver.
- **Touch** anywhere else to get back to the calendar. If it was away for 15
  minutes or more, it comes back on today in Month view.
- **Brightness** follows the room light automatically (with the optional
  light sensor fitted), fading smoothly rather than jumping.

## Links

There's no browser on the display, but the article can open on your phone.
On the news-feed or *On this day* page, **touch a story**: a card shows a
**QR code** for its link - point a phone camera at it and the article opens
there. **Save for later** on the card keeps the link in a list you read on
a computer or phone at `http://<the display's address>/links` (same password
as the settings page): each link with where it's from, when it was saved and
how many days it has left, **Remove**, and **Clear all**. Saved links expire
after the number of days set on the settings page (default 14, up to 20
links, the oldest dropped when it's full). **Close**, or a tap outside the
card, goes back to the list; it also closes by itself after a minute. A story
with no usable link does nothing when touched.

## Event details

In **Week**, **Day** and **Up next**, touch an event to open a card with its details: the title, when it
is (date and times, or "All day"), which calendar it's from, and its **location** and **description**
if it has them. The card's left edge is in the calendar's colour. Touch the card (or its ✕) to close it;
it also closes after a minute untouched, or when you change view or page. Touching another event while
it's open just swaps to that one.

- **Month view is unchanged:** touching a day there opens that day.
- **All-day events** in Week and Day work the same way (in Week, touching the date itself still opens
  the day).
- **Descriptions are plain text.** Calendar descriptions often contain HTML; links, bold and so on are
  dropped, line breaks kept. They are cut at about 400 characters (and the card shows at most 7 lines of
  it), locations at about 95.
- **While the card is open the display holds off syncing** - the calendar, weather and news refresh
  once it closes (or after 2.5 minutes at most) - so nothing changes under it and memory isn't contended.
- If the display is very short of memory when you touch an event, it skips opening the card rather than
  risk a restart; touch again a moment later (this is logged).

## Radar and satellite

On the weather panel (the Home Assistant weather, shown when you tap the weather on the clock or the weather icon in the top
bar), the small satellite-dish icon beside the time opens the **radar and satellite** page. The rain radar is on the left: the
last hour as six frames playing one after the other, oldest to newest, over a map, with a bar underneath showing which frame it
is and the date and time of that frame below. The satellite image is on the right, with its time. The **+** and **-** buttons
in the top right corner of the map zoom in (2x) and out (1/2x, a much wider view) from the normal 1x (the level is shown top left); the frames for the new zoom appear one by one
as they load. Tap anywhere else to close the page and get back to the weather panel; left alone for five minutes it closes
itself, and it always opens at 1x again.

The first time it opens the frames appear one by one as they arrive, with "Loading" under the radar. Once it is showing it
looks for the next frame a couple of minutes past each ten-minute mark (that's when they come out). If the line under the radar
shows something like "5/6 fetch -404" a frame couldn't be fetched from Home Assistant and it is trying again; the loop never
shows frames out of order. If a short note says there isn't enough free memory, wait a few seconds and tap again. See the
README, *Radar and satellite*, for what Home Assistant has to provide and for using a map of your own area.

## Reminders

15 minutes before a timed event (not all-day events), a card pops up with
its details. It stays until you tap it or the event starts. Pop-ups only
appear on the calendar - while the clock or screensaver is showing, the
bell stands in for them.

## Screen lock

Off until a PIN is set on the config page.

- **Locks** when you tap the padlock, after the *Lock after* minutes
  without a touch, and every time the device restarts.
- **While locked** only the clock or screensaver shows, and reminder
  pop-ups are held back (the bell still shows).
- **To unlock**, touch the screen and enter the 4-digit PIN - it opens the
  calendar as soon as the last digit is right. **✕** goes back to the
  clock; so does leaving the keypad for 30 seconds.
- **Five wrong PINs** in a row disable the keypad for 30 seconds.

It's a lock against casual use, not real security: the PIN is stored in
plain text, including on the SD card backup.

## Settings dialog (gear → Display)

| Setting | Choices |
|---|---|
| Screen timeout | 1, 2, 5, 10, 15 or 30 min, or Never |
| Refresh interval | 1, 2, 5, 10, 15, 30 or 60 min |
| Week/day view start | 4 AM - 10 AM (written 4:00 - 10:00 in 24-hour style) |
| Week/day view end | 5 PM - midnight (17:00 - 24:00 in 24-hour style) |
| Config web password | Sets the password for the config page (below) |

**Save & Restart** applies them. A value set on the
config page that isn't one of these choices appears as an extra entry and is
kept unless you pick something else.

## Config web page

Browse to the device's IP address from any device on the same network and
log in with the config web password (any user name). With no password set,
the page is turned off. Five wrong passwords in a row lock the page out for
30 seconds (longer if you keep guessing, up to 15 minutes) - even the right
password is refused until the time is up, and a restart clears it.
**Save & restart** applies changes. Reload the page
before changing anything - a page left open from earlier saves its old
values back.

**Google service account** - the email and private key that let the
device read your calendars (see the README's *Google Cloud setup*).

**Calendars** - up to 8 rows:

- **Google** or **ICS URL** - a Google calendar ID (your Gmail address for
  your own calendar), which must be shared with the service account; or an
  ICS feed's secret address. ICS feeds don't show repeating events yet.
- **Label** and **colour** - how it appears in the legend and on events.
- **on** - shown when the device starts (the legend chips toggle it after).
- **daily** - fetch only once a day, for calendars that rarely change.

If an ICS address stops returning a calendar (an expired link), the display keeps that calendar's old events and
shows the sync-failed warning instead of an empty calendar. To read your **Facebook events**, use *Add to Calendar*
on facebook.com/events, copy the personal calendar link (keep it private - it contains a key), add it as an
**ICS URL** row and tick **daily**: Facebook can block a link that is fetched every few minutes.

**Home Assistant weather** - **URL** (`http://` and the port, e.g.
`http://192.168.0.10:8123`; blank turns the weather off), **long-lived
access token** (from your Home Assistant profile → Security; blank keeps
the current one), **temperature sensor** (needed: the weather stays off while
it is blank), an optional **second temperature
sensor** (e.g. a local weather station or a feels-like reading) with
**Temperature to show** choosing between them, and the **description
sensor** whose condition picks the icon.

**Weather details** (under the Home Assistant section) - the sensors for
**feels-like**, **wind speed**, **wind gust**, **wind direction** (e.g. NNW),
**wind direction in degrees** (for the arrows on the wind graph - blank means
no arrows), **rainfall** and **air pressure**, the three **indoor air** sensors (carbon dioxide, PM2.5 and the overall rating,
e.g. from an IKEA ALPSTUGA - all optional) and a **carbon monoxide** sensor (ppm; above 20 ppm the clock flashes a red alert), and the **BOM forecast entity
prefix** (e.g. `sensor.myplace_`) the 7-day forecast is read from, and optionally the **total fire ban sensor prefix** - the
page lists the forecast sensors that prefix stands for, just below it, as you
type. Leave one blank to leave that line out of the panel.

**Graphs and the hourly strip** (also under Home Assistant) - **graph line 1**
(blank means the temperature sensor) and **graph line 2** (blank means the BOM
temperature) for the 24-hour graph, with a **legend name** for each (blank
uses the sensor's own name), and the **hourly forecast sensor** that feeds
the next-24-hours strip (blank means no strip).

**Location name** - an optional place name for the weather panel's heading.

**News feeds** - a **label** (up to 13 characters, shown beside the icon) and
an **address** for each of two RSS or Atom feeds: feed 1 at the bottom left
of the clock, feed 2 at the bottom right. A blank address hides that icon.

**Developer** - **Log destination** (`host:port`, e.g. `192.168.1.20:9999`):
sends the device log over Wi-Fi to a computer running
`tools/gcal_remote.py logs`. Blank turns it off. The log isn't encrypted.
The same script can push firmware to the display wirelessly, using this
page's password (see the README, *Wireless logging and updates*). If it
reports "not enough free memory", the display has been running for a week or
more and its memory has fragmented. The script restarts a development-build
display by itself when memory is that low; otherwise restart it by hand (unplug
and replug the power - not gear -> Setup, which erases your settings) and send
the update again.

**Screen lock** - **PIN** (exactly 4 digits; blank keeps the current one),
**Remove the PIN** (turns the lock off), **Lock after** minutes without a
touch (0 = padlock only).

**Other:**

| Setting | Notes |
|---|---|
| Timezone | A POSIX TZ string, e.g. `AEST-10AEDT,M10.1.0,M4.1.0/3` for Melbourne |
| Refresh interval | Seconds between syncs |
| Time format | **12-hour** (2:35 PM - the default) or **24-hour** (14:35). It applies to every time the display shows: the top bar's clock and "updated" time, the ambient clock (in 12-hour style a small AM/PM sits after the minutes), the Day and Week hour lists, event times in Day view, Up next and reminders, the weather panel's heading time, graph axes, low / high / gust times and hourly strip, and the hour choices in the Display dialog |
| Ambient clock style | **Classic** (the big clock - the default) or **Clock, weather and wind compass**: a smaller clock top left with the weather summary, a wind compass with the last 24 hours of wind drawn as short lines from the rim ("wind stick"), a small 24-hour temperature graph, and today's and tomorrow's forecast. Needs the Home Assistant weather settings; tap the weather or compass for the details panel. Saving restarts the display (the **Weather clock** / **Classic clock** button in the gear menu changes it without a restart) |
| Screen timeout | Seconds without a touch before the clock or screensaver; 0 = never |
| Week/day view hours | First and last hour shown in Week and Day view; also when the clock counts as daytime. Plain hours 0-24 on this page, whatever the Time format |
| Calendar cache window | Days back (up to 90) and ahead (up to 365) to fetch |
| Saved links are kept for | Days (1-90, default 14) a link saved with *Save for later* is kept before it expires. The saved links themselves are on the page `/links` (a link to it sits under this field) |

**Backup and restore** (bottom of the page) - *Download backup* saves every
setting, passwords and keys included, to one file encrypted with a passphrase
you choose (12 characters or more, typed twice). *Restore & restart* takes
that file and its passphrase and replaces all the display's settings, then
restarts it; a wrong passphrase or a damaged file changes nothing. Keep the
passphrase safe - it can't be recovered - and use a long one: whoever has the
file can try to guess it. The passphrase and file travel over this page's plain
http connection, so do it on your own network. See the README, *Encrypted
settings backup*, for the details and for reading a backup on a computer.

**Display brightness** - **Minimum brightness in the dark** (10.5% - 30%)
and **Room brightness where full backlight kicks in** (lux).

## First-time setup

On first start, or after gear → Setup, the device creates its own Wi-Fi
network, **GCal-Display-Setup**. Join it, browse to `http://192.168.4.1`,
fill in Wi-Fi and the Google details, and save.

## SD card

With a card in the slot, every restart saves a copy of all settings to
`/gcal/config.json` on it. If the device's own settings are ever wiped (for
example by flashing other firmware), it picks them back up from the card.
The copy includes passwords and keys in plain text - keep the card safe.
