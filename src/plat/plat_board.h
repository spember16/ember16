/* [plat] Board identity (sp16_hal_board.h):
 *   PLAT_BOARD_UNIT_MARKER   a file only the real unit has (System.h sys::onUnit: unit-only actions such as the USB
 *                            gadget switch run only when it exists and the emulator's shim is absent)
 *   PLAT_FW_RELEASE_FILE     the firmware release text (UTILITY > INFORMATION, the GPU probe's "passed before" key)
 * See src/plat/plat.h for the backend switch. */
#ifndef SP16_PLAT_BOARD_H
#define SP16_PLAT_BOARD_H
#include "plat.h"

#if SP16_PLAT_STOCK
#include "stock/plat_board_stock.h"
#else
#include "mainline/plat_board_mainline.h"
#endif
#endif
