# SP-16 shared boot contract (draft 0.1, 2026-12-17)

A proposal for the SP-16 app developers (EMBER16, SP16:LIVE, DriftOS). It says what a boot menu does and what an
app can rely on, so that any app works with any menu that follows it. The words MUST, SHOULD and MAY are used as in
RFC 2119. Everything here is open for discussion; open questions are in section 9.

## 1. Principles

1. **Never write NAND.** Stock U-Boot, the stock kernel, the stock root file system and the environment stay
   untouched. A menu, an app or an installer MUST NOT write to `/dev/mtd*`, `/dev/mtdblock*` or `/dev/ubi*`.
2. **A power cycle always gives stock plus the menu.** Nothing an app or the menu does may survive a power cycle
   in a way that stops the unit from booting stock.
3. **One folder per app.** An app owns its folder and its data folder, and never writes into another app's folder.
   Installing or removing an app means copying or deleting its folder.
4. **No app is special.** The menu lists every app the same way, and the unit starts whatever the user ran last.
5. **Every app runs on Linux 6.12** (the newkernel project), started from the menu. Apps for the stock kernel stay
   possible during the move (`kernel=stock`).

## 2. The boot chain

1. Stock U-Boot loads the stock 3.0.101 kernel; stock's start script runs.
2. The menu is started from its session folder (2.1) by one of:
   - **USB stick:** stock's own `autoexec.bin` mechanism, which needs no change to the unit;
   - **internal:** the same image on the eMMC, started by a hook in stock's start script that was installed once.
