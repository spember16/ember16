EMBER16 {VERSION} ({DATE})
================================

EMBER16 is an independent app for the Pioneer DJ TORAIZ SP-16. It starts from a USB stick; nothing on the unit is changed.

Manual: https://ember16.com/manual/2.0/     Source: https://github.com/spember16/ember16 (this build: commit {COMMIT})


A NEW STICK
-----------
1. Use a USB stick formatted as FAT32 (MBR). 32 GB or smaller is the easiest.
   MAC:     Disk Utility > Erase > MS-DOS (FAT), Master Boot Record.
   WINDOWS: Right-click the stick > Format > FAT32 (not exFAT, not NTFS; Windows may not offer FAT32 above 32 GB).
2. Unzip the download on your computer and copy everything in it to the top level of the stick. Eject the stick.
   Right:   autoexec.bin is at the very top of the stick, not inside a folder.
3. Switch the SP-16 on without the stick and wait for the HOME screen. Plug the stick in. The start menu appears.
4. Choose EMBER16.

UPDATE A STICK
--------------
From 1.x, 2.0.0 or 2.0.1, once by hand: unzip on your computer and copy everything to the top level of the stick.
   MAC: choose MERGE, never REPLACE ("Replace" deletes what was in the folder, such as your plug-ins). WINDOWS: Yes.
   Your projects, samples and settings stay. The settings are copied to their new place at the first start.
From 2.0.2 on, or on a stick with DriftOS's new start menu: put the ZIP, unopened, in the folder "updates" on the stick.
   The start menu installs it at the next start.

WHERE THINGS ARE
----------------
apps/ember16     EMBER16                         Plugins              your .clap plug-ins, for every app
data/ember16     your settings, sounds and log   updates              put new ZIPs here
kernel           Linux 6.12, for every app       PIONEER DJ SAMPLER   your projects and samples
The start menu is shared with DriftOS and other apps. "Settings", its last row, says what starts by itself.

GOOD TO KNOW
------------
- Pioneer DJ's own software is always there: press BACK twice in the start menu, or switch on without the stick.
- Your projects and samples stay the normal ones. EMBER16 1.x settings are kept.
- DriftOS projects are in PROJECT > OPEN too. EMBER16 opens a copy; the DriftOS one is never changed.
- Plug-ins have to be made for the SP-16.
- EMBER16 2.0 runs on its own Linux 6.12. EMBER16 1.1 stays the last version for the unit's own system.
- Something wrong? The log is data/ember16/sp16app.log. Tell us what you did and send it along.

LICENCES
--------
EMBER16 is free software under the GNU Affero General Public License version 3, with ABSOLUTELY NO WARRANTY
(apps/ember16/LICENSES). Linux and its loader: GNU GPL version 2 (kernel/SOURCE.txt, kernel/LICENSES). The start menu is
sp16-bootloader by hdslave and contributors, AGPL-3.0 (apps/ember16/LICENSES/START-MENU.txt). The synth
library in apps/ember16/MIDI/Guides is midi.guide by Pencil Research and contributors, CC BY-SA 4.0.
EMBER16 is not affiliated with Pioneer DJ / AlphaTheta. TORAIZ and SP-16 are trademarks of their owners.
