EMBER16 {VERSION} ({DATE})
================================

EMBER16 is an independent app for the Pioneer DJ TORAIZ SP-16. It starts from a USB stick; nothing on the unit is changed.

Manual: https://ember16.com/manual/2.0/     Source: https://github.com/spember16/ember16 (this build: commit {COMMIT})


START IT
--------
1. Use a USB stick formatted as FAT32 (MBR). 32 GB or smaller is the easiest.
   MAC:     Disk Utility > Erase > MS-DOS (FAT), Master Boot Record. Copy everything in this folder to the top level
            of the stick. When Finder asks, choose MERGE, never REPLACE ("Replace" deletes what was in the folder,
            such as your plug-ins). Then eject the stick.
   WINDOWS: Right-click the zip > Extract All. Right-click the stick > Format > FAT32 (not exFAT, not NTFS; Windows
            may not offer FAT32 above 32 GB). Open the extracted folder until you see autoexec.bin, select everything
            there and copy it to the stick. Answer Yes to merge folders and replace files. Then Safely Remove.
   Right:   autoexec.bin is at the very top of the stick, not inside a folder.
2. Switch the SP-16 on without the stick and wait for the HOME screen. Plug the stick in. The start menu
   appears.
3. Choose EMBER16 and press PLAY.
   To let EMBER16 start by itself: open SET DEFAULT, the last row of the menu, and choose EMBER16.

UPDATE FROM 2.0.0: copy everything over the old files (Mac: MERGE). Your settings and projects stay. The project you had
open last comes back: press SAVE.

GOOD TO KNOW
------------
- Pioneer DJ's own software is always there: press BACK twice in the start menu, or switch on without the stick.
- Your projects and samples stay the normal ones. EMBER16 1.x settings are kept.
- Plug-ins (.clap, made for the SP-16) go in the folder Plugins at the top of the stick.
- EMBER16 2.0 runs on its own Linux 6.12. EMBER16 1.1 stays the last version for the unit's own system.
- Something wrong? The log is sp16app-data/sp16app.log. Tell us what you did and send it along.

LICENCES
--------
EMBER16 is free software under the GNU Affero General Public License version 3, with ABSOLUTELY NO WARRANTY
(apps/sp16app612/LICENSES). Linux and its loader: GNU GPL version 2 (kernel/SOURCE.txt, kernel/LICENSES). The synth
library in apps/sp16app612/MIDI/Guides is midi.guide by Pencil Research and contributors, CC BY-SA 4.0.
EMBER16 is not affiliated with Pioneer DJ / AlphaTheta. TORAIZ and SP-16 are trademarks of their owners.
