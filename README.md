**Caveat:** Developed in conjunction with Claude AI.  Apologies for its verbosity...

# Google Calendar wall display — Waveshare ESP32-S3-Touch-LCD-7

An ESP-IDF + LVGL project that turns the [Waveshare ESP32-S3-Touch-LCD-7](https://www.waveshare.com/wiki/ESP32-S3-Touch-LCD-7)
(800x480 IPS touch panel) into a wall-mounted calendar, similar in spirit to
the Google Calendar Android app: Month / Week / Day views you can drill into
by tapping a day, an "Up next" list, and multiple calendars shown side by
side, each in its own colour.

This has been built, flashed, and run extensively on real hardware (an
actual Waveshare ESP32-S3-Touch-LCD-7, against ESP-IDF v5.3.2), and is
stable in day-to-day use. Known limitations, bring-up tips for other board
revisions or IDF versions, and the history of the bugs found and fixed
along the way are all collected at the end, under **Known issues and
history**.

> **This is the `with-HA-weather` branch.** It adds to the ambient clock the
> date, the current temperature and a weather icon - tap the weather for
> current conditions, a 7-day forecast and graphs, and from there a radar and
> satellite page. The weather comes from a Home Assistant server on the local
> network (see "Home Assistant weather" and "Radar and satellite" below) and
> depends on one particular home setup - Home Assistant with Bureau of
> Meteorology sensors for a specific town - so it won't work as-is anywhere
> else. `main` is the general-purpose version, with Open-Meteo weather;
> everything else, "On this day" included, is the same on every branch.

## What it does

For a quick tour of using it - every feature, option and setting - see
[USER_GUIDE.md](USER_GUIDE.md).

![Month view](docs/month_calendar.png)
![Up next list](docs/up_next.png)
![Ambient clock](docs/idle_clock.png)

*These and the images below are rendered from the real UI code with invented data (a made-up
town and household) - see [tools/screenshots](tools/screenshots/README.md). Nothing in them is
a real calendar, sensor or place.*

- Pulls events from **multiple Google Calendars** (your primary calendar,
  a family calendar, a work calendar, etc.) and **ICS feeds**, and shows
  each in a colour you pick, with a legend you can tap to show/hide a
  calendar. Any calendar can be marked **daily** to fetch it just once a
  day instead of every refresh cycle (for feeds that rarely change, or a
  flaky host).
- **Month view**: a 6x7 grid with coloured event chips per day; tap a day
  to jump into Day view.
- **Week view**: an hourly grid (6am-10pm by default) across 7 day columns,
  with an all-day-event strip along the top.
- **Day view**: the same hourly grid for a single day, full width.
- **Up next**: a scrollable list of upcoming events across all visible
  calendars, soonest first.
- Auto-refreshes from Google on a timer (default every 5 minutes).
- **Idle screensaver**: three states, driven by the idle timer and the
  presence sensor (see "Presence sensor" below). After a configurable idle
  timeout, the calendar gives way to a big ambient clock - "HH:MM" with
  each digit tinted using the same colours as your own calendars, vivid
  during daylight hours and muted at night (no separate setting for this -
  it reuses the same view_start_hour/view_end_hour that bound the Day/Week
  views) - but only if someone's actually in front of the presence sensor
  at that moment; if not, the display goes straight to sleep instead
  (below). If the clock's showing and presence is then continuously absent
  for 5 minutes, it goes to sleep too. Independent of all of that, the
  backlight's actual physical brightness auto-dims off ambient room light
  whenever a light sensor is fitted (see "Backlight auto-dimming" below) -
  it runs continuously in both the calendar and ambient-clock states, so a
  dark room dims the physical backlight *and* mutes the clock's on-screen
  colours at the same time, from two independent mechanisms. Sleep means
  the backlight actually turns fully off (not just dimmed) and a
  slowly-regenerating noise pattern (anti-image-retention, not just a
  blank screen) replaces whatever was showing - presence returning wakes
  it back to the ambient clock, never straight to the calendar, at
  whatever brightness auto-dimming last computed rather than a flash back
  to full. Only an actual touch brings the calendar back, from any state.
  If the display's been away from the calendar 15+ minutes by the time
  that touch happens, it resets to Month view on today's date rather than
  resuming whatever view/date was showing before - the idea being that
  whatever day or week you were looking at before walking away is unlikely
  to still be what you want to see later. The clock icon in the top bar
  (left of the settings gear) toggles the ambient clock on/off for the
  current session only - toggling it off makes idle timeout go straight
  to the backlight-off sleep state instead, regardless of presence,
  matching the screensaver's pre-clock behaviour. On/off is shown by
  dimming the icon rather than swapping its shape, since there's no
  built-in "disabled clock" glyph to switch to. This is a runtime-only
  switch, not a saved setting: it's always back on after a reboot.
- **Screen lock** (optional): with a 4-digit PIN set on the config page,
  the display locks from the padlock in the top bar, after a set number
  of minutes without a touch, and at every boot. See "Screen lock" below.
- **Weather** (optional, from Home Assistant on this branch): the ambient clock
  shows the date, a weather icon and the temperature; tap the weather for
  current conditions, a 7-day forecast and graphs, and from there the radar and
  satellite page. See "Home Assistant weather" and "Radar and satellite" below.
  An alternative **clock with weather** ambient face (gear menu button, or the
  config page) adds a wind compass with a 24-hour wind stick, a temperature
  graph and the next two days' forecast beside a smaller clock.
- **On this day**: tap the date on the ambient clock for notable events
  in history on today's date, from Wikipedia. See "On this day" below.

## More screens

| | |
|---|---|
| ![Week view](docs/week_view.png) **Week** | ![Day view](docs/day_view.png) **Day** |
| ![Ambient clock at night](docs/clock_night.png) **Ambient clock, after dark** | ![Lock keypad](docs/lock_keypad.png) **Screen lock** |
| ![On this day](docs/on_this_day.png) **On this day** (tap the date) | ![News feed](docs/news_feed.png) **News feed** (corner icon) |
| ![Gear menu](docs/settings_menu.png) **Gear menu** (with its status block) | ![Event details](docs/event_details.png) **Event details** (touch an event in Week, Day or Up next) |

The weather panel (tap the weather on the clock, or the small grey weather icon in the calendar's top bar; `with-HA-weather` branch) scrolls through its sections:

| | |
|---|---|
| ![Weather details](docs/weather_details.png) **Now, today, tomorrow, the week** | ![Hourly forecast](docs/weather_hourly.png) **Hourly strip** (swipe sideways) |
| ![24-hour temperature graph](docs/weather_24h.png) **24-hour graph** | ![Wind graph](docs/weather_wind.png) **Wind with hourly arrows** |
| ![14-day highs and lows](docs/weather_14day.png) **14-day highs and lows** | ![14-day rainfall](docs/weather_rain.png) **14-day rainfall** |
| ![Fire danger outlook](docs/weather_fire.png) **Four-day fire danger and total fire bans** (optional) | |

The satellite-dish icon on the weather panel's heading line opens the **radar and satellite** page (`with-HA-weather` branch): the last hour of rain radar playing as a loop beside the latest satellite image.

![Radar and satellite](docs/radar_satellite.png)

## Hardware

Waveshare ESP32-S3-Touch-LCD-7:

- ESP32-S3, 8MB octal PSRAM, 16MB flash
- 800x480 IPS, RGB565 parallel interface, ST7262 controller
- GT911 capacitive touch (I2C)
- CH422G I2C IO expander for backlight enable, touch reset, the LCD's reset and the TF card's chip-select

The board as sold needs no external wiring at all for display/touch/SD.
Two optional additions — a presence sensor on `GPIO6` (see "Presence
sensor" below) and ambient-light-driven backlight dimming (a wire to a
backlight-driver test point, plus an external light sensor - see
"Backlight auto-dimming" below) — do need it; the firmware degrades
gracefully without either (no presence sensor: idle timeout always goes
straight to sleep; no light sensor: the backlight just stays wherever it
last was, no auto-dimming).

![Wiring added for presence sensing and backlight auto-dimming](docs/wiring.svg)

## Repo layout

```
main/                    app_main: boot sequence, wires everything together
components/
  app_common/            shared app_settings_t config struct (header-only)
  board_bsp/              display + touch + CH422G + LVGL bring-up, plus
                           the backlight's LEDC PWM dimming channel (see
                           "Backlight auto-dimming" below)
  provisioning/            first-boot Wi-Fi AP + web form, NVS config storage,
                           normal-mode Wi-Fi station connect, and the runtime
                           config web page (settings, wireless update, restart
                           in a dev build, encrypted settings backup)
  gcal/                    Google service-account auth (JWT) + Calendar API
                           client + ICS feed client + in-PSRAM event store
  ota_update/              gear -> Update and the wireless-update trigger:
                           esp_https_ota into the spare slot, rollback, and the
                           boot confirmation (see "Wireless logging and
                           updates" below)
  remote_log/              sends the log over UDP to a computer (see "Wireless
                           logging and updates" below)
  rss_feed/                fetches and parses the two news feeds (see "News
                           feeds" below)
  readlater/               the link check every address goes through, and the
                           read-later list (add, expiry, flash form, saved in
                           NVS) - see "Links: QR code and read later" below
  calendar_ui/             the four LVGL screens (month/week/day/up-next)
                           plus the nav rail / top bar / legend shell, the
                           idle-timeout ambient clock, the screen-lock
                           PIN keypad, the settings dialog, and (this branch)
                           the radar and satellite page (ui_radar.c)
  sd_card/                 mounts the TF card slot as FAT at /sdcard, if one
                           is inserted (see "TF/SD card" below); used for a
                           config backup that survives reflashing other
                           firmware onto the board
  presence_sensor/         reads the GPIO6 presence sensor (see "Presence
                           sensor" below); drives the ambient clock's
                           brighten/dim behaviour
  light_sensor/           reads a BH1750 ambient light sensor over I2C
                           (see "Backlight auto-dimming" below); drives
                           the physical backlight brightness
  onthisday/               fetches today's "on this day" history from
                           Wikipedia for the clock (see "On this day" below)
  ha_weather/              (with-HA-weather branch) reads temperature,
                           condition and sun state, plus the weather
                           details panel's readings and 7-day forecast,
                           from Home Assistant's REST API (see "Home
                           Assistant weather" below); also the radar and
                           satellite page's pure-C parts - frame packing,
                           streaming PNG decode, ordering and refresh timing
                           (see "Radar and satellite" below)
  esp_lcd/                 vendored + patched copy of ESP-IDF's own
                           esp_lcd component (overrides $IDF_PATH's) -
                           fixes a real bug in the RGB panel driver, see
                           "Ambient clock digit tearing (fixed)" below
tests/host/              unit tests for the pure-C code (RSS/Atom and ICS
                           parsers, the config page's auth lockout and URL
                           decoding, JWT building, time formatting, text
                           cleaning, the encrypted-backup format, the Home Assistant
                           wind arithmetic, the radar frame code), run on a
                           computer under AddressSanitizer:
                           `make -C tests/host test`
tools/
  gcal_remote.py           wireless log viewer and firmware pusher (see
                           "Wireless logging and updates" below); its logic is
                           tested by test_gcal_remote.py
  gcal_settings.py         reads and writes the encrypted settings backup
                           without the display (see "Encrypted settings backup")
  dev_build.sh             builds the development variant of the firmware
  make_fictional_map.py    draws the fictional radar base maps (three zooms) that ship in the repo
  make_radar_base.py       converts a picture of your own area to a radar base map
                           (see "Radar and satellite" below)
  screenshots/             renders the real UI with fictional data on a
                           computer, for the images in docs/
```

## Building

Requires **ESP-IDF v5.3 or newer** (see "Bring-up troubleshooting" for why).
Follow Espressif's [get-started guide](https://docs.espressif.com/projects/esp-idf/en/stable/esp32s3/get-started/index.html)
to install the toolchain if you haven't already, then:

```sh
cd gcal_display_esp32s3
idf.py set-target esp32s3
idf.py build
idf.py -p /dev/ttyACM0 flash monitor      # adjust the port
```

The first build will download LVGL, `esp_lvgl_port`, and
`esp_lcd_touch_gt911` automatically via the IDF Component Manager (see
`components/board_bsp/idf_component.yml`) — no manual cloning needed.

## First boot: Wi-Fi + calendar setup portal

There are no credentials baked into the firmware. On first boot (or any
time NVS has no valid config), the device starts its own access point:

1. On your phone/laptop, connect to Wi-Fi network **`GCal-Display-Setup`**
   (open, no password).
2. Browse to `http://192.168.4.1`.
3. Fill in the form (see below for where the Google fields come from) and
   tap **Save & restart**.
4. The device reboots and connects to your normal Wi-Fi network.

To re-run the portal later (new Wi-Fi network, new calendar, etc.), tap the
gear icon and choose **Setup**: it asks for confirmation, then erases the saved
settings (the `gcalcfg` NVS namespace) and restarts into the portal. (Make an
*Encrypted settings backup* first if you want to be able to put them back - see
below. `idf.py erase-flash` and a reflash does the same from the computer.)

## Google Cloud setup (one-time, ~10 minutes)

This uses a **service account**, not a personal OAuth login — there's no
browser step on the device itself, and no token to babysit. You grant
access once, by sharing each calendar with the service account's own email
address, the same way you'd share a calendar with a person.

1. Go to the [Google Cloud Console](https://console.cloud.google.com/) and
   create a new project (or reuse one).
2. **APIs & Services → Library** → search "Google Calendar API" → **Enable**.
3. **APIs & Services → Credentials → Create Credentials → Service account**.
   Give it any name (e.g. "calendar-display"). No roles/permissions needed
   at the project level — skip those steps.
4. Open the new service account → **Keys** tab → **Add key → Create new
   key → JSON**. This downloads a `.json` file — keep it safe, it's a
   credential.
5. Open that JSON file. You need two fields out of it:
   - `client_email` — looks like
     `calendar-display@your-project.iam.gserviceaccount.com`
   - `private_key` — a multi-line block starting with
     `-----BEGIN PRIVATE KEY-----`
6. For **each** calendar you want on the display: open
   [Google Calendar](https://calendar.google.com) → that calendar's
   Settings → **Share with specific people** → add the `client_email`
   address from step 5 as a viewer ("See all event details" is enough).
   - For your own primary calendar, the "calendar ID" to enter in the
     setup form is just your Gmail address.
   - For a secondary/family/group calendar, its ID is on the same
     Settings page, under "Integrate calendar" → **Calendar ID**
     (looks like `abcd1234@group.calendar.google.com`).

In the setup portal form:

- **Service account email** → the `client_email` value.
- **Private key** → paste the whole `private_key` value, including the
  `-----BEGIN PRIVATE KEY-----` / `-----END PRIVATE KEY-----` lines,
  exactly as it appears in the JSON file (with real line breaks — if
  you're copying out of the raw JSON where newlines are written as
  `\n`, replace those with actual new lines first).
- One row per calendar: **ID** (from step 6), a short **label**, and a
  **colour** — this is exactly like assigning a colour to a calendar in
  the Google Calendar app. Two checkboxes per row: **on** (whether it's
  currently shown - also toggleable live from the legend) and **daily**
  (see below).
- **daily** (per calendar): tick it for a feed that barely ever changes
  (a public holidays ICS, say) or a third-party host that's flaky and not
  worth hammering. That calendar is then fetched only once per local
  calendar day - on the first refresh cycle on or after local midnight,
  plus once at startup - instead of every `refresh_interval_s`. Its
  events are carried forward untouched on the cycles in between, and a
  failed daily fetch still retries on the next regular cycle (the
  once-a-day quiet only starts after it has actually succeeded that day).
- **ICS feeds that stop working**: if an ICS address answers with something that is not a calendar (an
  expired or revoked link usually gets an HTML page, with HTTP 200), that counts as a failed fetch: the
  calendar keeps its old events, the sync-failed warning shows, and - when only dead feed links failed - the next
  try waits the normal interval instead of the 20-second retry (which would re-ask the same dead link and any
  server that rate-limits). The log says "reply is not an iCalendar feed".
- **Facebook events** can be read as an ICS feed: on facebook.com/events use **Add to Calendar** and copy the
  address of the personal calendar link (it contains a secret key - treat it like a password), then add a row of
  type **ICS URL**. Tick **daily**: Facebook's own file asks for a refresh every 12 hours, and a link polled every
  few minutes has been seen to stop working for a day or more. Facebook's server only completes a TLS 1.2
  handshake with this display, so ICS feed connections are capped at TLS 1.2 (only while a feed is being fetched;
  Google and the news feeds keep TLS 1.3 - see `calendar_crt_bundle_attach()` in
  `components/gcal/gcal_client.c`).
- **Timezone**: a POSIX TZ string. Defaults to
  `AEST-10AEDT,M10.1.0,M4.1.0/3` (Australia/Melbourne). Search "POSIX TZ
  string <your city>" if you need a different one.

Nothing here needs Google's OAuth consent screen to be published/verified
— service-account server-to-server auth doesn't go through that flow, so
there's no "unverified app" warning to fight with.

## TF/SD card

The board's TF-card slot is wired for SPI: `GPIO11`=MOSI, `GPIO12`=SCK,
`GPIO13`=MISO (a dedicated bus — nothing else on the board shares those
three pins), with chip-select on `CH422G_EXIO_SD_CS` (the same I2C IO
expander that drives the backlight and touch/LCD reset), not a native
GPIO. `sd_card_init()` (`components/sd_card/`) mounts it as FAT at
`/sdcard` during boot if a card is present; a missing or unreadable card
is logged and otherwise ignored, not treated as a boot failure — see the
comment in `main/main.c`. Once boot finishes, `sd_card_deinit()` unmounts
it and frees its SPI bus/DMA buffers/GDMA channel again — nothing needs
the card mounted for the rest of the device's uptime (see "Config
backup" below), and holding those resources the whole time was
measurably eating into the internal RAM calendar refresh's TLS
handshakes need.

`sd_card_init()` deliberately leaves `format_if_mount_failed` off: a card
with an unreadable filesystem will fail to mount rather than be silently
erased. Format it FAT32 on a PC first if mounting fails and you want to
use it.

### Config backup

The card is used to back up your saved configuration (Wi-Fi, service
account, calendar list, all the settings-dialog fields) as JSON at
`/sdcard/gcal/config.json`, independent of NVS. The point: if you flash
other/test firmware onto this board and it reuses or wipes NVS, reflashing
this firmware back can pick your calendar config back up from the card on
its own, without re-running the setup portal.

- **NVS is always authoritative when it holds a valid config.** The card
  is only consulted as a fallback, when NVS comes back empty or invalid.
- **The backup refreshes once per boot, not live.** The SD card is only
  mounted in a narrow window early in boot (freed again right after, to
  keep its internal-RAM/SPI-bus footprint off calendar refresh's already
  tight budget — see "TF/SD card" above), so a settings change made
  mid-session can't write straight to it — every settings dialog (the
  on-device gear icon, the LAN config page, the first-boot setup portal)
  already restarts the device right after saving, though, so the backup
  is refreshed within seconds of any real change regardless, on the boot
  that follows. (This used to attempt writing the backup at save time
  directly, which silently failed once the SD-deinit optimization above
  landed — confirmed on-device as exactly why an added calendar
  "disappeared": the NVS save worked, the SD save didn't, silently.)
- No event cache, no logging — this is the card's only use so far.
- Nothing in the app reads or writes anywhere else on `/sdcard` — mounting
  and unmounting are wired up so a future feature can reuse the same
  pin/CS wiring without having to re-derive it.

## Presence sensor

An active-high presence sensor - an LD2410 mmWave radar module, its OUT pin - is wired to `GPIO6` (high = someone's
there, low = clear). `presence_sensor_init()` (`components/presence_sensor/`)
configures it as an input with the **internal pull-down enabled** - on
real hardware this line floats and reads intermittent false "detected"
spikes without it, confirmed by extended monitoring during bring-up. It's
polled (not interrupt-driven) once a second, from the same timer that
drives the ambient clock (see "Idle screensaver" above), which is
plenty of granularity for a presence-driven dim/brighten decision.

No sensor connected reads as a permanent "clear" (GPIO6 pulled low), which
just means the display always settles into full sleep after the usual
delays (see "Idle screensaver" above) - harmless, just not useful.

## Alarm speaker

The alarm (`components/alarm`) plays through an amplifier and speaker on the **UART2** connector: signal on its **TXD** pin
(GPIO43), ground on its GND, with switch **SW1** set to UART2. So that startup messages aren't heard through it, the
serial log comes out of the port labelled **USB** (which SW1 doesn't affect), and the bootloader logs nothing. A short
blip from the chip's own boot ROM remains. The bootloader part takes effect only after flashing over USB; a firmware
upload from the config page does not replace the bootloader. The RS485 connector can't be used for this: its two terminals are one signal, driven by the backlight's GPIO16.

## Backlight auto-dimming

Two physical changes support the auto-dimming feature. A wire now runs
from the ESP32-S3's GPIO16 (previously unused) to a dedicated PWM dimming
test point on the backlight boost driver, soldered on separately from the
CH422G I/O expander's existing backlight-enable line — that line is
untouched from how the board shipped and is still used purely as an
on/off power gate. Separately, a GY-30 (BH1750) ambient light sensor
module has been wired onto the board's existing shared I2C bus (the same
SDA/SCL lines already used by the CH422G expander and GT911 touch
controller), mounted away from the screen so it reads room light rather
than the display's own glow. Together these let the firmware drive real
PWM brightness control and tie it to ambient light, instead of the simple
backlight on/off the board offered out of the box.

![Soldered wire to the backlight boost driver's PWM dimming test point](docs/brightness_solder.jpg)
*Photo: [inytar/waveshare-esp32-s3-touch-lcd-7-esphome](https://github.com/inytar/waveshare-esp32-s3-touch-lcd-7-esphome),
used to locate the test point before soldering.*

Both additions are optional - without either, the firmware just leaves
the backlight wherever it last was (`light_sensor_init()` fails at boot,
logged and not fatal). Specifics worth knowing:

- The GPIO16 test point is a genuine PWM *dimming* input to the backlight
  boost driver (confirmed on real hardware), not an independent supply -
  it only has any effect while the CH422G enable gate is also on.
  `board_bsp.c` drives it via one of the SoC's LEDC PWM channels; see
  `bsp_display_set_brightness_permille()`'s own comment for the
  power-up/power-down sequencing between the PWM duty and the CH422G gate
  (which still provides a true, zero-current off).
- The BH1750 sits at its default I2C address `0x23` (`ADDR` pin
  low/floating, how these modules ship - no collision with the CH422G or
  GT911 already on that bus), reached via `bsp_get_i2c_bus()`.
  `components/light_sensor/` starts it in Continuous High-Resolution Mode
  and polls it once a second, from the same timer that drives the ambient
  clock and presence sensor (`ui_screensaver.c`'s
  `ambient_brightness_tick()`).

The LEDC PWM channel runs at **1220Hz, 14-bit resolution** (16384 duty
steps) - not an arbitrary choice: this matches
[ESPHome's own recommendation](https://esphome.io/components/output/ledc.html)
for LED/backlight dimming specifically, since 1220Hz is where the ESP32
family's LEDC timer can hit its *maximum* duty resolution (14 bits on
S2/S3/C3) against an 80MHz APB clock, rather than trading resolution away
for a higher switching frequency. This isn't just theoretical: an earlier
5kHz/10-bit configuration measured a real, hard cutoff on this specific
board's driver at duty 12/1023 (~1.2%) - 11/1023 simply didn't light at
all - leaving almost no usable dimming range above it ("a bit dimmer,
then nothing" rather than a smooth fade). Moving to 1220Hz/14-bit fixed
that outright.

Raw lux is smoothed with an exponential moving average (so a hand or
shadow briefly crossing the sensor doesn't flicker the screen) and mapped
to backlight duty through a log curve, not a linear one (perceived
brightness is roughly logarithmic) - shaped by two settings, both on the
on-device settings dialog / config web page:

- **Minimum brightness in the dark** (`brightness_min_pct_x10`,
  10.5%-30.0%, stored internally in tenths of a percent since a whole
  percent is too coarse a step at this panel's dim end): the floor the
  backlight settles at in a fully dark room, rather than going to true
  black. The range itself, like the LEDC frequency/resolution above, was
  determined by bisecting on real hardware (with a temporary
  live-test endpoint that applied a duty directly, with no save or
  restart - since removed, as it needed no login) - the panel's *visually
  useful* floor turned out to sit noticeably higher than the raw
  duty-12/1023 driver cutoff mentioned above.
- **Room brightness where full backlight kicks in**
  (`brightness_max_lux`, default 150 lux): at or above this ambient
  level the screen runs at 100%; below it, brightness fades toward the
  floor above on the log curve.

No sensor connected leaves `light_sensor_init()` failing at boot (logged,
not fatal) and the backlight simply staying at whatever brightness it was
last explicitly set to - no auto-dimming, but nothing crashes or hangs
either.

## Wireless logging and updates

For development once the display is mounted away from the computer. Serial
logging and `idf.py flash` over USB keep working exactly as before.

- **Wireless log:** config page -> Developer -> *Log destination*, e.g.
  `192.168.1.20:9999` (this computer), then run `tools/gcal_remote.py logs`
  there. Every log line goes to USB serial *and* UDP; lines logged before Wi-Fi
  is up wait in a 24 KB PSRAM buffer. Costs a few KB of PSRAM and ~3 KB of
  flash, nothing measurable of internal RAM. Unencrypted - LAN only.
- **Update from a file:** config page -> **Firmware update**, choose
  `gcal_display.bin` (the app image from `build/` or `build-dev/`, not a merged
  image), then **Upload and install**. Works with any build. The display checks
  the image and that it is this project's before switching to it, then restarts.
  The display's config web server handles one request at a time, so while the file is being written (20-90 s) the
  page cannot be reloaded and a second upload would only wait behind the first. The page therefore locks the button
  and **Choose file** as soon as you start, says "Sent ... installing" once the browser has finished sending (its
  progress reaches 100% well before the display has finished), warns before you leave the page mid-upload, keeps the
  lock across a reload of the tab (for up to 3 minutes), and after a dropped connection waits 30 s before allowing
  another try. A reply of an error (wrong project, empty file) unlocks it at once.
- **Wireless update:** `GCAL_PASS=<config page password> tools/gcal_remote.py
  ota --device <display IP>` serves `build-dev/gcal_display.bin` and calls the
  config web server's `POST /ota`, which downloads it with `esp_https_ota` on its
  own task and restarts. `/ota` needs the config page password.
  **This needs a development build.** The default build is https-only (the
  download here is plain `http://` from your own computer, with no signature
  check, so it is only safe on a network you trust). Build the development
  variant with `tools/dev_build.sh build` - it adds `sdkconfig.dev`
  (`CONFIG_ESP_HTTPS_OTA_ALLOW_HTTP`) and builds into `build-dev/` with its own
  generated sdkconfig, leaving the default build alone - and send the display a
  dev build each time: a default build won't accept plain-http updates, so
  one wireless update later you'd need USB (or an https:// URL) again. Even a
  dev build accepts `http://` only from `/ota`.
  **Did it take?** The script reads `GET /version` (same password; plain text:
  `version`, `slot`, `uptime_s`, `reset` (why it last restarted), `internal_free` and
  `internal_largest` (bytes)) before sending, and after the download waits for
  the display to come back and checks it reports the version it was sent
  (`project_version` from `build-dev/`), printing `OK: ...` or `FAILED: display is
  running <old version>, not <new>` (exit status 2). A new image that dies early is
  rolled back by the bootloader with no other sign, which used to look like a
  successful flash. The same version and slot are in the gear menu and the boot log.
  **"Not enough free memory just now":** the update task needs a contiguous 8 KB
  block of internal RAM, and after a week or so of uptime the heap can fragment
  until the largest free block is smaller than that (seen at 7.4 days: ~44 KB
  free in total, but a 7 KB largest block). The script retries for 30 s, then
  gives up with that message. Calendar syncs are unaffected; the heap can't be
  defragmented, so a restart is the cure (unplug and replug its power - not gear
  -> Setup, which erases your settings).
  **Automatic restart:** a development build also has an authenticated
  `POST /restart` (same password, same-origin check; not in a default build). Before
  sending, `gcal_remote.py ota` looks at the largest free internal block in `/version`
  and, if it is under 16 KB, restarts the display, waits for it to come back and finish
  its start-up fetches (30 s of uptime) and its largest block to recover to that size (a restart leaves it at
  ~13 KB for the first minute or so, and an update sent then has crashed), then sends. Every update that has succeeded
  came from a freshly restarted display; the ones that crashed in the image check had
  a largest block of 5-7 KB. `--min-largest-kb N` changes the threshold and
  `--no-restart` turns it off. If the display has no `/restart` (a default build, or
  firmware older than this) or refuses it, the script says so and sends anyway.
  The script's logic is tested by `python3 tools/test_gcal_remote.py`.
- **Rollback:** app rollback is enabled. A new image is confirmed 60 s after
  boot (`ota_update_confirm_boot_after`); one that crashes or resets before
  then reverts to the previous image. The first build with rollback enabled
  has to be flashed over USB once (it changes the bootloader).

## Encrypted settings backup

The config page's last section, **Backup and restore**, saves every setting to one file you can keep
anywhere, protected by a passphrase - so a replaced board or a mistaken *Setup* (gear -> Setup erases
the settings) costs a minute rather than re-entering a service-account key. It is separate from the
plain-JSON TF-card copy described under *Config backup*: that one is for the board's own recovery and
isn't encrypted; this one is for you to store, and is.

- **What's in it:** everything the display stores - Wi-Fi password, service-account key, calendars,
  this page's password, the lock PIN, tokens (the Home Assistant one on `with-HA-weather`), feed URLs,
  display options. A backup is therefore as sensitive as the display itself; only the passphrase
  protects it.
- **Making one:** type a passphrase twice (12 characters or more) and press *Download backup*; the
  browser saves `gcal-settings.enc`. Nothing is kept on the display.
- **Restoring:** choose the file, type its passphrase, press *Restore & restart*, confirm. The display
  decrypts and fully checks the file (it must parse and hold a Wi-Fi network, a service account and a
  calendar) *before* it changes anything; a wrong passphrase, a damaged file or one that isn't a backup
  is refused with nothing changed. Only then does it save the settings and restart. Restoring replaces
  all settings, including the Wi-Fi network and this page's password - after a restore to a board that
  has none, you still need the setup portal first, to reach the config page at all.
- **Format:** `GCALSET`, a version byte, the PBKDF2 iteration count, a 16-byte salt, a 12-byte nonce,
  then AES-256-GCM ciphertext and tag. The key is PBKDF2-HMAC-SHA256 of the passphrase (100,000 rounds,
  a second or two on the display); the header is authenticated, so any change anywhere in the file -
  or a different passphrase - fails the same check, and the two are not told apart. A fresh random salt
  and nonce are used every time (the hardware RNG). Files claiming fewer than 10,000 or more than
  1,000,000 rounds are refused.
- **Without the display:** `tools/gcal_settings.py decrypt gcal-settings.enc -o settings.json` (and
  `encrypt` to go the other way; the passphrase from `GCAL_BACKUP_PASS` or a prompt; needs
  `pip install cryptography`). The decrypted file has every secret in the clear (it is written owner-only):
  delete it when done. So a backup stays readable even if this firmware is gone.
- **Limits, plainly:** the passphrase and file cross your LAN over the config page's plain http, like
  the page's own password (see *Security notes*). Someone who gets the file can guess passphrases offline
  as fast as their hardware allows - 100,000 rounds slows that, it doesn't stop it, so use a long,
  unique passphrase and don't keep it with the file. There is no recovery if it's lost. Both routes need
  the page password and share its lockout, but that lockout does nothing against a stolen file.
- **Tests:** `settings_crypt.c` has no ESP-IDF in it and runs in the host tests against vectors made
  by Python's own PBKDF2 and AES-GCM (so the format is checked against something other than itself), plus
  every single-bit change to a file, truncation, bad versions and iteration counts, and the passphrase
  rules. The host tests need mbedTLS: the machine's if it has one (`apt install libmbedtls-dev`), else
  ESP-IDF's copy, built once into `tests/host/build-mbedtls/`. The routes themselves are tested on the
  display, not on the host.

## News feeds

Two RSS 2.0 / Atom feeds, set by address on the config web page (*News feeds*:
a short label and a URL each), opened from an RSS icon in the bottom-left and
bottom-right corners of the ambient clock. `components/rss_feed` fetches them
from `net_task` after the weather and "On this day" requests, one at a time,
every ~20 minutes (a failed fetch is retried after 5); `calendar_ui/ui_feed.c`
shows the list - heading and plain text per item, no images - as a scrolling
overlay like the "On this day" list. A blank address hides that icon.

- **Only https works for nearly every site** - all 15 well-known feeds tried
  redirect `http://` to `https://`; the client follows redirects and verifies
  the certificate with the built-in bundle, like the other HTTPS requests.
- **Reader:** `rss_parse.c` is pure C (no ESP-IDF calls): finds `<item>` /
  `<entry>`, takes `<title>` and `<description>` / `<summary>` / `<content>`,
  unwraps CDATA, decodes entities, strips HTML (escaped or not), collapses
  whitespace and cuts the text at 320 characters with an ellipsis. Tested on
  the host against ABC, BBC, Guardian, SBS, NPR and NYT feeds. Reading stops
  at 160 KB (a 430 KB feed costs time, not memory); 15 items per feed are
  kept (~9.6 KB a feed, PSRAM).
- **Links:** each item's address is kept too - RSS `<link>` (or, failing that, a
  `<guid>` that is itself a web address), Atom `<link rel="alternate" href>` - and
  touching an item opens its link card (see "Links: QR code and read later"). Only a
  plain `http(s)` address that passes `link_url_ok()` is kept (no `javascript:`, no
  user-info, no quotes or angle brackets, at most 199 bytes); an item without one is
  still listed, and a tap on it does nothing. The page's close button (top right)
  closes it, as does a tap on the heading or the empty background.
- **Fonts:** headings and text use gcal_font_20 / gcal_font_14, which cover
  Latin-1, Latin Extended-A, Vietnamese and common punctuation; other
  scripts and emoji show as blanks. The RSS glyph (U+F09E) is in
  gcal_font_icon_clock.
- **Cost:** no new task; the TLS handshake while fetching uses internal RAM
  the same way "On this day" does. The reminder bell moves right of the
  bottom-left icon when feed 1 is set.

## Home Assistant weather (this branch only)

The ambient clock shows the date at the top left (e.g. "Sun, 4 Oct") and,
at the top right, a weather icon and the outside temperature (e.g.
"20.2°C"), all in the colon's colour so they dim with it at night. The
weather comes from Home Assistant's REST API over plain `http://` on the
local network, read by `components/ha_weather/` after each calendar sync.

**Clock and weather face.** An alternative ambient clock, chosen on the config page (*Other* -> *Ambient clock
style*; the classic big clock is the default). A smaller clock, still readable across the room, sits top left with the
date under it, and the front page of the weather displays (`weather-lcd7`) fills the rest: the condition icon and
temperature, the description, feels-like, rain and pressure on the left, and a **wind compass** on the right. The
compass shows the speed in the middle, a dot on the rim where the wind is coming from now (coloured by strength:
light blue, green, orange, red above 11, 30 and 60 km/h), and the **wind stick** - a short line from the rim inwards
for each of the last 24 hours, pointing where the wind came from and reaching further in the stronger it blew, the
older hours dimmer. Gust and the recent trend are under it, then a small **24-hour temperature graph** (the first line of the
weather panel's "Last 24 hours" graph, from the same history, with its Y range and three times), and today's and
tomorrow's forecast along the bottom left.
Bottom centre, on the news feeds' line, are today's fire danger rating and UV maximum from the BOM sensors (tomorrow's rating, marked "Tmrw",
while today's is blank; `fire_danger_1`)
(`<prefix>fire_danger_0`, `uv_max_index_0`, `uv_category_0`, `uv_end_time_0`): in the feeds' dim colour when safe
(fire "Moderate" or "No Rating", UV "Low", or after the sun protection period), otherwise yellow, orange, red or violet
by level. With the **total fire ban sensor prefix** set (`ha_fireban_prefix`, the Victoria Fire Danger integration's
`sensor.<district>_total_fire_ban_` - the `today` and `tomorrow` sensors are read), a small red fire-off icon (Material
Design Icons, U+F1722) shows just left of the fire rating while a total fire ban ("Yes") is declared for the day that
rating is for. An indoor air quality alert takes its place.
It reads only what the weather panel already fetches (current reading, details, 24-hour wind history), so it adds no
requests to Home Assistant, and tapping the weather or compass opens the same details panel. The face can also be
switched from the display itself: the **Weather clock** / **Classic clock** button in the gear menu applies at once with no restart (the clock
overlay's contents are rebuilt in place by `ui_clock_set_style()`) and is saved in the background. Alerts (air quality,
carbon monoxide), the bell and the news-feed icons work as on the classic clock. The face lives in
`components/calendar_ui/ui_clock_wx.c` and is only built when selected; a change on the config page restarts the display, the on-device switch does not.

![Clock and weather face](docs/clock_weather.png)

**Weather warnings.** While a Bureau of Meteorology warning is active, a warning triangle appears top right on this
face (red for a tropical cyclone or tsunami warning, amber otherwise). Tapping it opens a screen with each warning: its title and when it runs out, the areas it is in force for, the
BOM's summary, safety advice and next update. They come from the integration's `<prefix>warnings` sensor, with its
*Warning enrichment* option on, read with one request every ~5 minutes (`components/ha_weather/ha_warnings.c`).

*Cancelled warnings.* A bulletin can keep a warning going in some districts and cancel it in others, and its
overall `phase: cancelled` / severity `CAN` describe the bulletin, not any one area (a real heatwave bulletin carried
both while the warning was still in force for three districts). So the display reads the area statements in the
bulletin's details, one per line: a line that says "cancel" is a cancellation, any other line is a district still in
force. A bulletin counts, and lights the icon, only while at least one district is in force and until its own expiry
time; a bulletin that only cancels, or has expired, does not. The screen says which districts are which, and lists
cancelled bulletins last, dimmed. If a bulletin has no area details (enrichment off or failed) it is still shown, with a
note that it may be cancelled - missing a warning is worse than showing a cancelled one. The optional **forecast district**
setting (*Weather details* on the config page, e.g. `North East`, several separated by commas) goes one step further:
a bulletin that cancels *your* district while it continues elsewhere stops counting. It is only ever used to switch a
warning off when the text says so; a bulletin that never names your district stays active. The BOM's own wording applies:
a warning listed for an area is not proof that your address is affected. The rules are in
`components/ha_weather/ha_warn_calc.h` and tested in `tests/host/test_warn.c`.

![Weather warnings screen](docs/weather_warnings.png)

What it reads:

- **Temperature sensor** (required - the weather stays off while it is blank;
  e.g. `sensor.outdoor_temperature`): a number in °C, shown to one decimal place.
- **Second temperature sensor** (optional, e.g. a local weather station or
  a "feels like" sensor): a radio button on the config page chooses which
  of the two is shown, and only that one is read. With no second sensor
  set, the first is always shown.
- **Description sensor** (optional; e.g. the BOM integration's
  `icon_descriptor` sensor for your location): the Bureau of Meteorology's condition word, such as `mostly_sunny`, used
  only to choose the icon. Conditions without an icon show the
  temperature alone.
- **`sun.sun`**, Home Assistant's built-in sun entity, to choose a day or
  night icon. If it can't be read, the clock's own day hours
  (`view_start_hour`/`view_end_hour`) decide instead.

Setup, on the runtime config page (not the first-boot portal):

1. **Home Assistant URL**, with the port, e.g. `http://192.168.0.10:8123`.
   Leaving it blank turns the whole feature off - no requests, nothing on
   screen. `https://` is refused: a TLS handshake every refresh would eat
   into the internal RAM calendar sync depends on.
2. **Long-lived access token**, created in Home Assistant under your user
   profile > Security. It's never shown on the page again; leaving the box
   blank on a later save keeps the saved one.
3. The sensor entity IDs - the temperature sensor is needed (the weather stays
   off while it is blank), the others are optional - and which
   temperature to show.
4. The **weather details** sensors and the BOM forecast prefix (below).

**Weather details panel.** Tapping the weather on the clock opens a panel
(`components/calendar_ui/ui_weather.c`) with:

- **Now**: the shown temperature, plus the configured feels-like, wind
  speed, gust and direction, rainfall and pressure sensors, each with the
  unit Home Assistant reports for it.
- **Indoor air** (optional): the overall rating, carbon dioxide and PM2.5 of an
  indoor air quality monitor (the three `ha_co2_entity`, `ha_pm25_entity` and
  `ha_aq_entity` settings; written for an IKEA ALPSTUGA, whose entities are
  `sensor.<name>_carbon_dioxide`, `_pm2_5` and `_air_quality`). The line is
  amber when the rating is anything but "good". Home Assistant writes
  micrograms with the Greek mu, which the fonts lack, so it is swapped for the
  Latin-1 micro sign.
- **Carbon monoxide** (optional): a CO sensor in ppm (`ha_co_entity`, e.g. an eWeLink CO alarm's `sensor.<name>_co`),
  added to the end of the same line, which turns amber above 20 ppm.
- **Today and Tomorrow**: a 48px icon, min / max, rain chance and amount
  range, and the long forecast.
- **The next five days**: a 32px icon, the short forecast, min / max, rain
  chance and amount.

The forecast comes from the Bureau of Meteorology integration's numbered
entities, built from one configured prefix: `<prefix>short_text_N`,
`icon_descriptor_N`, `temp_min_N`, `temp_max_N`, `rain_chance_N`,
`rain_amount_range_N` for days 0-6, and `extended_text_0`/`_1` - read from
their `state` attribute, which holds the full forecast, because Home
Assistant cuts every entity's state itself at 255 characters. Nothing that
names a place is preset: the feels-like sensor and the forecast prefix start
blank, and the wind, gust, wind direction, rain, pressure and hourly-forecast
sensors start as common names (`sensor.wind_speed`, `sensor.wind_gust`,
`sensor.named_wind_direction`, `sensor.rain_accumulation`,
`sensor.atmospheric_pressure_msl`, `sensor.weather_data`) that you will want to
change to yours. A blank sensor field leaves its line out.

**Air quality alert.** While the rating sensor's state (`ha_aq_entity`) is "poor", "very_poor" or "extremely_poor" the ambient clock flashes
an amber "Air quality: Poor" at the bottom centre, once a second (shown on even seconds). An unknown or unavailable
sensor, or details more than 45 minutes old, raise no alert - a sensor that has gone offline shouldn't alarm. It needs
the clock to be showing, so it flashes only while someone is at the display (the screen is off when nobody is).

**Carbon monoxide alert.** Above 20 ppm (`HA_CO_ALERT_PPM`) on the CO sensor (`ha_co_entity`) the clock flashes a red
"Carbon monoxide: 35 ppm" just above the air quality one, the same way and with the same rules (an unknown, unavailable
or stale reading raises nothing). Low-battery warnings for the sensor are left to Home Assistant.

All of it - about 50 values - comes back from **one request**: a POST to
Home Assistant's `/api/template` with a Jinja template that renders every
value and unit as JSON (`components/ha_weather/ha_weather_details.c`),
rather than one request per entity. The reply is ~1.2KB, fetched with the
temperature and kept in PSRAM; the panel is built only while it's open. The
template endpoint needs a token from a user allowed to use it (an
administrator's works).

Things to know:

- **The token is stored in plain text** - in NVS, and in the TF card's
  config backup (`/sdcard/gcal/config.json`), the same as the Google
  service account's private key. Treat that card accordingly.
- **Reload the config page before changing anything.** A page left open
  from before the Home Assistant fields were filled in will save them
  blank again - which happened once during testing.
- **Weather never affects calendar sync.** It's fetched after the calendar
  sync has finished, doesn't count towards sync failures or the Wi-Fi
  reconnect logic, and a Home Assistant outage just makes the weather
  disappear once the last reading is 45 minutes old.
- **Memory:** about 2KB less internal RAM free at rest than `main` (measured
  on hardware when the feature was added) - the new settings fields and
  the clock's extra labels. Each
  weather fetch borrows another 0.6-2.4KB for well under a second, after
  the calendar sync has finished, never during it. An hour-long run (13
  calendar syncs, 12 weather fetches, no failures) showed free internal RAM
  flat throughout - no leak.
- **Internal RAM tuning (`with-HA-weather`):** AES runs in software
  (`CONFIG_MBEDTLS_HARDWARE_AES=n`): the hardware unit wants a DMA-capable block of internal RAM for every TLS
  connection, and once that is fragmented (largest block 3-9 KB) Google calendar fetches failed with "esp-aes: Failed
  to allocate memory". The static Wi-Fi receive and transmit buffers are 10 each instead of 16
  (`CONFIG_ESP_WIFI_STATIC_RX_BUFFER_NUM` / `_TX_BUFFER_NUM`, about 1.6 KB each): free internal RAM at the start of a
  calendar sync went from about 22 KB to 42 KB and the largest block from 12 KB to 26 KB. The radar page refuses to
  open (log: "not enough free memory just now") if less than 16 KB internal or 1.8 MB of one PSRAM block is free; the
  latter is briefly not the case while the 7-day history fetches run (up to 640 KB each).

The icons are from Erik Flowers' [Weather Icons](https://github.com/erikflowers/weather-icons)
(font licensed under the SIL OFL 1.1), converted with `lv_font_conv` to
`components/calendar_ui/gcal_font_weather.c` - only the glyphs used. The
condition-to-icon table is `s_weather_glyphs[]` in
`components/calendar_ui/ui_clock.c`; adding an icon means adding its
codepoint there and to the font's `-r` list (the regenerate command is in
the font file's header).

The total fire ban icon is [Material Design Icons'](https://pictogrammers.com/library/mdi/) "fire-off" (U+F1722,
Pictogrammers, Apache-2.0), converted the same way to `components/calendar_ui/gcal_font_icon_fireban.c`.

### Sensor history graphs (end of the details panel)

Four graphs (and the hourly strip) below the forecast, all from Home Assistant's REST history API
(`components/ha_weather/ha_history.c`, plain http on the LAN like the rest):

- **Last 24 hours** - up to two sensors as lines on shared axes, in different
  colours with a legend (blue / orange) and a Now / Low / High line each (a
  low or high from before today's midnight is marked "(yesterday)", as is the
  wind graph's highest gust).
  Line 1 is `ha_graph_entity` (blank = the temperature sensor the clock
  shows); line 2 is `ha_graph2_entity` (blank = the BOM observation,
  `<ha_bom_prefix>temp`). Legend names are the `ha_graph_label` /
  `ha_graph2_label` settings (blank = the sensor's own
  name). Resampled to 96 steps of 15
  minutes, each holding the last value; refreshed every ~10 minutes.
- **Last 14 days - daily high and low** - paired bars per day for line 1's
  sensor (the value is held across midnight), with a labelled scale at every
  gridline and the high / low under each day.
- **Last 14 days - daily rainfall** - from `ha_rain_entity`. That sensor is a
  running total that resets (midnight, and when the station reconnects), so a
  day's rain is the sum of its rises.
- **Hourly forecast strip** (above the 24-hour graph, below the daily rows) - a
  horizontally scrolling strip of the next 24 hours: time, the condition icon
  at 48 px, the forecast temperature, the chance of rain and, when some is
  forecast, the amount. One GET of `ha_hourly_entity` (default
  `sensor.weather_data`, whose attributes are `datetime_N`, `temperature_N`,
  `condition_N`, `precipitation_N`, `precipitation_probability_N` for N = 0-23)
  every ~5 minutes. Drawn by a single custom-draw object, not 24 x 5 labels:
  with the panel open internal RAM is tight. Home Assistant's condition names
  are mapped to the BOM-style icons in `hourly_descriptor()`.
- **Wind - last 24 hours** - speed (blue) and gust (orange) lines from
  `ha_wind_entity` / `ha_gust_entity`, with an arrow per hour above them from
  `ha_wdeg_entity` (wind direction in degrees, default `sensor.wind_direction`):
  each is the speed-weighted vector-mean direction for the hour, pointing the
  way the wind blows, orange when the hour averages 12 km/h or more, a dot when
  calm. Under the graph, "Trending ENE (4h)" is the direction over only the last
  four hours (`HA_WIND_TREND_HOURS`), speed-weighted with calm hours left out.
  The arithmetic is `ha_wind_calc.c`, pure C and host-tested. About 3,400
  speed readings a day, so three fetches of ~200 KB every ~10 minutes.
- **Warning icon** - an amber triangle at the top right of the panel while the
  latest attempt at any history graph or the hourly strip failed or came back
  cut off (the reply must be complete, end `]]`, and a failed half never
  replaces good data).
- Days are bucketed by the display's local midnight. Days before the first
  reading Home Assistant still holds (it purges old history, 10 days by
  default - this install keeps more) show a dash, not a zero. The scan reads
  `"state"` / `"last_changed"` pairs rather than parsing JSON, so nothing big
  is built in RAM; a reply over 640 KB (a very chatty sensor) is refused for
  the 14-day graphs rather than drawn wrongly. The 14-day fetch is ~330 KB
  every ~30 minutes. Typical cost: ~1.1 KB of PSRAM for the 24-hour data and
  ~1 KB for the bars.

## Radar and satellite (this branch only)

The satellite-dish icon on the weather panel's heading line (left of the time) opens a page with the **rain radar** on
the left - the six most recent frames, ten minutes apart, looping oldest to newest over a base map, with a progress bar
and the date and time of the frame on show - and the latest **infrared satellite** image on the right with its time. The
**+** and **-** buttons on the map's top right corner (the level is top left) zoom it in (2x) and out (1/2x, four times the area) from the normal 1x view; the
satellite picture has no zoom. A tap anywhere else closes the page and returns to the weather panel; left untouched for five
minutes it closes itself, and it always opens at 1x.

Everything comes from Home Assistant over plain http; the display never talks to RainViewer or NASA. This is the
Home Assistant side that the [Weather-Display](https://github.com/Zoogara/Weather-Display) project already has in its
`homeassistant/` folder (`radar.yaml`, `satellite.yaml`, `template.yaml`):

- **`sensor.template_weather_display_radar`** with attributes `url1`..`url6` (RainViewer frame URLs, `url1` the newest) and
  `timestamp1`..`timestamp6` (each frame's local time as `1:10 PM` or `13:10`). The frame id is the `/radar/<id>/` part of
  the URL.
- **`sensor.himawari_latest`** whose state is the satellite image's UTC time, `2026-11-22T01:20:00Z`.
- Home Assistant downloads each frame to `/config/www/radar/<id>.png` (RainViewer zoom 6, the normal 1x view) and, for the
  zoom buttons, `<id>_z5.png` (zoomed out, 1/2x) and `<id>_z7.png` (zoomed in, 2x) - the Weather-Display `radar.yaml` does this -
  and the satellite image to `/config/www/satellite.png`, so the display fetches `<HA address>/local/radar/<id>.png`
  (or `_z5` / `_z7`) and `/local/satellite.png` -
  no TLS, no dependence on RainViewer being reachable from the display. (NASA's image server sends no length, which is
  also why Home Assistant fetches it.) Frames are 384x384, RGB(A) 8-bit, not interlaced; the radar window shows the
  middle of the frame scaled 4/3 (the same map scale as RainViewer's old 256 px zoom 7 frame over 2.25 times the area).
  The satellite picture is whatever region Home Assistant saves, 380x330. Rename the entities in `ui_radar.c` if yours differ.

How it behaves:

- **Order.** Frames are only ever shown oldest to newest: they are sorted by their own times (never trusting the order Home
  Assistant lists them in), the list on show is replaced as one step, and a refresh swaps in a new list only once the new
  frame has arrived - so the loop never has a newer frame before an older one. A frame that can't be fetched leaves a gap
  in the loop, never a misordered one, and the status line under the radar says why (`5/6 fetch -404`, `png 3`, `no slot`).
- **Refresh.** RainViewer publishes a frame every 10 minutes and it reaches Home Assistant (and its `/local` copy) about a
  minute later, so while the page is open the display checks at 2 minutes past each 10-minute mark (UTC, so it is right in
  any time zone) and, if the new frame isn't there yet, every 45 s after that, up to six times. It fetches only the frames
  it doesn't already hold - normally one - and the satellite when its time has changed. The first open fetches all six, and
  shows each as it arrives. Nothing is fetched while the page is closed; the frames are kept for two minutes after it closes
  (so opening it again is instant) and then freed.
- **Zoom.** Only the zoom on show is held, so memory doesn't change. Pressing **+** or **-** swaps the base map at once,
  abandons any download in progress (the frames being fetched are for the old zoom), drops the frames and fetches the six for
  the new zoom, which appear as they arrive, oldest first, so the order guarantee holds. It takes about as long as the page's
  first opening. Closing the page, or the screen going to sleep, puts it back to 1x. RainViewer has no zoom 8, so 2x is the
  limit. All three zooms use the same crop: the frames are all 384 px and centred on the same point.
- **Speed.** The loop steps every 700 ms with the newest frame held for two extra steps, as on the ESPHome page this was
  modelled on. A step expands the next frame (about 55 ms on the display) and draws it (about 90 ms).
- **Memory.** About 1.2 MB of PSRAM while open, allocated as one block (the working image 376 KB, the satellite 251 KB, the
  frames as lossless 8-bit indexed images at about 72 KB each, plus spare slots); a few hundred bytes of internal RAM and one
  parked task. It refuses to open - with a short note on screen - if PSRAM is too short. The three base maps (one per zoom,
  250 KB each) are constants in flash.
  A frame's PNG is decoded **a row at a time** on the ROM's miniz (`ha_radar_png.c`, `ha_radar_inflate_rom.c`): a 32 KB window
  and two rows, packed straight into the frame's slot. (LVGL's own PNG decoder, lodepng, decodes to a whole image beside the
  inflated scanlines - about 1.2 MB for a frame - and failed with "memory allocation failed" once PSRAM was fragmented;
  that is why it isn't used.) Syncs are held while the page is open, like the other panels.
- **Tested.** The pure-C parts - packing a frame, expanding it with the 4/3 premultiplied bilinear scale (alpha within one
  level of Pillow's resize), the PNG decoder (byte for byte against raw frames, multi-chunk, RGB, truncated and corrupt files),
  the URL/time parsing, the ordering and the refresh schedule - are in the host tests. The ROM inflate wrapper and the page
  itself are tested on the display.

**The base maps.** The repository ships three *fictional* maps (`components/calendar_ui/radar_base_z5.rgb565`, `_z6` and `_z7`
for 1/2x, 1x and 2x, drawn by `tools/make_fictional_map.py`: the same made-up towns, rivers and roads at three scales, a ring at
the centre for your location), so a fork carries nothing about where anyone lives. To use real maps of your own area, make a
380x330 picture for each zoom at the same scale and centre as the frames (the Weather-Display project's
`tools/make_radar_base.py` makes exactly these from map tiles), convert each with
`python3 tools/make_radar_base.py picture.png --zoom 6 --local` (and `--zoom 5`, `--zoom 7`) and re-run cmake: the build uses a
`radar_base_zN.local.rgb565` in preference when there is one, and git ignores them, so a private map is never committed. A zoom
with no local map keeps the fictional one. (Each picture is raw RGB565, 250,800 bytes, embedded in flash and drawn from there.)

## On this day

Tapping the date on the ambient clock opens a scrolling list of notable
events from history for today's date (`components/calendar_ui/ui_history.c`)
- the year, a heading (the main Wikipedia article involved) and a one-line
description of each. A tap or a minute untouched closes it, back to the
clock.

The list is Wikipedia's editor-curated "selected" events for the date,
from its REST API (`feed/onthisday/selected/MM/DD`,
`components/onthisday/`), fetched once a day after a calendar sync and
retried every 30 minutes if it fails. It asks for the **local** date
explicitly - an earlier candidate feed, dayinhistory.dev, only offers
"today" in UTC, which in Australia means yesterday's events until late
morning. The response is ~190KB because it carries summaries of every
linked article; it's received and parsed in PSRAM and only ~15KB of entries
is kept (the year, heading, one-line description and the article's address). Wikimedia asks API
clients to identify themselves, so requests carry a User-Agent with this project's GitHub address.
Touching an entry opens its link card (see "Links: QR code and read later"); the close button at the
top right closes the list.

## Links: QR code and read later

![The link card: a QR code for the article, Save for later and Close](docs/link_card.png)

There is no browser on the display, but the article can be opened on another device. Touching an
item on the news-feed or "On this day" page (`components/calendar_ui/ui_link.c`) opens a card with
the item's address as a **QR code** - scan it with a phone camera and the article opens there - the
title, the address in small type, and two buttons: **Save for later** and **Close**. (Because a tap
on an item now opens the card, those two pages have a close button at the top right; a tap on the
heading or the empty background still closes them, as does a minute untouched.)

- **The card is built once, at startup,** and then only hidden and shown (like the event details
  card), with its text shown from fixed buffers, so a tap allocates nothing - LVGL's malloc assert
  would reboot the device if an allocation failed at that moment. The code is drawn straight from the
  encoder's module grid by one custom-draw object (one rectangle per run of dark modules), not an
  object per module and not a canvas. The encoder is Nayuki's QR Code generator (MIT), which LVGL
  bundles; its two 408-byte work buffers are in PSRAM. Version 10 at medium error correction holds 213
  bytes, more than the longest address kept (199), at 4 px a module (260 px) on the smallest code.
  Checked by rendering the card on the host and decoding the picture with an independent QR reader
  (macOS's CoreImage): a short address and a 199-character one both decode exactly.
- **While the card is open** `calendar_ui_panel_open()` is true, so syncs wait (as for the other
  panels); it closes after a minute untouched, and when the display goes to the clock or sleep.
- **Save for later** adds the link to the read-later list: up to 20, newest first, the same link saved
  twice moves to the top (and its life starts again), and when the list is full the oldest goes. Each
  link lives **read_later_days** (config page, *Other*; 1-90, default 14) from the moment it was saved,
  then disappears - pruned at boot, after each sync and whenever the list is looked at. Links saved
  before the clock was set (right after power-up, before the first network time) start their life when
  the clock first allows it; nothing is ever expired on a clock that isn't set.
- **The list is kept in flash** (its own NVS entry, `gcalrl`, not the settings JSON - so gear -> Setup
  doesn't erase it, and the settings backup doesn't include it): a versioned, CRC-checked form that is
  refused wholesale if anything is wrong (wrong version or checksum, a length that overruns, an address
  `link_url_ok()` rejects), in which case the list starts empty. It is written from a short-lived task
  with an internal-RAM stack, like the settings save (a flash write disables the cache, which a PSRAM
  stack can't survive); a failed write is retried after the next sync.
- **The saved links are on the config web page,** `http://<display>/links` (same password; there is a link
  to it under *Saved links are kept for* on the settings page): each link with its source, how long ago it
  was saved and how many days it has left, a **Remove** button and **Clear all**. Nothing is stored on the
  computer or phone you view it from.
- **Links come from outside, so they are treated as untrusted** (see "Security notes"): only addresses
  that pass `link_url_ok()` are ever shown as a QR code or printed as a link, everything is HTML-escaped,
  a link opens in a new tab with `rel="noopener noreferrer"`, and the Remove button carries the entry's
  saved time as well as its position, so a page left open can't delete the wrong link after the list has
  changed. The pure-C parts - the address check, the list (add, duplicates, the cap, expiry with a fake
  clock, removal) and its flash form (every single changed byte and every truncation is refused) - and the
  RSS link extraction are in the host tests.
- **Memory:** the card and its buttons are about a dozen LVGL objects, built once (the same order of
  internal RAM as the event details card); the list is 6 KB of PSRAM; each feed grows by ~3 KB and
  "On this day" by ~5 KB of PSRAM for the addresses.

Two general changes came with it: the 14px and 20px fonts gained Latin-1
accented letters and typographic punctuation (dashes, curly quotes), which
Wikipedia text is full of - accented calendar event titles benefit too; and
mbedTLS's receive buffer went from 8KB to the TLS maximum of 16KB
(`CONFIG_MBEDTLS_SSL_IN_CONTENT_LEN`), since Wikipedia sends full-size
records - costing PSRAM only, as mbedTLS allocates from there.

## Event details

![Event details card](docs/event_details.png)

Touching an event in the **Week**, **Day** or **Up next** view opens a card with its title, when, calendar,
location and description (`components/calendar_ui/ui_detail.c`). Month view keeps its tap-opens-the-day. How
it is built, because internal RAM is the constraint here:

- **One card, built once at startup on `lv_layer_top()` and then only hidden and shown** (like the reminder
  card), with its text in PSRAM buffers shown via `lv_label_set_text_static()`. A tap allocates nothing.
  LVGL's malloc assert reboots the device on a failed allocation, so building a pop-up on demand - right
  when a sync may have taken the memory - is the risky way, and creating and deleting objects of varying
  sizes also fragments the heap (the thing that makes a week-old display refuse a wireless update). The
  permanent cost is about 2KB of internal RAM for the card's objects.
- **No callback per event.** A view tags each block, chip or list item with `ui_detail_tag()`: the event is
  copied into a 96-entry PSRAM table and its index kept in the object's `user_data`; the object bubbles its
  CLICKED event to one container per view that has the shared handler. The copy is the event as drawn, so a
  sync landing afterwards can't change what a tap shows.
- **While the card is open, `calendar_ui_panel_open()` is true**, so the network task holds the calendar sync,
  the weather fetches, "On this day" and the news feeds (the existing `wait_for_panels()`, capped at 150 s);
  the card closes after a minute untouched like the other panels, and whenever the display goes to the clock
  or screensaver or a view is redrawn. A sync already running when you tap isn't interrupted, which is why a
  tap also checks the largest free internal block (3KB) and quietly skips if it's smaller.
- **Location and description live in a text pool, not in `gcal_event_t`.** The event store keeps two buffers
  of 2000 events (published and next-sync); ~300 bytes of text per event inside them would have cost ~1.9MB of
  PSRAM. Instead each buffer has a 192KB text pool (swapped with the events on publish), and an event holds an
  offset and the pool's generation. `event_store_detail_get()` refuses an offset from another generation, so a
  sync between a copy and a lookup can't hand back another event's text. Total PSRAM for events is now about
  1.1MB (it was 0.7MB).
- **Fetching:** Google's `events.list` also asks for `location` and `description`; a page is capped at 768KB
  and, if exceeded (one calendar with enormous descriptions), fetched again without descriptions. ICS feeds'
  `LOCATION` and `DESCRIPTION` are read (inside a `VALARM` they are ignored - an alarm's text used to be able
  to replace the event's). Text is cleaned by `gcal_clean_text()` (pure C, host-tested): tags dropped, `<br>`/
  `<p>`/`<li>` to line breaks, entities decoded, typographic quotes and dashes made plain, cut on a UTF-8
  boundary.

## Screen lock

Optional, and off until a PIN is set. On the runtime config page, under
**Screen lock**:

- **PIN**: exactly 4 digits. The box is never filled in again once saved;
  leaving it blank keeps the saved PIN, and the "Remove the PIN" checkbox
  turns the lock off entirely (no padlock icon, no auto-lock).
- **Lock after this many minutes without a touch**: 0 means only the
  padlock locks it.

While locked, the calendar is never shown - only the ambient clock or the
screensaver, following the usual presence rules - and reminder pop-ups are
held back (the clock's bell still shows). The display also comes up locked
after every restart, so a power cycle doesn't get past it.

Touching the locked display brings up a PIN keypad over the clock. The
right PIN goes straight to the calendar; the ✕ key, or 30 seconds without
a touch, closes the keypad and stays on the clock. Five wrong PINs in a row
disable the keypad for 30 seconds. The keypad is created only when it's
shown and deleted afterwards, so it costs no RAM the rest of the time.

The PIN is stored in plain text in NVS and in the TF card's config backup:
with only 10,000 possible PINs, hashing it wouldn't stop anyone who can read
the card. It's a casual-access lock for a wall display, not protection for
anything sensitive - the config web page (its own password) is unaffected.

## Customizing

- **Refresh interval / fetch window**: the "Refresh interval" field (setup
  portal and config page) and the config page's "Calendar cache window" (days
  back and ahead: `fetch_past_days` / `fetch_future_days`, default 14 and 60,
  at most 90 and 365 - see `app_settings.h`).
- **Time format**: `clock_24h` in `app_settings_t`, set on the config page
  (*Other* -> Time format; 12-hour with AM/PM by default). Every time the UI
  shows goes through `tfmt_*()` in `time_fmt.c` (pure C, unit-tested in
  `tests/host`), so there is one place to change a time's look. The ambient
  clock's font (`gcal_font_clock`) only has digits and ":", so in 12-hour style
  its AM/PM is a separate small label in the 20px font. A change restarts the
  device, so nothing re-formats live.
- **Ambient clock style**: `clock_style` in `app_settings_t` (0 = classic, 1 = clock, weather and wind compass; absent
  or any other value = classic), set on the config page (*Other* -> Ambient clock style). The second face uses
  `gcal_font_clock_md` (128px digits and ":") and `gcal_font_temp` (48px digits, ".", "-", the degree sign and "C"),
  both generated with `npx lv_font_conv` from the bundled Montserrat-Medium like `gcal_font_clock` (the options are in
  each file's header). `tools/screenshots` renders it with `./render out wx`.
- **Week/Day hour range**: `view_start_hour`/`view_end_hour` in the setup
  portal or settings dialog (default 6am-10pm). The same two hours also
  decide the ambient clock's day/night colour boundary (see "Idle
  screensaver" above) - there's no separate setting for that.
- **Week starts Monday**: `ui_start_of_week()` in `ui_time.c` — flip to
  Sunday-based by changing the `mon_offset` calculation if you'd rather
  match the US convention.
- **Colours/theme**: `components/calendar_ui/include/ui_theme.h`.
- **Screen timeout / idle screensaver**: `screen_timeout_s` in the setup
  portal or settings dialog (0 disables it). How long away from the
  calendar (ambient clock and/or sleep, combined) before a touch resets to
  today/Month instead of resuming the prior view: `LONG_SLEEP_RESET_MS` in
  `ui_screensaver.c` (default 15 minutes). How long the ambient clock
  shows before giving up on presence and going to sleep (backlight off):
  `PRESENCE_AWAY_SLEEP_MS` in `ui_screensaver.c` (default 5 minutes).
- **Backlight auto-dimming curve**: the dark-room floor and the "full
  brightness" ambient-light threshold are both settings-page sliders (see
  "Backlight auto-dimming" above) - `brightness_min_pct_x10` and
  `brightness_max_lux` in `app_settings.h` for the defaults/valid ranges.
  How quickly readings smooth out (`LUX_EMA_ALPHA`), how large a change is
  worth actually writing to the backlight (`BRIGHTNESS_DEADBAND_PERMILLE`),
  and the flat-floor threshold at the very bottom of the sensor's own
  range (`LUX_DARK_FLOOR`) are all in `ui_screensaver.c`, not exposed as
  settings - they shape the curve's responsiveness rather than its
  endpoints, and haven't needed hardware-specific tuning the way the
  endpoints themselves did.

## Bonus: adding Google Tasks to a calendar feed, without OAuth

Google Tasks has no ICS feed of its own, so this display can't read it
directly. The workaround: a small Google Apps Script mirrors your Tasks
into a dedicated Google Calendar (as all-day events, checkbox-prefixed),
which you then add here as a normal calendar or ICS source.

### Prerequisites

- A Google account containing your Google Tasks and Google Calendar.
- Access to Google Apps Script.

### Step 1: Create a dedicated calendar for tasks

1. Open Google Calendar in your web browser.
2. In the left sidebar, find **Other calendars**, click the **+** icon,
   and select **Create new calendar**.
3. Name the calendar **Task Sync** and click **Create calendar**. (This
   must match `CALENDAR_NAME` in the script below exactly.)

### Step 2: Retrieve the secret iCal address

1. Under **My calendars** on the left, hover over **Task Sync**,
   click the three dots, and select **Settings and sharing**.
2. Scroll down to the **Integrate calendar** section.
3. Locate the **Secret address in iCal format** field.
4. Copy the entire URL (e.g.
   `https://calendar.google.com/calendar/ical/.../basic.ics`).

### Step 3: Create and deploy the Google Apps Script

1. Navigate to [Google Apps Script](https://script.google.com) and click
   **New project**.
2. Clear any default code in the editor and paste the following script:

```javascript
function syncTasksToCalendar() {
  // CONFIGURATION
  const CALENDAR_NAME = "Task Sync";
  const DAYS_LOOKBACK = 30;  // Past completed tasks window
  const DAYS_LOOKAHEAD = 30; // Future tasks window

  // 1. Get the destination calendar
  const calendars = CalendarApp.getCalendarsByName(CALENDAR_NAME);
  if (calendars.length === 0) {
    Logger.log("Calendar not found! Make sure the name matches exactly.");
    return;
  }
  const calendar = calendars[0];

  // 2. Define date boundaries
  const now = new Date();
  const pastDate = new Date();
  pastDate.setDate(now.getDate() - DAYS_LOOKBACK);
  const futureDate = new Date();
  futureDate.setDate(now.getDate() + DAYS_LOOKAHEAD);

  // 3. Clear existing calendar events in the date window to prevent duplicates
  const existingEvents = calendar.getEvents(pastDate, futureDate);
  for (const event of existingEvents) {
    event.deleteEvent();
  }

  // 4. Fetch all user Task Lists
  const taskListsResponse = Tasks.Tasklists.list();
  const taskLists = (taskListsResponse && taskListsResponse.items) || [];
  if (taskLists.length === 0) return;

  for (const taskList of taskLists) {
    // Fetch incomplete tasks due up to futureDate
    const incompleteResponse = Tasks.Tasks.list(taskList.id, {
      showCompleted: false,
      showHidden: true,
      dueMax: futureDate.toISOString()
    });
    const incompleteTasks = (incompleteResponse && incompleteResponse.items) || [];

    // Fetch completed tasks updated/completed within the past 30 days
    const completedResponse = Tasks.Tasks.list(taskList.id, {
      showCompleted: true,
      showHidden: true,
      completedMin: pastDate.toISOString()
    });
    const completedTasks = (completedResponse && completedResponse.items) || [];

    // Combine both task arrays into one list to process
    const allTasks = incompleteTasks.concat(completedTasks);

    for (const task of allTasks) {
      if (!task.title) continue;

      const isCompleted = task.status === "completed";
      // Select Unicode character: U+2611 (☑) for completed, U+2610 (☐) for incomplete
      const symbol = isCompleted ? "☑" : "☐";
      // Determine the event date:
      // - For completed tasks: use completion date or due date (fallback to today)
      // - For incomplete tasks: use due date (fallback to today)
      let targetDateString = isCompleted ? (task.completed || task.due) : task.due;
      let eventDate = targetDateString ? new Date(targetDateString) : new Date();

      // Ensure the task falls within our 30-day lookback/lookahead window
      if (eventDate >= pastDate && eventDate <= futureDate) {
        calendar.createAllDayEvent(`${symbol} ${task.title}`, eventDate, {
          description: task.notes || ''
        });
      }
    }
  }
}
```

   Each run wipes the `Task Sync` calendar's events in the ±30-day window
   and rebuilds them from scratch, so there are never duplicates. It
   walks every task list, taking incomplete tasks due within the next 30
   days and tasks completed in the last 30, and writes each as an all-day
   event titled `☐ <task>` or `☑ <task>` (the display renders those
   checkbox glyphs natively). The `Tasks.Tasklists.list()` /
   `Tasks.Tasks.list()` responses are each null-guarded, so an account
   with no task lists, or a list that returns no items, is skipped
   cleanly rather than throwing.

3. Enable the Google Tasks API service:
   - In the left panel, click **Services** (**+**).
   - Select **Google Tasks API** from the list and click **Add**.
4. Save the project by clicking the **Save** (disk) icon.
5. Click **Run** at the top menu to execute the script once manually.
6. When prompted, click **Review Permissions**, select your Google
   account, click **Advanced**, and grant access.

### Step 4: Configure automatic background execution

1. In the left menu of the Apps Script interface, click **Triggers**
   (alarm clock icon).
2. Click **Add Trigger** in the bottom right corner.
3. Configure the trigger parameters:
   - Choose which function to run: `syncTasksToCalendar`
   - Select event source: **Time-driven**
   - Type of time based trigger: **Minutes timer**
   - Select minute interval: **Every 15 minutes** (or **Every 30
     minutes**)
4. Click **Save**.

### Step 5: Add it to the display

"Task Sync" is a calendar in your own Google account, so - unlike a
calendar someone else owns and won't share - the simplest path is to add
it as a normal **Google**-source calendar rather than an ICS feed:
share it with the service account's email address exactly as described
in "Google Cloud setup" above, then add its **Calendar ID** (Settings
and sharing → Integrate calendar → Calendar ID, right next to the secret
iCal address from Step 2) as a calendar entry in the setup portal or
config web page. This reuses the service-account auth already set up for
your other calendars, with no separate feed-fetching code path involved.

If you'd rather not share it with the service account, the secret iCal
address from Step 2 works too - add it as an **ICS URL**-source calendar
instead, no sharing required. Either way, pending tasks show up
prefixed with ☐ (U+2610), completed ones with ☑ (U+2611).

## Security notes

This is a hobby appliance for a home network you trust. It is **not hardened against a hostile
network or against someone who can touch the hardware**. What that means in practice:

- **Secrets are stored in plain text.** The Wi-Fi password, the Google service account's private
  key, the Home Assistant token (`with-HA-weather`), the config-page password, the lock PIN and any
  secret feed URLs are in the device's flash (NVS), unencrypted - there is no flash encryption or
  secure boot - and again in the **TF-card backup** `/sdcard/gcal/config.json`, which is the same
  JSON, rewritten on every boot (the card is only mounted briefly at boot). Anyone with the board,
  the flash chip or the card can read all of it. Use a *dedicated, read-only* Google service
  account and share only the calendars you want shown; give Home Assistant its own user for the
  token; take the card out after setup if you don't need the backup.
- **The config web page** (runs only if you set a password) uses HTTP Basic over **plain HTTP** -
  anyone on your network can read the password and the settings. Saving settings, starting an
  update, the backup and restore, and the dev-build restart refuse requests from other web sites (Origin check), and saved values are HTML-escaped
  when shown. The password is compared in constant time, and wrong guesses are throttled: after 5
  failures in a row every request gets `429 Too Many Requests` (with a `Retry-After` header) for
  30 s - even one with the right password - and each further wrong guess locks it out for twice as
  long, up to 15 minutes; a correct password resets the count. The counter lives in RAM only, so a
  restart clears it, and it is **per device, not per client**: anyone on your network can keep the
  page locked against you for up to 15 minutes at a time (the display itself is unaffected). Use a
  strong, unique password, don't stay logged in, and keep the device on a network you control.
- **The encrypted settings backup** (config page -> *Backup and restore*) protects its file with a
  passphrase (AES-256-GCM, PBKDF2-SHA256), but the passphrase and the file cross the LAN over the
  page's plain http. A stolen file can be guessed at offline, so the passphrase has to be long. See
  *Encrypted settings backup*.
- **The setup portal is an open access point.** On first boot, or after *Setup*, the device runs
  `GCal-Display-Setup` with no Wi-Fi password and serves its setup page over plain HTTP on
  `192.168.4.1`, so the Wi-Fi password and service-account key you type are sent unencrypted. Do
  setup with nobody else in Wi-Fi range; it only runs until setup is finished.
- **Firmware updates** are https-only by default (the certificate is checked against ESP-IDF's
  bundled root certificates), but images are **not signed** and an uploaded or downloaded image is trusted
  completely: install only files you built or trust. A *development* build additionally accepts a
  plain-http URL from the authenticated `/ota` trigger - never use one on a network you don't
  trust (see *Wireless logging and updates*). Rollback protects against a build that doesn't boot,
  not against a malicious one.
- **The wireless log** is off unless you set a destination. It is unencrypted UDP and includes
  calendar IDs, the Home Assistant address on errors and event counts. Passwords, tokens, the PIN
  and secret iCal URLs are not logged, but send it only to a computer you trust.
- **Home Assistant** is reached over plain `http://` on your LAN (an `https://` address is refused
  to spare the memory a TLS session costs), so the token travels unencrypted. **Open-Meteo**
  (`main`) is plain http too, but carries no secrets. Everything else - Google, Wikipedia, news
  feeds, iCal feeds, updates - uses TLS with certificate verification and no insecure shortcuts.
- **The screen lock** is a 4-digit PIN with a lockout after 5 wrong tries (see *Screen lock*). It
  keeps casual passers-by off the calendar; it is not a security boundary - the PIN is stored in
  plain text and it doesn't protect the config page, the USB port or the card.
- **Saved links** (read-later) come from news feeds and Wikipedia, so they are untrusted input: only plain
  `http(s)` addresses without user-info, quotes, angle brackets or control characters are kept, shown as a
  QR code or printed on the `/links` page (HTML-escaped, `rel="noopener noreferrer"`). The page needs the
  config password and its buttons carry the same cross-site check as the other forms. The QR code and the
  list only ever hold an address and a title - no credentials.
- **Physical access is full access:** USB and the card expose everything above.

Report a problem privately - see [SECURITY.md](SECURITY.md).

## License

Apache License 2.0 - see [LICENSE](LICENSE) and [NOTICE](NOTICE). Third-party code, fonts and
data (including the licences and attributions you must keep if you redistribute firmware) are
listed in [THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md).

## Known issues and history

The project is stable in daily use; nothing below affects normal
operation. This section is for anyone modifying the firmware or porting
it to a different board revision or IDF version.

### Known limitations

- **Event cap**: up to 2000 events in total across all calendars per
  sync (Google calendars are fetched 250 per page, following
  `nextPageToken`, so a single busy calendar isn't truncated at 250). The
  fetch window is set on the config page - 14 days back and 60 ahead by
  default, up to 90 back and 365 ahead. A wider window means more pages,
  so a longer sync, but no extra internal RAM: the event store's buffers,
  the response text and the JSON parsing all live in PSRAM. Hitting the
  cap is logged as a warning naming the calendars cut short or skipped -
  it isn't shown on screen, and doesn't count as a failed sync (that would
  retry every 20 seconds forever); narrow the window if you see it.
- **Legend toggle isn't persisted** — hiding a calendar via the legend
  chip is a live UI filter that resets on reboot (all calendars fetched
  every cycle either way, so this is instant either way).
- **TF/SD card is only used for a config backup, nothing else yet** — see
  "TF/SD card" below. No event cache, no logging - `sd_card_init()`'s
  mount is otherwise idle once boot finishes (and is in fact deinited
  right after boot, freeing its SPI bus/DMA resources — see below).
- **Firmware updates are manual and unsigned** — upload a `.bin` from the config
  page's **Firmware update** section (or have `/ota` fetch one by URL); it goes into
  the spare `ota_0`/`ota_1` slot and the display restarts into it
  (`components/ota_update/`). There's no automatic checking, version comparison or
  image signing, and the config page is plain http, so use a trusted network.

### Bring-up troubleshooting

Things most likely to need a tweak on real hardware, roughly in the order
you'd hit them:

1. **`esp_lcd_rgb_panel_config_t` field names** (`lcd_panel_init()` in
   `board_bsp.c`): the RGB panel config struct in `esp_lcd_panel_rgb.h`
   has had minor field reshuffles across IDF releases (e.g. exactly
   which fields live directly on the struct vs. nested under `.flags`).
   If a field name doesn't compile, check the struct definition shipped
   with your IDF version and adjust - the set of fields being configured
   (timings, data width, frame buffer count/placement, pin numbers)
   is stable even if a name or two moves.
2. **`esp_lcd_new_panel_io_i2c()` signature** (`components/board_bsp/board_bsp.c`,
   `touch_init()`): written for ESP-IDF ≥5.3, which takes the
   `i2c_master_bus_handle_t` from `i2c_new_master_bus()` directly. Older
   5.2.x builds used a different signature. If this doesn't compile,
   check `esp_lcd_panel_io_i2c.h` for your installed IDF version.
3. **`lvgl_port_add_disp_rgb()`** (`lvgl_init()` in the same file): the
   exact struct fields on `lvgl_port_display_rgb_cfg_t` have shifted
   across `esp_lvgl_port` releases. If it doesn't compile, check the
   README/example in whatever version the component manager pulled
   (`managed_components/espressif__esp_lvgl_port/`), or fall back to the
   generic `lvgl_port_add_disp()` with the same `lvgl_port_display_cfg_t`.
4. **Picture doesn't show your UI at all — screen cycles through solid
   colour bars/blocks instead**: this means the panel never left its own
   built-in test pattern, regardless of anything happening on the
   LVGL/software side (a rendering bug would show a *distorted version* of
   your UI, not a clean colour-bar cycle that's completely unaffected by
   what you draw, or by RGB timing changes). On real hardware this turned
   out to be a missing physical reset pulse: this board's RGB panel has its
   own reset line wired through the CH422G expander (`CH422G_EXIO_LCD_RST`,
   EXIO3) rather than an ESP32 GPIO, and `esp_lcd`'s RGB panel driver has no
   `reset_gpio_num` field of its own to handle that automatically. Without
   `lcd_reset_pulse()` (called from `bsp_display_init()` before
   `lcd_panel_init()`) the panel simply never came out of reset, no matter
   what RGB timing values were used. This was found by cross-referencing a
   working ESPHome config for this exact board, which declares an explicit
   `reset_pin` under its CH422G `io_ex` hub that this firmware had no
   equivalent of.
5. **Picture shows your UI but shifted, rolling, has noise, or jitters**:
   with the reset pulse above in place, `lcd_panel_init()`'s RGB timing
   values are what's left to tune. The values currently in `board_bsp.c`
   (12.9MHz pclk, hsync/vsync pulse=2, all porches=4, `pclk_active_neg =
   false`, from a community report for this exact panel/pinout —
   lvgl_micropython repo, discussion #333) tested rock solid on real
   hardware; a working ESPHome config for this same board (16MHz pclk,
   hsync pulse/back/front = 4/8/8, vsync pulse/back/front = 4/16/16,
   `pclk_active_neg = true`, also noted in that comment) had occasional
   jitter on the same unit. If you still get jitter, that ESPHome
   alternative or the underlying community report are the best next things
   to try, not blind guessing at new values from scratch — and that report
   also found this panel tolerates pixel clocks up to ~12.9MHz but starts a
   slow rightward "creep" at 13.0MHz and above. If the picture is otherwise
   stable but shows brief horizontal jitter/wobble rather than a steady
   drift or colour bars, that's more likely PSRAM bus contention than a
   timing problem, since both frame buffers live in PSRAM
   (`.flags.fb_in_psram = true`). This firmware already scans out through
   internal-RAM bounce buffers to prevent exactly that (see "Display
   tearing during calendar syncs (fixed)" below). If you change that setup,
   keep `CONFIG_SPIRAM_XIP_FROM_PSRAM` enabled alongside it: without PSRAM
   XIP, ESP-IDF's own RGB LCD driver docs warn bounce-buffer mode "CAN NOT
   work if we disable the cache of the external memory, via e.g. OTA or
   NVS write to the main flash", and in practice it panics (`Cache disabled
   but cached memory region accessed`) the moment Wi-Fi does its NVS write
   at boot. If stray lines of pixels flicker instead, the bounce-buffer
   refill is running late - check the 64-byte data cache line and `-O2`
   settings in `sdkconfig.defaults` are still in effect.
6. **Colours look swapped/wrong (e.g. red and blue swapped)**: check
   `s_lcd_data_gpios[]` in `board_bsp.c` against the "ESP32-S3 ↔ LCD"
   pin table on the [Waveshare wiki page](https://www.waveshare.com/wiki/ESP32-S3-Touch-LCD-7) —
   the array is ordered blue-LSB→red-MSB (B3..B7, G2..G7, R3..R7) to
   match that table, which is the standard convention for this
   `esp_lcd_panel_rgb` config, but double-check.
7. **Backlight stays off / touch doesn't respond**: the CH422G register
   addresses and EXIO-bit-to-pin mapping in `ch422g.c` come from the
   community-maintained ESPHome CH422G driver (WCH's own datasheet is
   Chinese-only and thin on I2C protocol detail), not from Waveshare's
   demo source directly. If EXIO1 (touch reset) / EXIO2 (backlight)
   don't do what's expected, check Waveshare's own
   `ESP32-S3-Touch-LCD-7-Demo` repo (linked from the wiki page) for
   their exact expander init sequence.
8. **Wrong calendar/timezone displayed**: double check the POSIX TZ
   string — a wrong DST rule silently shifts events by an hour for part
   of the year rather than erroring out.
9. **A hard abort inside `spi_flash_disable_interrupts_caches_and_other_cpu()`
   (or any "Cache disabled but cached memory region accessed" panic) the
   first time a new background task does a raw NVS/flash write**: that
   kind of write needs the calling task's *own stack* to be in internal
   RAM, not PSRAM — PSRAM itself is briefly unreachable while the flash
   cache is disabled for the write, so a task whose stack lives there
   can't safely be the one doing it (or receiving an interrupt while it's
   in progress). This project already puts a couple of tasks' stacks in
   PSRAM on purpose, specifically to keep internal RAM free for exactly
   this kind of operation elsewhere (see `net_task`'s creation comment in
   `main/main.c` and `lvgl_init()`'s in `board_bsp.c`) — but the first time
   *any new* task you add does its own NVS/flash write (a settings save, a
   first-time driver init that touches its own NVS blob — Wi-Fi's own
   `esp_wifi_init()` hit this on-device, the very first time it ever ran),
   check what stack that task is running on before assuming it's a logic
   bug. Fix is always the same: split that one write onto a small,
   short-lived task with a plain (`xTaskCreate`, internal-RAM) stack — see
   `reconfigure_task` in `calendar_ui.c`, `save_task` in `config_web.c`, or
   `wifi_bringup_task` in `main.c` for three examples of the same pattern.
10. **`main_task` hangs forever after boot, tripping the task watchdog
    every few seconds with `IDLE0` never getting to run**: if this
    started after adding a forced `lv_refr_now()` (e.g. to fix tearing
    somewhere — see the dual-framebuffer note under item 5 above), check
    whether that code path can run as part of the *very first* screen
    ever shown (`calendar_ui_init()`'s own initial view selection, before
    LVGL's own redraw timer has ticked even once) — calling
    `lv_refr_now()` synchronously that early deadlocked inside LVGL's
    buffer-sync logic on-device. `select_view_force_redraw()` in
    `calendar_ui.c` is deliberately called only from *interactive*
    view-switch call sites (a nav rail tap, drilling into a day, waking
    from a long sleep), never from the startup path, for exactly this
    reason.

None of these are architectural problems — they're exactly the kind of
"tune the board bring-up constants" work you'd expect when porting to a
7" RGB panel for the first time, just called out explicitly instead of
left for you to discover blind.

### Fixed issues

Bugs found and fixed on real hardware, kept here because the reasoning
behind several non-obvious settings lives in them.

#### update_title() boot-time crash (fixed)

`calendar_ui.c`'s `update_title()` calls `lv_refr_now()` twice, synchronously,
as part of its own dual-framebuffer sync dance (documented in its own
comment) - and it runs unconditionally on every `select_view()` call,
including the one at boot, inside `calendar_ui_init()`. That's exactly the
category of problem `select_view_force_redraw()`'s own doc comment already
warned about: calling `lv_refr_now()` before LVGL's redraw timer has ticked
even once wedges LVGL's buffer-sync logic, because nothing's ready yet for
the synchronous `refr_sync_areas()`/`lv_draw_sw_buffer_copy()` path it
forces. `select_view_force_redraw()` was deliberately never called that
early for exactly this reason, but `update_title()` wasn't written with the
same guard, since it's called from many more places than just view
switches.

First seen (2026-09-05) as a non-self-recovering watchdog hang - this
board's task watchdog isn't configured to reset on timeout, so it needed a
manual reset. Seen again (2026-09-09) as a hard `Guru Meditation Error:
Cache disabled but cached memory region accessed` panic instead - same root
cause hit at the same call site, just a different failure mode depending on
what else was going on at that exact moment (in this case, right at boot,
likely mid something else in the early-flash-cache-sensitive window).

Fixed by gating `update_title()`'s two `lv_refr_now()` calls behind a new
`s_boot_forced_redraw_ok` flag, set `true` right after
`calendar_ui_init()`'s own initial `select_view()` call returns. Before
that point a plain `lv_obj_invalidate()` (no forced synchronous refresh) is
enough - nothing's been shown on screen yet at boot, so there's no stale
second buffer to catch up on, and the next regular LVGL timer tick paints
the very first frame correctly on its own. Every other caller of
`update_title()` runs after that flag flips, so this only changes behaviour
during the exact narrow window that was actually unsafe.

#### Unsynchronized LVGL construction at boot (fixed)

A recurring `Guru Meditation Error: Core 0 panic'ed (LoadProhibited)`,
always inside LVGL's own periodic redraw pass (`_lv_disp_refr_timer` →
`layout_update_core`, recursing several levels deep into the object tree)
but always in a *different* leaf function - `lv_obj_get_child_cnt()`,
`get_prop_core()` (a style property read), `lv_obj_get_scroll_bottom()`,
`lv_obj_scrollbar_invalidate()` - with no single obviously-wrong call site
in common between occurrences. First seen once, then recurring more often
(three times in one short burst) during 2026-09-09's testing.

Two theories were tested and ruled out before finding the real cause,
each still worth keeping in mind for anything similar in the future:

- **Heap corruption** (an out-of-bounds write or heap-metadata corruption
  making the object tree's own memory garbage) - ruled out by briefly
  enabling `CONFIG_HEAP_POISONING_COMPREHENSIVE`, which wraps every heap
  block in canary bytes and fully verifies heap integrity on every
  malloc/free/realloc. It never caught a corruption event before two
  further crashes while it was on - a genuinely useful negative result,
  since a real overflow or metadata corruption would have aborted
  immediately with a precise stack trace pointing at the actual bad
  write. (Heap poisoning has real overhead - enough, on this board's
  already-tight internal-RAM budget, to break TLS certificate
  verification on calendar sync. Not something to leave on; re-enable
  only to chase something similarly corruption-shaped, then turn it back
  off.)
- **A stale pointer to a validly-freed object** - `ui_settings_dialog.c`
  turned out to have a real, separate bug matching this shape exactly:
  four places (`pw_confirm()`, `pw_dismiss()`, `cancel_cb()`, `save_cb()`)
  called `lv_obj_del()` on a dialog *synchronously, from inside a click
  handler on that dialog's own child button* - a well-known LVGL
  foot-gun (their own docs: use `lv_obj_del_async()`, not `lv_obj_del()`,
  for exactly this case, since LVGL's input-device/event-dispatch
  machinery can still reference the object after the callback returns).
  Fixed by deferring each delete-and-redraw sequence through
  `lv_async_call()` instead. A real bug worth having fixed regardless,
  but *not* this crash's actual cause - it kept recurring even after this
  fix, including on fresh boots where no dialog had ever been touched.

The real cause: `calendar_ui_init()` builds the **entire** UI - nav rail,
top bar, legend, all four views, the ambient clock overlay - running in
`app_main()`'s own task, with no `bsp_lvgl_lock()` held at all. By the
time it runs, `board_bsp.c`'s `lvgl_init()` (called earlier, from
`bsp_display_init()`) has already started `esp_lvgl_port`'s background
task, which independently calls `lv_timer_handler()` on its own loop from
the moment it's created - including LVGL's own periodic layout/redraw
pass over whatever object tree exists at that instant. Two unsynchronized
tasks touching the same object tree is a textbook LVGL thread-safety
violation: LVGL's own task could walk into an object mid-construction,
its children or style list not yet linked up, and read garbage - which
exactly explains the symptom (a different leaf function each time,
whichever object happened to be mid-construction when the race hit) and
its rarity/inconsistency across boots (purely a timing race).

Fixed by wrapping `calendar_ui_init()`'s entire body in
`bsp_lvgl_lock()`/`bsp_lvgl_unlock()`. `bsp_lvgl_lock()` is `esp_lvgl_port`'s
own mutex (`lvgl_port_lock()`), the identical one its background task
already takes non-blockingly (`lvgl_port_lock(0)`) before each
`lv_timer_handler()` call - so holding it for the whole init just makes
that task skip a few cycles and retry, no deadlock risk. Confirmed on real
hardware: no recurrence since, and boot completes measurably faster too
(the background task no longer wastes cycles contending on a half-built
tree).

#### Calendar sync hardening: partial calendars, PSRAM and response size (fixed)

A review of the sync code (October 2026) found and fixed:

- **A calendar that failed partway through its pages was stored as if
  complete** - just its earliest events, with no warning icon and no short
  retry. A calendar now only counts as fetched when its last page arrives;
  otherwise what it added is rolled back and it's counted as failed.
- **A failed calendar disappeared** from the display until its next
  successful fetch. Its previously stored events are now carried forward
  (stale beats missing), while the sync is still flagged as partial.
  Tested on hardware by forcing page 2 of a calendar to fail: the earlier
  page's events were discarded, the calendar's previous 106 events were
  kept, the total stayed at 219, and the 20-second retry ran.
- **JSON parsing used up internal RAM**: cJSON's allocations now go to
  PSRAM (`cJSON_InitHooks()` at the top of `app_main()`).
- **Responses carried far more than the parser reads.** Requests now ask
  Google for only the needed fields (`fields=` in `fetch_one_calendar()`),
  cutting each page by about 80% (102.8KB to 20.1KB for one calendar,
  same events) and the boot sync from 31.6s to 8.2s.
- **Publishing a sync copied and sorted ~336KB under the lock the UI takes
  on every query.** The event store now keeps two PSRAM buffers and swaps
  them, sorting beforehand.
- **Five static per-view event arrays took 26,880 bytes of internal
  RAM.** They're now one shared buffer in PSRAM (`ui_event_scratch()`).
- Smaller: hitting the event cap is logged; a calendar is skipped rather
  than requested when there's no room left; pagination stops after 20
  pages; an over-long request URL fails cleanly instead of being sent cut
  short.

Measured on hardware, with the calendar on screen: internal RAM free at
the start of a sync went from about 32KB to about 59KB, and the lowest
point during a sync from about 4-8KB to about 20-36KB. `log_heap_state()`
now reports each sync's own low point, from the heap's low-water mark.

#### Crash right after the SD card mounted at boot (fixed, most likely by the above)

From early September an intermittent crash hit on roughly a quarter to
two-fifths of boots, right after "TF card mounted", inside LVGL's own
background redraw. It always recovered through the panic handler's
automatic reboot within about a second. Stack size, heap corruption, an
NVS-vs-LVGL-task race and the SD SPI clock speed were all ruled out, and
the leading theory was a GDMA channel clash between the SD SPI bus and the
RGB panel.

It hasn't been seen since the unlocked-UI-construction fix above (9
September): 24 consecutive fully logged boots in late September and early
October, none crashing - at the old rate, the chance of that is about 1 in
1000. The likely explanation: straight after the card mounts, boot writes
the config backup, unmounts the card and calls `calendar_ui_init()` - the
function that used to build the whole UI without holding the LVGL lock
while LVGL's background task was already redrawing. A crash in the redraw
pass "right after the SD card mounted" is exactly where that race would
strike. Not proven directly, but nothing else in the SD path changed.

The one-second settling delay before mounting the card in `app_main()`
stays: with no delay at all, mounting straight after the display comes up
crashes every time, which is a separate, confirmed effect.

#### Ambient clock digit tearing (fixed)

The ambient clock's once-a-minute digit change used to occasionally show a
single frame of visible tearing before settling on the correct new time.
Extensive on-device correlation testing (logging which of the RGB panel's
two physical framebuffers each redraw landed in, then deliberately
shifting where those buffers land in PSRAM and swapping which one LVGL
calls "buf1" vs "buf2") showed the tearing tracked one specific physical
framebuffer slot - `rgb_panel->fbs[0]` - regardless of its PSRAM address
or which LVGL buffer role currently pointed at it, which ruled out both a
memory/alignment explanation and an LVGL/`esp_lvgl_port`-level one.

The actual bug: ESP-IDF's own RGB LCD driver
(`esp_lcd_panel_rgb.c`'s `lcd_rgb_panel_try_restart_transmission()`, gated
by `CONFIG_LCD_RGB_RESTART_IN_VSYNC`) restarts the GDMA chain via a single
link hardcoded to `fbs[0]` on every VSYNC, regardless of which buffer was
actually current - so with two frame buffers, every VSYNC-triggered
restart silently re-anchored the scan-out back to `fbs[0]`'s stale content
whenever the most recent redraw had actually landed in the other buffer.
Simply disabling `CONFIG_LCD_RGB_RESTART_IN_VSYNC` "fixed" the flash but
traded it for a worse, permanent ~300px horizontal shift (this flag turns
out to be genuinely needed on this board/timing, guarding against a real
GDMA-vs-LCD-FIFO desync) - so the real fix is a vendored, patched copy of
the whole `esp_lcd` component under `components/esp_lcd/` (project-local
`components/<name>` overrides `$IDF_PATH/components/<name>` of the same
name - ESP-IDF's own documented mechanism for exactly this), which builds
one restart link per frame buffer instead of one hardcoded to slot 0 and
selects among them by `cur_fb_index` at restart time. See that file's own
header comment for the full patch writeup. `CONFIG_LCD_RGB_RESTART_IN_VSYNC`
stays enabled with this patch in place - do a clean `idf.py fullclean`
before rebuilding after pulling this component in fresh, so CMake actually
picks up the local override instead of a previously-cached SDK path.

Maintenance cost: any future `esp_lcd` fix or security patch from an
ESP-IDF upgrade needs to be manually re-applied to this vendored copy too
- it won't pick them up automatically. If Espressif ever fixes this
upstream, drop `components/esp_lcd/` and go back to the SDK's own copy.

#### Calendar sync reliability (internal-RAM headroom) (fixed)

Intermittent calendar refresh failures (`ESP_ERR_HTTP_FETCH_HEADER`,
`ESP_ERR_HTTP_CONNECT`, `PK verify failed` certificate errors, even the
occasional truncated/`bad JSON in response`) - reproducible enough across a
long overnight test (2026-09-09/10) to rule out simple bad luck, but
resistant to some of the obvious suspects: a manual device reset didn't
fix it, neither did switching the router's Wi-Fi channel. Heap poisoning
(see the boot-crash section above) was briefly re-enabled to check for a
leak and found none - total free heap stayed essentially flat for hours.

The actual driver: **which display state is active**. This board's
internal RAM is tight enough (~45-63KB free depending on state - see
`CONFIG_MBEDTLS_SSL_IN_CONTENT_LEN`'s own comment for the ~45-55KB
threshold TLS certificate verification needs) that whichever view is
currently on screen (Month/Week/Day/Up next, all rendered as LVGL objects
- event bars, badges, chips) measurably eats into the same budget TLS
handshakes need, and the ICS calendar specifically (a fresh handshake to a
different host, not reusing an already-warm connection the way the four
Google Calendar API fetches do) was the first thing to become flaky when
that budget got tight. Confirmed directly on real hardware: internal RAM
free jumped by ~14KB the instant the active view's content was released
(entering the ambient clock or sleep screen), and a previously-failing ICS
fetch succeeded on the very next cycle with no other change.

Three changes, together:

- **Shared LVGL styles.** Every view (`ui_month.c`, `ui_week.c`,
  `ui_day.c`, `ui_upnext.c`) plus the top bar's calendar legend
  (`calendar_ui.c`) used to set every style property - radius, background
  opacity, font, even text colour where there were really only ever two
  possible values - directly on each event bar/chip/label object,
  individually, every single time that content was rebuilt (every sync
  cycle, every view switch). In LVGL 8, each of those calls that hits an
  object with no matching style yet allocates that object its own
  dynamically-sized "local style" out of internal RAM (small allocations
  are kept off PSRAM entirely by `CONFIG_SPIRAM_MALLOC_ALWAYSINTERNAL`).
  Properties that are actually constant now live in a handful of static
  `lv_style_t`s per file, attached via `lv_obj_add_style()` - free beyond
  a pointer, instead of paying for a fresh local style on every object,
  every cycle. Only genuinely per-object properties (mainly `bg_color`,
  one of many per-calendar colours) stay direct per-object calls.
- **Sync no longer skips while the display's asleep or showing the
  ambient clock.** `calendar_ui_is_asleep()` covers both those states, not
  just the deeper backlight-off sleep - so with presence continuously
  detected, this used to mean *hours* with zero network activity at all.
  `main/main.c`'s `net_task()` now syncs on its normal schedule regardless
  of display state; `calendar_ui_refresh()`/`calendar_ui_notify_sync_failed()`
  touching LVGL objects that just aren't currently visible costs nothing
  that matters next to the fetch itself.
- **A touch waking the display no longer forces an extra sync.** It used
  to: `ui_screensaver.c`'s `go_calendar()` set the same event bit
  `calendar_ui_request_sync()` uses for the settings page's manual
  "tap the updated-HH:MM-label" gesture, which `net_task()` treated as
  "go sync right now." But `go_calendar()` already repopulates the view
  from `event_store`'s own cached data first (no network involved), and -
  now that sync never stops running in the background - that data is
  never more than `refresh_interval_s` stale to begin with. Forcing an
  *extra* fetch right at the exact moment the view was being reconstructed
  was actively harmful, not just redundant: it collided a fresh TLS
  handshake with precisely the moment internal RAM was tightest. The
  manual force-sync tap still works exactly as before - only the implicit
  touch-wake stopped triggering one.
- **A lightweight keep-alive**, `main.c`'s `keepalive_probe()`: a plain
  TCP connect-then-close (no TLS, no data) to the same host calendar sync
  talks to, roughly once a minute during whatever of the wait between
  sync cycles is still otherwise completely idle. Added on a theory (a
  connection sitting silent for minutes at a stretch being more exposed
  to router-side connection-tracking/ARP staleness than one with regular
  traffic) that didn't end up being the main driver - internal RAM
  headroom was - but it's cheap, harmless, and logs only on failure, so
  it was left in as a genuinely useful diagnostic even after the real
  cause was found.

Confirmed on real hardware afterward: the "view active" internal-RAM
baseline that used to sit around ~44-45KB now typically sits around
~57-58KB (matching the "view released" level from before), a deliberate
worst-case stress test (every calendar enabled, a busy month, a forced
sync) still succeeded cleanly even at its own tighter ~45-46KB moment, and
a long run of sync cycles across every display state and several touch
wakes came back clean throughout.

#### Syncs failing permanently until reboot (fixed)

After the event reminder pop-up, the ambient clock's bell and the header
clock were added, the device would sync fine for a while and then fail
every sync, for hours, until rebooted - `PK verify failed FFFFBD70` (TLS
certificate verification running out of memory) on every attempt, even
though the display itself kept working.

The cause was internal RAM again, from a different angle: every sync
re-rendered the active calendar view even while the ambient clock was
covering it, and a rendered view costs roughly 12KB of internal RAM - right
when the TLS handshake needed it most. The earlier build showed the same dip
but recovered; the new features' extra 3-4KB tipped it into never
recovering.

Fixed in two parts:

- **No rendering behind the clock.** `calendar_ui_refresh()`,
  `calendar_ui_notify_sync_failed()` and `calendar_ui_sync_today()` still
  store the new data but skip rebuilding the view while
  `calendar_ui_is_asleep()`; `calendar_ui_restore_active_view()` paints
  the latest data when a touch brings the calendar back. The extra render
  on wake isn't noticeable.
- **mbedTLS allowed into PSRAM.** Covers the remaining case, a sync while
  the calendar is actually on screen. First internal-first with PSRAM
  fallback (`CONFIG_MBEDTLS_DEFAULT_MEM_ALLOC`), since fully-PSRAM TLS
  made the display jitter at the time; now fully PSRAM - see "Display
  tearing during calendar syncs" below.

Verified over 22.5 hours: 266 of 266 syncs succeeded, no certificate
failures, one boot.

#### Wi-Fi connected but passing no traffic (fixed)

On a multi-node mesh network, the device occasionally lost all
connectivity for about ten minutes at a time - DNS lookups timing out
(`getaddrinfo() 202`), "no route to host", and the device unpingable from
the LAN - while the Wi-Fi association itself stayed up, with no disconnect
or beacon loss. Every outage was on the same mesh node, which the device
had joined simply because it was the first one heard.

Fixed in `components/provisioning/wifi_sta.c` and `main/main.c`:

- **Join the strongest node.** `WIFI_ALL_CHANNEL_SCAN` with
  `WIFI_CONNECT_AP_BY_SIGNAL`, instead of ESP-IDF's default fast scan,
  which takes the first access point it finds for the SSID.
- **Reconnect after repeated dead syncs.** If 5 sync cycles in a row fail
  completely (`WIFI_RECONNECT_AFTER_FAILED_CYCLES`),
  `wifi_sta_force_reconnect()` drops the association; the normal
  disconnect handler then re-scans and rejoins, possibly on a different
  node. This path has been built but hasn't yet been exercised by a real
  outage.
- **Measure the link, and move off a node that isn't working**
  (2026-10-06). The strongest node turned out to be the bad one more often
  than not - at full signal, while local traffic crawled at 300-2000ms a
  ping, or failed to connect at all. Before each sync,
  `wifi_sta_check_link()` sends five pings to the gateway; if 2 or more are
  lost or the average is over 150ms, it avoids that node for an hour, scans
  for the SSID and pins the connection to the strongest remaining node.
  With no other node it stays put. The pin is released after 3 failed
  reconnects in a row (or by the forced reconnect above), so a pinned node
  that disappears can't strand the device. Tested on hardware by forcing a
  switch: the scan found 6 nodes, and it moved to the next strongest and
  reconnected in about 3 seconds.

#### Display tearing during calendar syncs (fixed)

The RGB panel's DMA used to read both frame buffers straight out of PSRAM,
so any heavy PSRAM traffic elsewhere - a calendar sync's TLS, HTTP and JSON
work - could starve it, and the picture tore or jittered for a couple of
seconds on every sync that happened while the calendar was on screen.
Moving mbedTLS's allocations into PSRAM made this much worse; keeping them
internal-first made it tolerable but not gone.

Fixed with **bounce buffers** (`bounce_buffer_size_px` in `board_bsp.c`'s
`lcd_panel_init()`, plus `bb_mode` on the `esp_lvgl_port` side): the LCD
DMA now scans out of two small (10-line, 16KB each) internal-RAM buffers
that an interrupt refills from the PSRAM frame buffer, so PSRAM contention
no longer reaches the display. That needed three supporting changes, all
found on real hardware:

- `CONFIG_SPIRAM_XIP_FROM_PSRAM` - without it, any flash write (Wi-Fi's NVS
  write at boot, a config save) disables the PSRAM cache under the refill
  interrupt and panics with `Cache disabled but cached memory region
  accessed`.
- A fix to the vendored `esp_lcd` patch (see "Ambient clock digit tearing"
  above): in bounce-buffer mode only one DMA restart link exists, so the
  VSYNC restart must not index it by frame buffer.
- 64-byte data cache lines and `-O2` (`CONFIG_ESP32S3_DATA_CACHE_LINE_64B`,
  `CONFIG_COMPILER_OPTIMIZATION_PERF`) - with 32-byte lines and `-Og` the
  refill occasionally ran late and stray lines of pixels flickered in the
  left quarter of the screen.

The bounce buffers cost 32KB of internal RAM, so the internal-RAM figures
quoted in "Calendar sync reliability" above are no longer current. mbedTLS
now allocates from PSRAM (`CONFIG_MBEDTLS_EXTERNAL_MEM_ALLOC` - safe again
now that PSRAM traffic can't disturb the display), which leaves roughly
20KB of internal RAM free at the low point of a sync with the calendar
showing. Verified over a 14-hour run: 167 syncs, no failures.
