<p align="center">
    <picture>
        <source media="(prefers-color-scheme: dark)" srcset="assets/logo/logo-dark.png">
        <source media="(prefers-color-scheme: light)" srcset="assets/logo/logo-light.png">
        <img alt="esPINDMD" src="assets/logo/logo-light.png">
    </picture>
</p>

esPINDMD is a clock and GIF player combination for playing Pinball animations.

## Features

esPINDMD supports the following features:

- Support for ESP32-S3 based boards with octal PSRAM
- Easy to assemble and setup
- Random or sequential GIF playback
- Clock with ten built-in fonts, from bold FreeFont faces to pixel and segment display fonts, sized to fit the matrix
- Wi-Fi support including support for a fully local setup
- Support for MQTT including Home Assistant auto discovery
- MQTT over TLS and an HTTPS web interface, with certificates imported by copy and paste
- Support for over the air updates compatible with Home Assistant
- Optional automatic dimming using a BH1750, LTR-303 or LTR-329 light sensor
- Optional DS3231 real time clock or the onboard PCF85063 of the Waveshare ESP32-S3-RGB-Matrix, keeping the time without network

## Setup the development environment

The project is a regular [PlatformIO](https://platformio.org/) project. On Nix, `nix-shell` provides PlatformIO along with all other tools used by this project.

```
pio run -e adafruit_metro_esp32s3                 # build the firmware
pio run -e adafruit_metro_esp32s3 -t upload       # build and flash the firmware
pio device monitor                                # open the serial console
```

The available environments are `adafruit_metro_esp32s3`, `waveshare_esp32_s3_rgb_matrix` and `esp32-s3-devkitc-1`. `esp32-s3-devkitc-1` is a generic environment for other ESP32-S3 boards meeting the [minimum requirements](#minimum-requirements) with 8MB of flash, e.g. those with an ESP32-S3-WROOM-1-N8R8 module. Its default pins are listed in [`esp32-s3-devkitc-1_config.json`](configurations/esp32-s3-devkitc-1_config.json). The code is formatted using `make format`.

## Setup the esPINDMD

The esPINDMD can be set up in two ways, which can also be combined:

- **Wi-Fi setup portal**: Without a configured network, the esPINDMD opens the Wi-Fi network `esPINDMD-xxxxxx` for 180 seconds, where `xxxxxx` is the end of its MAC address. The password is generated randomly on every boot and shown on the matrix as well as on the serial console. Connect to it and open `http://192.168.4.1` to select a network.
- **Serial console**: The menu described below is available a few seconds after powering on, also while the setup portal is open. This includes the Wi-Fi credentials (`network/wifi`) as well as the pins of the matrix and the SD card.

GIFs are played from the `gif` directory of the SD card, including all sub directories. The directory is created on boot if it is missing. The esPINDMD keeps an index of all GIFs (`.gifindex` in the root of the SD card), which is rebuilt on boot whenever the `gif` directory changed and is used to play them in random order. Setting `application/gif/random` to `Sequential` plays them in the order of the index instead, with MQTT enabled this can also be changed using the `GIF order` select in Home Assistant. Without a SD card, the esPINDMD runs as a clock only.

Before each GIF, the time is shown for `application/clock/show/time` seconds and the date for `application/clock/show/date` seconds (5 each by default, 0 to 3600). `0` skips the screen, e.g. to only play GIFs. If nothing is left to show, e.g. both are `0` and there are no GIFs, the matrix stays dark. The date is skipped until the time is known. Changes apply right away, also to the screen currently shown. With MQTT enabled, both show up as the `Time duration` and `Date duration` numbers in Home Assistant.

### Time and date format

`application/clock/format/time` and `application/clock/format/date` set how the time and the date are shown, in the syntax of `strftime` that Home Assistant templates use as well. The `-` flag leaves out the leading zero of a number, e.g. `%-I` for `9` instead of `09`.

| Code         | Shows                           | Code         | Shows                        |
|--------------|---------------------------------|--------------|------------------------------|
| `%H`         | Hour, 00-23                     | `%d`         | Day of the month, 01-31      |
| `%I`         | Hour, 01-12                     | `%m`         | Month, 01-12                 |
| `%M`         | Minute, 00-59                   | `%y`         | Year, 26                     |
| `%S`         | Second, 00-59                   | `%Y`         | Year, 2026                   |
| `%p`         | AM or PM                        | `%b` / `%B`  | Month, Dec / December        |
| `%%`         | A `%`                           | `%a` / `%A`  | Weekday, Thu / Thursday      |

| Format          | Example             |
|-----------------|---------------------|
| `%H:%M`         | `21:41`, the default time |
| `%-I:%M`        | `9:41`              |
| `%-I:%M %p`     | `9:41 PM`           |
| `%H:%M:%S`      | `21:41:07`, redrawn every second |
| `%d.%b.%Y`      | `24.Dec.2026`, the default date |
| `%a %-d %b`     | `Thu 24 Dec`        |
| `%m/%d/%y`      | `12/24/26`          |

Both formats can be used for either screen, e.g. the weekday together with the time. Other codes are rejected with a message naming the supported ones, as is a format that may produce more than 32 characters, e.g. `%B %A %B %A`. Month and weekday names are in English. The size of the font is picked for the widest text a format can produce in the font: every number with all of its digits at the widest digit, e.g. two digits for `%-I`, the widest month or weekday name and the wider one of AM and PM. So the size doesn't change with the time, e.g. from `9:59` to `10:00` or from May to December. Changes apply right away; the logs and the info screen keep their own format.

### Fonts

The time and the date each have their own font, `application/clock/font/time` and `application/clock/font/date`, selected from the fonts built into the firmware. Each font comes in several sizes, and the largest one the text fits the matrix with is used, so the same setting works on a 64 and a 128 pixel wide matrix. Digits are measured as the widest digit of the font, so the size doesn't change with the time. If even the smallest size is too large, e.g. the date on a 64 pixel wide matrix, a tiny 3x5 font is used instead.

`application/clock/font_size/time` and `application/clock/font_size/date` limit the height of the digits in pixels, e.g. a smaller time on a large matrix. `0`, the default, means as large as fits. Each font only comes in a few sizes, so the largest one up to that height is used, or the smallest one if the limit is below it. The limit is a maximum: if the text doesn't fit the matrix at that size, a smaller size is used instead of cutting it off. As the height is given in pixels, a size stays about the same when switching to another font.

Changes apply right away. In the settings of the web interface, the size settings show a preview below them: the device renders its current time in the picked format, font and size the way the matrix shows it, at its size, and the page draws it in the colour of the clock, before anything is saved. A mistake in a format is shown below the preview while typing. Below the preview, it lists the height of the digits used and the sizes the font comes in.

| Font               | Style                                                                                      | Source                                                            |
|--------------------|--------------------------------------------------------------------------------------------|-------------------------------------------------------------------|
| `mono-bold`        | Bold monospaced, the default                                                               | GNU FreeFont FreeMono Bold, shipped with the Adafruit GFX library |
| `sans-bold`        | Bold sans serif                                                                            | GNU FreeFont FreeSans Bold                                        |
| `serif-bold`       | Bold serif                                                                                 | GNU FreeFont FreeSerif Bold                                       |
| `classic`          | The 5x7 font of the info screens, scaled up                                                | Adafruit GFX library                                              |
| `spleen`           | Thin monospaced bitmap font, drawn for each size                                           | [Spleen](https://github.com/fcambus/spleen), BSD-2-Clause         |
| `vt323`            | Terminal font                                                                              | [VT323](https://github.com/google/fonts/tree/main/ofl/vt323), OFL |
| `arcade`           | 8x8 arcade font, scaled up                                                                 | [Press Start 2P](https://github.com/google/fonts/tree/main/ofl/pressstart2p), OFL |
| `silkscreen`       | Small capitals, scaled up                                                                  | [Silkscreen](https://github.com/google/fonts/tree/main/ofl/silkscreen), OFL |
| `seven-segment`    | Seven segment display, letters are shown as far as segments allow, e.g. `dEc`              | [DSEG7](https://github.com/keshikan/DSEG) Classic Bold, OFL       |
| `fourteen-segment` | Fourteen segment display, shows letters as well                                            | [DSEG14](https://github.com/keshikan/DSEG) Classic Bold, OFL      |

<img alt="The time in the formats %H:%M and %-I:%M %p and the date in the format %d.%b.%Y in each font on a 128x32 and a 64x32 matrix, with the sizes of each font and the size used" src="assets/fonts/fonts.png" width="800">

The picture shows each font on a 128x32 and a 64x32 matrix: the same time in the formats `%H:%M` (`21:41`) and `%-I:%M %p` (`9:41 PM`), and the date in the format `%d.%b.%Y`, each in the size the firmware picks for the format with the size setting at `0`. It is rendered from the font headers following the same fitting and centering as the firmware. Next to the name of each font are the heights of its digits in pixels, the values that make a difference for the size settings, and above each matrix the height used. AM/PM takes space: on a 64x32 matrix, most fonts only fit it with the tiny fallback font, like the date. The segment fonts light only the right segments for a 1, as a segment display does, so it leaves a gap on its left.

Press Start 2P and DSEG reserve their names for the original fonts, so their converted versions are named after their style. The fonts are converted into headers in [src/display/fonts](src/display/fonts) by `scripts/fonts.py`, which downloads the sources listed in `fonts.json` there and trims each glyph to its lit pixels, so the text gets centered exactly. To add a font, add it to `fonts.json`, run `nix-shell -p freetype pkg-config gcc --run 'python3 scripts/fonts.py'` and add its sizes as a family to `src/display/Fonts.cpp`. All fonts together take about 100KB of flash.

## Sleep schedule

The matrix can be turned off at night. With `application/sleep/enable` set to `on`, it turns off at `application/sleep/start` and on again at `application/sleep/end`, both local time as `HH:MM`. The time frame may span midnight, e.g. from `17:00` to `08:00`.

Only the matrix sleeps, the esPINDMD stays connected to the network. It can still be controlled using MQTT and the web interface, the light in Home Assistant shows the matrix as off while sleeping. Turning the matrix on during the time frame keeps it on until the next time frame starts, and a matrix that was already turned off before the time frame stays off afterwards. The schedule is inactive until the time is known, e.g. after the first NTP sync or from the real time clock.

The matrix is always on after powering on or rebooting, also within the time frame. The schedule takes over again when the next time frame starts, so power cycling always brings the device back.

With MQTT enabled, the schedule shows up in Home Assistant as the `Sleep schedule` switch and the `Sleep start` and `Sleep end` text entities.

### Deep sleep

Setting `application/sleep/deep` to `on` puts the whole esPINDMD into deep sleep during the time frame instead of only turning the matrix off. **While sleeping, the device is unreachable**: the web interface, MQTT and Home Assistant can't reach or control it, Home Assistant shows it as unavailable. The web interface asks for confirmation before enabling it. To wake the device up early, disconnect and reconnect its power, it then stays awake until the next time frame starts, like after any other boot.

Deep sleep needs a [real time clock](#real-time-clock). Without one, the option can't be enabled in the web interface, and a deep sleep enabled in the configuration file or the menu only turns the matrix off, the log says so. The timer of the deep sleep runs on an inaccurate internal oscillator, so the esPINDMD wakes up a little early, checks the time using the RTC without turning the matrix on and sleeps again for the rest of the time frame. Before sleeping, `Deep sleep until HH:MM` is shown on the matrix for a moment, and the output of the matrix is held off while sleeping. Whether the panel itself still draws power depends on its power supply, deep sleep only turns off the ESP32-S3 and the LEDs.

The deep sleep option is not exposed to Home Assistant, so the device can't be put out of reach without the warning.

## MQTT

Each esPINDMD identifies itself by its MAC address, so several devices can share a broker. It connects with the client id `espindmd_<mac>` unless `network/mqtt/client/id` is set, publishes below `espindmd/espindmd_<mac>/` and shows up in Home Assistant under its hostname, e.g. `esPINDMD-a1b2c3`, the same name as its access point and its address in the network. The boot log prints the client and node id.

## MQTT over TLS

MQTT connects unencrypted by default. Setting `network/mqtt/tls` to `on` connects using TLS (MQTTS) instead, brokers usually expect it on port `8883` (`network/mqtt/port`). With TLS enabled, the device never falls back to an unencrypted connection. If the certificates can't be used, it doesn't connect at all and the log and the web interface show the error.

The broker is always verified. The certificates are kept on the SD card. They can be imported on the [Certificates page](#certificates-page) of the web interface, or copied onto the card. On boot, the esPINDMD creates the directories `certs`, `certs/mqtt` and `certs/web` on the SD card, each with a `README.txt` describing its files, all in PEM format:

| File | Purpose |
|---|---|
| `certs/ca.crt` | Optional. Own CA of the device, e.g. of a self-hosted broker. It is trusted in addition to the public CAs built into the firmware and also used to verify the update server. |
| `certs/mqtt/ca.crt` | Optional. CA that issued the certificate of the broker. If present, only this CA is trusted for MQTT. |
| `certs/mqtt/client.crt` + `certs/mqtt/client.key` | Optional, only together. Certificate and unencrypted private key the device authenticates itself with at the broker (mutual TLS), instead of or in addition to the username and password. |
| `certs/mqtt/client.key.enc` | Created by the device, see below. |
| `certs/web/server.crt` + `certs/web/server.key` | Optional, only together. Certificate of the web interface replacing the self-signed one, see [HTTPS](#https). |

The private key doesn't stay unencrypted on the card. A key imported in the web interface is only ever written encrypted. A key copied onto the card is encrypted on boot: the esPINDMD encrypts `client.key` using AES-256-GCM with a random key that is generated on the device and only kept in its internal flash. It saves the result as `client.key.enc`, checks that it can decrypt it, and only then overwrites `client.key` with zeros and deletes it. From then on, the card alone does not reveal the key, and the encrypted file only works on this device. Keep a copy of the key elsewhere, e.g. to set up another device.

- To replace the key, place the new `client.key` next to the old `client.key.enc`. An unencrypted key always takes precedence and replaces the encrypted one.
- If the device can't decrypt `client.key.enc`, e.g. after erasing its flash or when the card comes from another device, MQTT does not connect and the log asks for the unencrypted key again.
- Someone who reads out the internal flash of the device in addition to the card can still decrypt the key, as the flash itself is not encrypted. The card may also keep old copies of the deleted file in blocks it remapped for wear leveling. To be safe, put the unencrypted key on a new or fully erased card.

The certificate of the broker has to contain the hostname or IP address set in `network/mqtt/server`. The files are read on boot, so changes take effect after a reboot. The firmware does not check the expiry dates of certificates.

## Web interface

Once connected to a network, the esPINDMD serves a web interface at `https://esPINDMD-xxxxxx.local` (or its IP address). It shows the state of the device, controls the display, offers all settings and the actions of the menu, and installs firmware updates.

Problems the device runs into are shown in a red banner above every page until they are resolved, together with what to do about them. These are a matrix driver that fails to start with the current settings (e.g. an unsupported panel size), matrix or I2C pins that are also used by something else, e.g. the SD card (fixed by changing them or by the action `pins/reset`), SD card pins that didn't work and were replaced by the defaults of the board, a GIF index that can't be written or read, invalid values in the `config.json` on the SD card that were ignored, a failed save, a failed MQTT connection (e.g. wrong credentials or unusable certificates), a failed update check or installation, and an I2C bus that can't be started on the configured pins. The serial console logs the same messages.

### HTTPS

The web interface is only served using HTTPS, plain HTTP requests on port 80 are redirected. On the first boot, the esPINDMD generates an ECDSA P-256 key and a self-signed certificate for `esPINDMD-xxxxxx.local`, which are kept in the internal flash across reboots and updates. This takes a moment, the matrix shows `Generating HTTPS certificate` meanwhile. As the certificate is not signed by a known authority, the browser shows a warning on the first visit. Before accepting it, compare the SHA-256 fingerprint shown by the browser with the one printed on the serial console at boot and on the info screen (`i`) of the menu. The web interface shows it as well once trusted. The action `network/web/certificate/renew` generates a new certificate. `network/web/certificate/algorithm` selects another key: `ECDSA P-384` is stronger against classical attacks but slows down every new connection, as the ESP32-S3 has no ECC accelerator, `RSA 2048`, `RSA 3072` and `RSA 4096` are slower still, and RSA 3072 and 4096 take minutes to generate. A new certificate is generated on the next boot. None of them protects against quantum computers.

Instead of the self-signed certificate, the web interface can use an own certificate, e.g. one issued by an own CA that the browsers already trust, so they open the page without a warning. Import it with its private key on the [Certificates page](#certificates-page), or copy it onto the SD card as `certs/web/server.crt` and `certs/web/server.key`. Like the MQTT client key, the key is encrypted with the device key and only kept encrypted as `server.key.enc`. The certificate may be followed by the intermediate certificates of its chain. It has to be issued for the name the page is opened with, e.g. `esPINDMD-xxxxxx.local`, its IP address, or a name in the local DNS. An imported certificate takes precedence after a reboot. If it can't be used, e.g. because the key doesn't match or the card is missing, the device falls back to the self-signed certificate and shows the problem, so the web interface stays reachable. The status page tells the two apart: `Self-signed, generated` for the certificate of the device, and `Imported` with its issuer and expiry date for an own one. Removing the imported certificate, or the action `network/web/certificate/renew`, returns to a self-signed one.

### Certificates page

The Certificates page of the web interface imports the certificates by copy and paste, so the SD card doesn't have to be taken out. It has a card for each of them:

| Card | Needs | Written to |
|---|---|---|
| MQTT broker CA | the CA certificate | `certs/mqtt/ca.crt` |
| MQTT client certificate | the certificate and its private key | `certs/mqtt/client.crt`, `certs/mqtt/client.key.enc` |
| Web interface certificate | the certificate, optionally with its chain, and its private key | `certs/web/server.crt`, `certs/web/server.key.enc` |

Paste the certificates and keys in PEM format, including the `-----BEGIN` and `-----END` lines, or load them from a file with `Load file`. Before anything is written, the device checks that the certificate is valid and that the key belongs to it. Password protected keys are not supported, remove the password first, e.g. with `openssl pkey -in key.pem -out plain.pem`. The private key is only written to the card encrypted, see [MQTT over TLS](#mqtt-over-tls), and never sent back to the browser.

Each card shows what is on the card: the subject, the issuer, the names the certificate is issued for, its expiry date and the length of its chain. The page also warns about an expired certificate, a web interface certificate that isn't issued for the name the page was opened with, or MQTT certificates while MQTT over TLS is turned off. The certificates are read on boot, so an import or removal takes effect after a reboot, which the page offers. The certificates need an SD card and stay on it on a factory reset.

### Login

The web interface always requires a login. Out of the box, the user is `admin` with the password `esPINDMD`. As these are publicly known, logging in with the default password only allows choosing a new one, the web interface asks for it right away.

To skip this step, set the password beforehand, either using the menu or the configuration file:

```json
"network": {
  "web": {
    "username": "admin",
    "password": "a long password"
  }
}
```

The password is never stored. It is replaced by a salted PBKDF2-HMAC-SHA256 hash right away, which is only kept in the internal flash. A password in the `config.json` is hashed on boot and replaced by `null` in the file. The value of `password` in the file means:

| Value | Effect on the next boot |
|---|---|
| `null` or missing | Keeps the current password |
| `""` (empty) | Removes the password, the default password applies again and has to be changed on the next login |
| `"..."` | Sets the password, at least 8 characters |

The default password can't be set as a password. Changing the username or the password logs out all sessions, repeated failed logins lock the login for an increasing time.

After forgetting the password, there are two ways to reset it:

- Set `"password": ""` in the `config.json` on the SD card and reboot, the username is kept
- Run the action `network/web/login/reset` of the menu, or set `network/web/password` to `-`. The action also restores the username `admin`.

The page is embedded into the firmware. It is located in `web/index.html` and gzipped into the build by `scripts/web_assets.py`.

## Configuration

The configuration is stored in the internal flash of the esPINDMD, so it is available without a SD card. A `config.json` on the SD card is imported on every boot and overrides the stored configuration, which allows editing it on a computer. Saving the configuration also updates the `config.json`. Examples for all supported platforms can be found in the [configurations](configurations) directory.

### Passwords

Passwords are never written back to the `config.json`. A password set in the file, the menu or the web interface is processed on boot or right away, and the file then shows `null` instead. In the file, `null` or a missing value keeps the current password and `""` removes it.

| Setting | Stored as |
|---|---|
| `network/web/password` | Salted PBKDF2-HMAC-SHA256 hash, see [Login](#login) |
| `network/wifi/password` | The password itself, only in the internal flash. `""` connects to an open network. |
| `network/mqtt/credentials/password` | The password itself, only in the internal flash. |

The Wi-Fi and MQTT passwords can't be hashed, as the device has to present them itself. In particular, WPA3, which most current routers use alongside WPA2, needs the Wi-Fi password itself, so it can't be replaced by the WPA2 key derived from it either. Both are only kept in the internal flash and never written to the SD card, the same applies to a Wi-Fi password entered in the setup portal. The SSID (`network/wifi/ssid`) stays readable in the configuration file.

The configuration can also be changed using the menu on the serial console (115200 baud), e.g. using `pio device monitor`. Press Enter to open the menu, its structure follows the structure of the configuration file:

```
== esPINDMD configuration: /display/matrix ==
   1) panel/
   2) pins/
   3) brightness               90

  b) back  s) save  r) reboot  i) info  h) help  q) quit
esPINDMD:/display/matrix> 3
Brightness of the matrix
Current value: 90, allowed: 0-255
Enter the new value, an empty line keeps the current one
brightness> 120
```

Entries are selected by their number. Changes to the colour, the formats and the fonts of the clock and the brightness are applied immediately, other changes take effect after saving (`s`) and rebooting (`r`). Besides the settings, the menu offers actions to reset the Wi-Fi credentials (`network/wifi/reset`), to set and sync the time (`application/clock/set`, `application/clock/sync`) to check for and install firmware updates (`update/check`, `update/install`) and to set all pins back to the defaults of the board (`pins/reset`). The defaults are the pins listed under [Hardware](#hardware) for the board the firmware was built for; a saved configuration keeps its pins even after updates, so this action is the way back to them, e.g. after importing the configuration of another board. It resets the pins of the matrix, the SD card and the I2C bus together and reboots. The info screen (`i`) shows the current time and its source as well as the state of the light sensor and the real time clock.

## Time

The time zone (`application/clock/ntp/timezone`) is set as a POSIX time zone string, e.g. `CET-1CEST,M3.5.0,M10.5.0/3` for central Europe. The strings for all regions can be found in the [POSIX time zone database](https://github.com/nayarsystems/posix_tz_db/blob/master/zones.csv).

By default the time is synced with the NTP server (`application/clock/ntp/server`) every `application/clock/ntp/interval` minutes. A secondary server (`application/clock/ntp/secondary`, empty by default) is tried if it doesn't answer. Both take a host name, e.g. a pool like `pool.ntp.org` or `de.pool.ntp.org`, whose name resolves to a different server of the pool on every lookup, or an IP address.

### NTP server from DHCP

If the DHCP server of the network offers a NTP server (DHCP option 42, "NTP Servers"), e.g. a router that runs its own time server, the esPINDMD prefers it over the configured server. This keeps the time sync within the network, e.g. for networks without internet access or where devices should use the local time server. Option 4 ("Time Server") is not supported, it refers to the obsolete Time protocol (RFC 868) instead of NTP.

The configured servers stay the fallbacks, in the order offered servers, primary server, secondary server: if a server doesn't answer, the next one is tried after about 15 seconds, and it stays in use until it stops answering as well or the esPINDMD reboots. Without an offer, the primary and the secondary server are used. The offered server is taken from the DHCP lease, a server offered later on is picked up when the lease is renewed. Option 42 only carries IP addresses, so the offered servers are shown by their address. The first two servers of the option are used, further ones are ignored. The device has three slots for NTP servers, so with two offered servers only the primary configured server fits behind them as the fallback, the secondary one is left out.

The DHCP client of the Arduino libraries the firmware is built with keeps only the first offered server (`CONFIG_LWIP_DHCP_MAX_NTP_SERVERS`), so the firmware reads the second one from the lease itself. The client only hands the lease to the firmware along with an option it doesn't handle itself, e.g. the host name (12) or the domain name (15), which almost every DHCP server sends. With a lease that has none of them, only the first offered server is used.

The status page of the web interface lists the NTP servers under Time in the order they are tried, the offered servers first and the configured ones as the fallbacks, each with whether it answered. It also shows the server of the last sync, which is highlighted if the fallback had to be used. The info screen of the menu (`i`) shows the same. To ignore offered servers and always use the configured ones, e.g. if the DHCP server offers a server that isn't reachable, turn off `application/clock/ntp/dhcp`. Changing it takes effect after a reboot.

DHCP isn't authenticated, so anyone controlling the network can offer a NTP server, just like plain NTP itself can be answered by anyone in the network. Turn off `application/clock/ntp/dhcp` to only trust the configured servers.

### Setting the time manually

For setups without internet access, NTP can be turned off using `application/clock/ntp/enable`. The time can also be set manually using the `application/clock/set` action of the menu:

```
esPINDMD:/application/clock> 3
Set the local date and time
Enter e.g. 2026-11-20 14:30, 14:30 or @1795000000 (UTC), an empty line cancels
set> 2026-11-20 14:30
Time set to 2026-11-20 14:30:00 CET
Stored in the RTC, kept across reboots
```

The time is entered as local time, seconds are optional and a time without a date keeps the current date. A UNIX timestamp prefixed with `@` sets the time in UTC, e.g. using `date +@%s` on a computer. With NTP enabled, a manually set time gets overridden on the next sync.

Without a real time clock, the time is unknown after powering on until it is synced with NTP or set manually, the clock shows `--:--` until then. With a real time clock connected, see [Real Time Clock](#real-time-clock), the time is restored from it on boot and is available right away, also without network.

## DNS

By default the esPINDMD uses the DNS servers offered by DHCP, e.g. by the router. A primary (`network/dns/primary`) and a secondary DNS server (`network/dns/secondary`) can replace them, set as IPv4 addresses like `1.1.1.1`, in the web interface or the menu. Each replaces the server of DHCP on its own, so e.g. only the secondary one can be replaced, and an empty setting uses the server of DHCP again. The secondary server is asked if the primary one doesn't answer.

Changes take effect within a second, without a reboot. Every renewed DHCP lease sets the servers of DHCP again, they are replaced right after.

The status page of the web interface shows the DNS servers in use under Network, each with whether it is configured or offered by DHCP, and for a configured one the server DHCP offered instead. The info screen of the menu (`i`) shows them as well.

## Firmware Updates

The esPINDMD checks for new firmware on boot and every few hours. If MQTT is enabled, the firmware shows up as an update entity in Home Assistant, which installs the update on request. Setting `update/auto` to `on` installs new firmware automatically as soon as it is found. The progress is shown on the matrix as well as in Home Assistant.

By default, the latest [GitHub release](https://github.com/ni2clas/esPINDMD/releases) is used. Releases are created by pushing a version tag, e.g. `v0.1.0`, which builds the firmware for all platforms and publishes it together with a `manifest.json`.

To update from a local webserver instead, download the `manifest.json` and the `esPINDMD-*.bin` files of a release into a directory served by the webserver and set the URL of the manifest in the configuration:

```json
"update": {
  "url": "https://updates.home.example/espindmd/manifest.json",
  "interval": 6,
  "auto": false,
  "verify": true,
  "allow_http": false
}
```

The `interval` sets the hours between two checks, `0` only checks on boot.

### Verification of the update server

The `manifest.json` contains the SHA-256 hash of each firmware, which is checked before installing it. Verifying the server is what keeps others from providing a manifest with their own firmware, so `update/verify` is `on` by default:

- Unencrypted `http` URLs are refused for the manifest as well as for the firmware, unless allowed (see below). The log says so.
- An `https` server has to present a certificate of a public CA built into the firmware, as GitHub does, or of the own CA in `certs/ca.crt` on the SD card, e.g. for a local webserver with certificates of an own CA. The public CAs are tried first, the own CA if the server is not trusted by them.

Setting `update/allow_http` to `on` also allows plain `http` servers, e.g. a local webserver without certificates. As `http` has no certificates, these servers are not verified at all, `https` servers are still verified. Setting `update/verify` to `off` stops checking the certificates of `https` servers as well. In both cases, anyone in the network or on the way to the update server could install their own firmware, so the web interface asks for confirmation and shows a warning in the firmware status. A new firmware has to connect to the network (and to MQTT if enabled) within 5 minutes after the update, otherwise the previous firmware is restored. A restored firmware is not installed automatically again, a newer release or a manual installation is required.

## Hardware

The esPINDMD is designed around but not limited to the Adafruit Metro lineup. The following boards are officially supported:

- Adafruit Metro ESP32-S3 (environment `adafruit_metro_esp32s3`, example configuration [`adafruit_metro_esp32s3_config.json`](configurations/adafruit_metro_esp32s3_config.json))
- Waveshare ESP32-S3-RGB-Matrix (environment `waveshare_esp32_s3_rgb_matrix`, example configuration [`waveshare_esp32_s3_rgb_matrix_config.json`](configurations/waveshare_esp32_s3_rgb_matrix_config.json)), see [below](#waveshare-esp32-s3-rgb-matrix)

Other boards work as well, as long as they meet the minimum requirements.

### Minimum Requirements

| Requirement | Minimum                                                                  |
|:------------|:-------------------------------------------------------------------------|
| Chip        | ESP32-S3                                                                 |
| Flash       | 8MB                                                                      |
| PSRAM       | 8MB octal PSRAM, e.g. an ESP32-S3-WROOM-1 `N8R8`, `N16R8` or `N16R16V` module |

The PSRAM has to be octal (OPI) PSRAM. The matrix is refreshed using DMA straight from frame buffers in the PSRAM, which quad (QSPI) PSRAM is too slow for, and the internal RAM is needed by Wi-Fi, the encrypted connections and the tasks. The module name tells the PSRAM: `R8` and `R16` modules of the ESP32-S3-WROOM-1 have octal PSRAM, while `R2` modules, e.g. the one of the Adafruit MatrixPortal ESP32-S3, have 2MB of quad PSRAM. Modules without `R`, e.g. the ESP32-S3-MINI-1 `N8`, have no PSRAM at all.

The octal PSRAM uses GPIO35, GPIO36 and GPIO37, these pins can't be used for the matrix or anything else. On `V` modules with 1.8V flash and PSRAM, e.g. the `N16R16V`, GPIO47 and GPIO48 run at 1.8V as well.

Other chips are not supported. The original ESP32, which earlier releases supported (e.g. the Sparkfun IoT RedBoard ESP32), can't refresh the matrix from the PSRAM, so the matrix and the encrypted connections of the web interface, MQTT and the update server don't fit into its internal RAM. Single core variants like the ESP32-S2 or the ESP32-C3 are not supported either. Builds for boards that are no longer supported are not published anymore, so they don't receive updates.

The esPINDMD splits its work between both cores: one core only renders the clock, the date and the GIFs (reading them from the SD card, decoding and drawing them), the other one runs everything else next to the Wi-Fi, e.g. the web interface, MQTT, the menu, the sensors and the updates. This way, accessing the web interface or reconnecting to MQTT doesn't make the GIFs stutter. The info screen (`i`) of the menu and the web interface show how many GIF frames were drawn late, which shows up as stutter. Saving the configuration still pauses the GIFs for a moment, as it writes to the SD card and the internal flash.

The following pinouts are designed to be used with these boards as well as the Adafruit RGB Matrix Shield. Every other board will have the default column for its pin definitions.

### Panel Drivers

The driver chips of the panels are set using `display/matrix/driver`. Changes to the driver, the panels and the pins (`display/matrix/...`) apply without a reboot, the matrix restarts a second after the last change:

| Driver    | Panels                                                                                   |
|:----------|:-----------------------------------------------------------------------------------------|
| `hub75`   | Common HUB75 panels with shift register column drivers, e.g. ICN2037 or FM6126A (default) |
| `sm16380` | HUB75 panels with SM16380 S-PWM column drivers                                           |

The `hub75` driver refreshes the panels from frame buffers in the PSRAM using DMA, two 128x64 panels need about 130KB. Writing to the internal flash, e.g. when saving the configuration or installing an update, pauses the PSRAM, which may show as a short flicker.

The SM16380 chips keep the picture in their own memory and generate the PWM themselves, which gives smooth gradients and no flicker on camera, but they need a driver of their own. The `sm16380` driver supports up to three 128x64 panels, arranged using `display/matrix/panel/count/x` and `display/matrix/panel/count/y`. The label of a panel usually names its scan, e.g. `P2.5-2121-128x64-64S` for 1/64. The row driver chips sit next to the SM16380 chips.

| Setting                               | Description                                                                                            |
|:--------------------------------------|:-------------------------------------------------------------------------------------------------------|
| `display/matrix/sm16380/scan`         | Scan lines of a panel, `32` (default) or `64`                                                          |
| `display/matrix/sm16380/shift_rows`   | `on` for shift register row drivers like the SM5368 or DP32020, `off` for decoders like the SM5166. 1/64 scan needs `on` |
| `display/matrix/sm16380/lanes`        | 1/64 scan only: `split` (default) if R1 G1 B1 drive the left and R2 G2 B2 the right half of each panel, `first` or `second` if R1 G1 B1 or R2 G2 B2 drive the full width. Try `first` or `second` if only the first panel shows a picture |
| `display/matrix/sm16380/registers`    | Register set of the chips: `default` for 1/32 panels, `hx6158` or `hx6158h` for P2.5 1/64 panels, `uniform` uses the red values of `default` for all three colours, for panels whose green and blue stay dark, e.g. a P2.5 128x64 64S panel with SM5368 row drivers |
| `display/matrix/sm16380/row_shift`    | The clock of a row (8-220 of 232) at which the next row is selected, `204` by default. Shift register row drivers get their A pulse in the middle of the clocks left until the next row starts |
| `display/matrix/sm16380/row_b`        | Shift register row drivers only: `low` (default) keeps B low, `pulse` raises it 2 clocks before the A pulse until A ends, `high` keeps it high, `short` raises B for 2 clocks with a 1-clock A pulse on the second and lets all fall together, as other HUB75 libraries drive the SM5368, as some row drivers need. The SM5368 uses B as its OE (command) input, which idles high |
| `display/matrix/sm16380/row_a_inverted` | Shift register row drivers only: `on` lets A idle high with low pulses, `off` (default) idle low with high pulses. The SM5368 uses A as its DCLK input, which idles high |
| `display/matrix/sm16380/seamless`     | `on` (default) keeps the panel lit while a new picture is uploaded, `off` blanks it for each upload, which also resyncs the rows of the panel |
| `display/matrix/sm16380/swap_halves`  | 1/64 scan only: swaps the left and right half of each panel, if they show up swapped                   |
| `display/matrix/sm16380/reverse_chain`| Reverses the order of chained panels, if their pictures show up swapped                                |

Two panels need about 2MB of PSRAM. The scan runs from internal RAM, about 20KB with a shift register row driver and about 65KB with a decoder. It uses 4 bits per colour, so the brightness is applied by scaling the colours, which makes low brightness settings coarser than with the `hub75` driver. Their configuration is rewritten every 30 minutes, as the chips lose it on a short drop of the 5V supply, which shows as a short flash of the panel. If the driver can't start, e.g. due to an unsupported panel size, the log says so and the matrix stays dark.

### Matrix Pinout

| HUB75 | ESP32-S3 (Metro) | Waveshare ESP32-S3-RGB-Matrix | Default |
|:-----:|:----------------:|:-----------------------------:|:-------:|
| R1    | GPIO2            | GPIO4                         | GPIO4   |
| G1    | GPIO3            | GPIO5                         | GPIO5   |
| B1    | GPIO4            | GPIO6                         | GPIO38  |
| R2    | GPIO5            | GPIO7                         | GPIO40  |
| G2    | GPIO6            | GPIO15                        | GPIO41  |
| B2    | GPIO7            | GPIO16                        | GPIO42  |
| E     | GPIO18 (A4)      | GPIO9                         | NC      |
| A     | GPIO14           | GPIO18                        | GPIO0   |
| B     | GPIO15           | GPIO8                         | GPIO1   |
| C     | GPIO16           | GPIO3                         | GPIO2   |
| D     | GPIO17           | GPIO42                        | GPIO3   |
| CLK   | GPIO8            | GPIO41                        | GPIO15  |
| LAT   | GPIO10           | GPIO40                        | GPIO18  |
| OE    | GPIO9            | GPIO2                         | GPIO16  |

E is only used by panels with 32 address rows, e.g. 64x64 panels, on the Metro it is A4.

### SD Reader Pinout

| SD Reader | ESP32-S3 (Metro) | Waveshare ESP32-S3-RGB-Matrix | Default |
|:---------:|:----------------:|:-----------------------------:|:-------:|
| MISO      | GPIO21           | GPIO17 (D0)                   |         |
| MOSI      | GPIO42           | GPIO44 (CMD)                  |         |
| CLK       | GPIO39           | GPIO1                         |         |
| CS        | GPIO45           | GPIO14 (D3)                   |         |

### SD Card Speed

The SD card is read over SPI at 4 MHz by default, which works with every card and wiring. A faster clock reads the GIFs quicker, which helps GIFs with short frames to be shown on time: at 4 MHz, reading a frame of a 128x32 GIF takes 3 to 8 ms, and the check of the GIF index on boot took 1.4 instead of 2 seconds at 20 MHz in a test with about 2,200 GIFs. The clock is set with `storage/sd/speed` in the web interface or the menu, one of 4, 8, 10, 16 or 20 MHz, the speeds the ESP32-S3 can run exactly up to the 25 MHz of the SPI mode of SD cards. It takes effect after a reboot.

Long or loose wires, e.g. on a breadboard, and some cards don't work at the higher speeds. If the card isn't found at the configured speed, it is used at 4 MHz instead and the web interface shows a problem; lower the speed then. Wrong or broken GIFs also point to a speed that is too high. The status page of the web interface shows the speed the card runs at under Storage, highlighted if it differs from the configured one, e.g. because of this fallback or as the device wasn't rebooted after changing it.

### STEMMA QT / Qwiic Port

The optional light sensor and real time clock are connected to the I2C bus of the STEMMA QT / Qwiic port, they can be daisy chained. Boards with an onboard real time clock, e.g. the Waveshare ESP32-S3-RGB-Matrix, have a second, onboard I2C bus for it with fixed pins. Both are detected on boot. The pins are set using `bus/i2c/pins/sda` and `bus/i2c/pins/scl`, if they are already used by the matrix or the SD reader, the bus is not started. Configurations of older firmware storing the pins at `sensor/light/pins` are migrated automatically.

| I2C | ESP32-S3 (Metro) | Waveshare ESP32-S3-RGB-Matrix | Default      |
|:---:|:----------------:|:-----------------------------:|:------------:|
| SDA | GPIO47           | GPIO46 (GPIO header)          | SDA of board |
| SCL | GPIO48           | GPIO45 (GPIO header)          | SCL of board |

### Waveshare ESP32-S3-RGB-Matrix

The [Waveshare ESP32-S3-RGB-Matrix](https://www.waveshare.com/esp32-s3-rgb-matrix.htm) is a driver board with a HUB75 connector, a TF card slot and its own power input for the panels. Its ESP32-S3-WROOM-2-N32R16V module has 32MB of octal flash and 16MB of octal PSRAM, so each of the two firmware slots for updates has 12.5MB. The `waveshare_esp32_s3_rgb_matrix` environment uses the pins of the board as defaults, see the tables above and [`configurations/waveshare_esp32_s3_rgb_matrix_config.json`](configurations/waveshare_esp32_s3_rgb_matrix_config.json). Flash it using the USB-C port; if it isn't detected, hold BOOT while pressing RESET.

- The TF card slot is used in SPI mode, the firmware reads its D0, CMD and D3 lines as MISO, MOSI and CS.
- Its onboard PCF85063 real time clock is used, it keeps the time with a battery connected to the 2 pin SH1.0 battery connector of the board (J4 in its schematic). It sits on the onboard I2C bus on GPIO47 and GPIO48, which has no connector and can't be used for anything else. Its onboard SHTC3 measures the temperature and humidity, see [Temperature and Humidity](#temperature-and-humidity). The other onboard parts (QMI8658, ES8311, ES7210) are not used.
- A light sensor or a DS3231 is connected to the 4 pin GPIO header, which has GND, 3V3, GPIO46 (SDA) and GPIO45 (SCL) from pin 4 down, the order of a STEMMA QT / Qwiic cable. A connected DS3231 is used instead of the onboard real time clock, as it is far more accurate. GPIO45 and GPIO46 are strapping pins, the pull-ups of the sensor boards keep them high during a reset, which this board boots with as its flash voltage is set by an eFuse.
- The flash uses GPIO33 to GPIO37, these pins can't be used for anything else.
- Connect the separate power USB-C port as well, not only the USB-C port used for flashing. Powered only through the data port, the board dropped off USB and Wi-Fi on resets, e.g. when flashing it or on a reboot, and stayed off until it was plugged in again. The computer then reported no device on its USB-C port at all, while the firmware itself restarted fine. With both ports connected, flashing, reboots and restarts during the startup work reliably.

### Light Sensor

A light sensor can be connected to the STEMMA QT / Qwiic port to dim the matrix based on the ambient light. The sensor is optional, without it the brightness stays fixed. Supported are:

- A BH1750, e.g. the [Adafruit BH1750](https://www.adafruit.com/product/4681), measuring from 1 to about 54600 lux.
- A LTR-303 or LTR-329, e.g. the [Adafruit LTR-303](https://www.adafruit.com/product/5610) or [Adafruit LTR-329](https://www.adafruit.com/product/5591), measuring from 0.01 to 64000 lux. Both are the same chip to the esPINDMD and show up as `LTR-303/329`. Its gain is adjusted automatically, so it also tells apart very dark rooms. After a sudden change between darkness and bright light, the new reading takes a few seconds while the gain is adjusted.

The first sensor found is used, the serial menu (`i`) and the web interface show which one.

With a sensor connected, `display/matrix/brightness` is used in bright light and the matrix is dimmed down to `display/matrix/dimming/min` in the dark. The full brightness is reached at `sensor/light/lux` lux (300 by default), lower values dim the matrix earlier. Setting `display/matrix/dimming/enable` to `off` turns the automatic brightness off while keeping the sensor readings, `sensor/light/enable` set to `off` ignores a connected sensor entirely. With MQTT enabled, the illuminance shows up as a sensor and the automatic brightness as a switch in Home Assistant, both only if a sensor is connected.

### Real Time Clock

A real time clock keeps the time while the esPINDMD is powered off, using its backup battery. Supported are:

- A DS3231, e.g. the [Adafruit DS3231 Precision RTC](https://www.adafruit.com/product/5188), connected to the STEMMA QT / Qwiic port. It is temperature compensated and the most accurate one.
- The onboard PCF85063 of the Waveshare ESP32-S3-RGB-Matrix. It has no temperature compensation, so it drifts more, which the regular NTP syncs correct.

If both are present, the DS3231 is used. The time is stored in UTC, so changing the time zone does not affect it. The serial menu (`i`) and the web interface show which one is used.

On boot, the time is restored from the real time clock. Every NTP sync and every manually set time updates the real time clock, which keeps it accurate. Without a recent NTP sync, the system time is corrected using the far more accurate real time clock once an hour. If the real time clock lost its time, e.g. due to an empty battery, this is reported on the serial console and the time is unknown until the next NTP sync or until it is set manually. Setting `rtc/enable` to `off` ignores a connected real time clock.

With MQTT enabled, the source of the time (`None`, `RTC`, `NTP` or `Manual`) shows up as a diagnostic sensor in Home Assistant, as well as the temperature of the real time clock if a DS3231 is connected. With a real time clock connected, `RTC battery` shows up as a diagnostic battery sensor, which is low if the real time clock had lost its time when the esPINDMD was powered on, as its battery is empty or missing. It is only checked at power on: a restart, e.g. after an update, keeps the last state, and a replaced battery shows up as normal after the next power cycle in which the time was kept. A brand new real time clock shows up as low until its time has been set once and kept over a power cycle.

### Temperature and Humidity

The onboard SHTC3 of the Waveshare ESP32-S3-RGB-Matrix measures the temperature and the relative humidity every 10 seconds. The serial menu (`i`) and the web interface show them, with MQTT enabled they show up as the `Temperature` and `Humidity` sensors in Home Assistant. Changes of at least 0.2 °C or 1 % are published right away, smaller ones every 5 minutes. Other boards have no such sensor, the entities are not created there.

The sensor sits on the board, which the ESP32 and the matrix warm up, so it reads higher than the room. `sensor/climate/offset` corrects the temperature in tenths of a degree, e.g. `-30` for 3 °C less (-10 to +10 °C). Compare it to a thermometer next to the esPINDMD once it has been running for a while. The humidity is converted to the corrected temperature as well, as the same amount of water makes for a higher relative humidity in cooler air. Setting `sensor/climate/enable` to `off` ignores the sensor.

## License

This project is licensed under the [Apache 2.0 license](https://www.apache.org/licenses/LICENSE-2.0).

The web interface lists the licenses of the firmware and of all components built into it at `/licenses`, reachable without logging in, together with a link to the source code of the running version. The page is generated on every build by `scripts/web_assets.py`, which fails if a license text is missing.

The fonts converted into the firmware keep their own licenses, listed in [src/display/fonts/licenses](src/display/fonts/licenses) and on the license page.

The `sm16380` driver is based on [SM16380_DMA](https://github.com/StubbyDevs/sm16380-esp32s3-dma) 0.1.0 by StubbyDevs, licensed under the [MIT license](lib/SM16380_DMA/LICENSE). esPINDMD uses it as the base for its own driver in [lib/SM16380_DMA](lib/SM16380_DMA) and extends it to work with the device, the changes are listed in its README.
