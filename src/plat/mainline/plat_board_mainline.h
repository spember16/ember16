/* [plat] mainline (Linux 6.12) backend of plat_board.h:
 *   PLAT_BOARD_UNIT_MARKER  /dev/spidev0.1: the panel MCU's spidev, which only the SP-16's 6.12 device tree
 *                           (subucom@1) creates; so sys::onUnit() is true on the unit (filter loop AUTO, start-up waits)
 *                           and false in QEMU / containers
 *   PLAT_FW_RELEASE_FILE    the kernel release (6.12.x): shown in UTILITY > INFORMATION, part of the GPU probe key */
#ifndef SP16_PLAT_BOARD_MAINLINE_H
#define SP16_PLAT_BOARD_MAINLINE_H

#define PLAT_BOARD_UNIT_MARKER "/dev/spidev0.1"
#define PLAT_FW_RELEASE_FILE "/proc/sys/kernel/osrelease"

#endif