3. The menu MUST wait until stock's application has taken the front panel before it draws or reads the panel.
4. MODE held at power-on: the menu is shown. Otherwise **the last app the user ran** (`bootmenu.last`) starts at
   once. If there is no last app (first boot), or it is gone, or it was the stock software and `show_official=0`,
   the menu is shown.
   - `bootmenu.last` is written every time the user picks an app in the menu (and by `ctl run`). It is not written
     when an app starts because of a crash fallback.
   - Old menus used a fixed `default=` in `bootmenu.conf`. A menu MAY still honour it as an override ("always start
     this app"), but the normal behaviour is the last app.
5. The menu starts the chosen app (section 5 for stock-kernel apps, section 6 for 6.12 apps).

### 2.1 Session folders

| Session folder | Where |
|---|---|
| USB stick | the stick's root, `/media/usb1/sda1` on stock |
| internal | `/mnt/emmc/sp16boot` |

## 3. Folder layout

```
<session folder>/
  autoexec.bin            the menu image
  bootmenu.conf           menu settings (optional)
  bootmenu.last           last choice, one line "<id>@<source>"
  bootmenu.log            the menu's log (the menu MUST cap its size)
  kernel/                 shared 6.12 files (section 6.1)
  apps/<id>/              one folder per app; <id> = folder name: [a-z0-9_-], 1-32 characters
    app.ini               the manifest (section 4)
    <exe>                 the app's program
  data/<id>/              the app's data, unless app.ini says otherwise
```

## 4. `app.ini`

### 4.1 Syntax
- UTF-8 text, one `key=value` per line. Spaces around `=` are ignored. `\r` is removed.
- Blank lines and lines starting with `#` are ignored.
- Keys are lower-case letters, digits and `_`. Unknown keys MUST be ignored, so a newer app.ini works with an older
  menu.
- A key given twice: the last one wins, except `env`, which is repeatable.
- Values are at most 255 bytes.

### 4.2 Keys

These keys match the format the community boot menu already uses, so existing app folders keep working.

| Key | Required | Meaning |
|---|---|---|
| `name` | yes | Shown in the menu. |
| `description` | no | One line under the name. |
| `version` | no | Shown in the menu. |
| `exe` | yes | The program: a file name in the app folder (no `/`), a shell script ending in `.sh`, or `official` for the stock software. |
| `args` | no | Command-line arguments. |
| `kernel` | no | `stock` (default) or `6.12`. |
| `image` | no | 6.12 only: a kernel image in the app folder. Default: the shared `kernel/` image. |
| `data` | no | The data folder, relative to the session folder. Default `data/<id>`. `none` = no data folder. |
| `run_from` | no | `ram` (default): copied to RAM before it runs. `stick`: run in place. |
| `env` | no | `NAME=value`, repeatable. `${STICK}` and `${APP_DIR}` are replaced. |
| `conf`, `prefix` | no | A `<id>.conf` file whose `key=value` lines become `<PREFIX><KEY>` variables. |
| `preload` | no | A library in the app folder for `LD_PRELOAD` (stock kernel only). |
| `hidden` | no | `1` = not listed; still startable by id. |
| `needs` | no | Comma list of what the app uses, for the menu to check and show: `network`, `usb-host`, `usb-device`, `midi-din`, `audio`, `panel`, `display`, `filter`. Informational in 0.1. |

### 4.3 Example

```ini
name=DriftOS
description=Sampler and groovebox
version=0.9.2
exe=driftos
kernel=6.12
data=data/driftos
needs=audio,panel,display,midi-din,usb-host
```

## 5. Starting a stock-kernel app (`kernel=stock`)

The menu MUST:
1. stop stock's application, only ever with SIGKILL;
2. bind the app's data folder to `/root/data` while the app runs, and undo that exactly once afterwards;
3. run `exe` with `args` and the environment below;
4. when the app exits, show the menu again;
5. after 3 crashes right after start in a row, start the stock software instead.

Environment given to the app:

| Variable | Value |
|---|---|
| `BOOTMENU_UNIT` | `sp16` |
| `BOOTMENU_APP_ID` | `<id>` |
| `BOOTMENU_APP_DIR` | the app folder |
| `BOOTMENU_STICK` | the session folder |
| `HOME` | the app's data folder |

## 6. Starting a 6.12 app (`kernel=6.12`)

### 6.1 Files
- `kernel/zImage-sp16-dtb` is the shared 6.12 image (zImage with the DTB appended), and `kernel/kexec_ram.ko` is the
  loader for the stock kernel. Each has a `<file>.sha256` beside it.
- An app MAY ship its own image (`image=`). The loader stays the shared one.

### 6.2 What the menu does (in this order)
1. Check: SHA-256 of the image and the loader; stock kernel release `3.0.101*`.
2. Build the command line (6.3).
3. Stop the current app and stock's application (SIGKILL), clear the menu's screen, `sync`.
4. Make every mounted eMMC and stick file system read-only (or unmount it). If one stays writable: abort and go back
   to the menu, while the network is still up.
5. Take CPUs 1-3 offline and check that only CPU 0 is online.
6. Take `eth0` down, then load the loader with the image path, `atags_addr=0`, the command line and
   `wdt_timeout_sec=60`.

The menu MUST log each step to RAM and to its log before step 4. It MUST NOT keep any value it reads on the unit
(address, MAC) in files.

### 6.3 Command line given to 6.12

| Item | Value |
|---|---|
| `nohz_full=3 rcu_nocbs=3` | real-time isolation of core 3 |
| `panic=10` | reboot 10 s after a panic (back to stock) |
| `sp16_app=<id>` | the app to start |
| `sp16_folder=<path>` | the session folder as stock saw it (`/mnt/emmc/sp16boot` or the stick) |
| `sp16_ip=<addr>/<prefix>` | stock's current eth0 address, if any |
| `fec.macaddr=0x..,..` | stock's eth0 MAC, read at launch |
| `sp16_contract=0.1` | the contract version |
| `sp16_dev=ssh,telnet,http` | test devices only: the remote services 6.12 brings up (section 7.1) |

### 6.4 What 6.12's startup does (the newkernel init)
1. Bring up the unit as today (console, network from `sp16_ip=`, SSH if configured).
2. Mount the session folder's device (6.5) and find `apps/<sp16_app>/app.ini`.
3. Start `exe` with `args`, the same environment as in section 5 (paths as seen on 6.12) plus
   `BOOTMENU_KERNEL=6.12`.
4. When the app exits, or if it cannot be started: return to stock (6.6).

### 6.5 Storage on 6.12 (open question 1)
Apps need to save their projects. Proposal: the eMMC FAT volume and the stick are mounted read-write by 6.12's
startup, the app writes only inside its own data folder, and everyone stops and syncs before a restart.

### 6.6 Back to stock
- An app that wants to quit to the menu asks 6.12's startup to restart the unit.
- **Restart = a watchdog reset**: open `/dev/watchdog` and stop feeding it. On a real unit that restarts cleanly in
  about 75 s. Stock's `reboot` and `reboot -f` can hang the unit and MUST NOT be used.
- Before a restart: stop the app, `sync`, unmount (or make read-only) every writable file system.

## 7. Safety rules (every app and menu)
- **NAND:** never written (1.1).
- **Restart:** a watchdog reset only, after stop + sync + read-only.
- **GPIO:** never read the pins on the forbidden list (the newkernel project's H-05 list; pin 93 cuts the power).
  Only the owner of a pin drives it.
- **Front panel:** respect the panel protocol's limits (LED values, sync byte). Never write the panel's chip select 0.
- **Logs:** cap their size; never keep a file open across a restart.

## 7.1 Remote access on test devices

Test devices (the developers' own units) MUST keep remote access through every stage: the menu on stock, the
switch, and the app on 6.12. Users' units have none of it unless they turn it on.

| Service | On stock (menu, stock-kernel apps) | On 6.12 (startup + app) |
|---|---|---|
| **SSH** | Dropbear, keys only, port 22 | Dropbear, keys only, port 22 |
| **Telnet** | `telnetd`, port 23 | `telnetd` (BusyBox), port 23 |
| **HTTP monitor** | a small HTTP server with status pages (log tail, menu state, the running app) | the same pages: kernel log, app log, CPU / temperature, audio xruns |

Rules:
- **Turned on by the unit, not the build.** A flag file in the session folder turns them on:
  - `devaccess` turns on all three;
  - `devaccess.conf` turns them on one by one: `ssh=1`, `telnet=1`, `http=1`, `http_port=8080`.
  
  Without the flag file, nothing listens. The same release image works on test devices and users' units.
- **Keys:** `<session folder>/ssh/authorized_keys` (one file per unit, never inside an app or the image). A RAM-only
  host key is fine; a kept one lives in `<session folder>/ssh/`.
- **Across the switch to 6.12:** the menu stops its own listeners before making storage read-only (they keep files
  open). It passes `sp16_dev=ssh,telnet,http` on the 6.12 command line, and copies the keys into the 6.12 command
  line or a RAM file the loader can hand over. 6.12's startup then brings the same services up again on the same
  address, before it starts the app.
- **The HTTP monitor is read-only:** it shows state and logs, and never changes settings or starts things.
  Control stays on SSH / telnet (`ctl`).
- **Telnet has no password.** It is only for test devices on a trusted network, and is never on by default.

## 8. Versioning
- This contract has a version (`sp16_contract=`). A menu MUST ignore unknown `app.ini` keys and unknown command-line
  items.
- An incompatible change raises the major number.

## 9. Open questions
1. **Writing the eMMC on 6.12.** The newkernel rules say 6.12 must not write the internal eMMC (RAM or USB only).
   Apps need to save their projects somewhere. eMMC FAT read-write, a stick, or a separate data partition?
2. **Back to the menu from 6.12.** A watchdog reset takes about 75 s. Is there a faster clean restart, and is the
   wait acceptable?
3. **The menu itself on 6.12.** Today the menu runs on stock before the switch. A menu on 6.12 needs the panel driver
   there first.
4. **Image encryption.** `autoexec.bin` must be encrypted for the units; how is one shared menu image built and
   released without sharing any unit's key?
5. **Repo and licence** of the shared menu: a neutral organisation, and a common licence (GPL-3.0 or MIT?).
6. **Shared kernel versions.** One `kernel/` image for all apps, or per app (`image=`)? Who builds and releases it?
7. **Handing SSH keys over to 6.12.** The keys can go on the command line, in a RAM file, or the image can carry
   them. Which one?
8. **The HTTP monitor:** who writes it, and which pages every app should feed (a status file in RAM that the monitor
   reads?).
9. **USB device identity on 6.12:** the stock ids ("PIONEER DJ TSP-16 MIDI") for every app, as proposed by the
   EMBER16 side.
