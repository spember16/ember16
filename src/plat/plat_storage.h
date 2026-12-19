/* [plat] Storage paths (sp16_hal_storage.h): where the app's data, the internal storage and the USB stick are.
 * Compile-time string macros, so "PLAT_DATA_DIR "/x.xml"" is the same string literal the code had before:
 *   PLAT_DATA_DIR   the app's data folder (settings, calibration, resume, skin pictures); in a boot-menu session the
 *                   menu binds our data folder here (the shared SP-16 boot contract 5)
 *   PLAT_EMMC_DIR   the internal storage (FAT, holds stock's "PIONEER DJ SAMPLER" library and the internal session
 *                   folder sp16boot/)
 *   PLAT_STICK_DIR  the USB stick (stock's $Ext0; the boot menu's stick session folder)
 *   PLAT_MEDIA_DIR  where removable media are mounted (prefix, with the trailing slash)
 *   PLAT_GUI_DIR    stock's GUI files: Resource/skin16 (skin pictures, colour / text lists), pdj/fontdata (decker.ttf)
 *   plat_storage_prepare()  [ember16-612] called once before anything uses the paths (mainline: makes them exist)
 * The boot contract's environment (BOOTMENU_STICK, BOOTMENU_APP_DIR, ...) is the same on every backend and stays in
 * juce/app/BootMenu.h. See src/plat/plat.h for the backend switch. */
#ifndef SP16_PLAT_STORAGE_H
#define SP16_PLAT_STORAGE_H
#include "plat.h"

#if SP16_PLAT_STOCK
#include "stock/plat_storage_stock.h"
#else
#include "mainline/plat_storage_mainline.h"
#endif
#endif
