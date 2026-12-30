/* SPDX-License-Identifier: AGPL-3.0-only */
/* Copyright (C) 2026 the EMBER16 authors */
/* [gpu612] Linux 6.12 GPU back end of gpufb.h (src/gpufb_gbm.c): EGL + GLES 2 on GBM / KMS with Mesa's open stack
 * (etnaviv on the GC2000 for drawing, imx-drm for scan-out). Built only by the hard-float 6.12 build
 * (SP16_PLAT=mainline SP16_ABI=hf, which compiles gpufb_gbm.c in place of the Vivante gpufb.c). */
#ifndef SP16_GPUFB_GBM_H
#define SP16_GPUFB_GBM_H
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Before gpufb_open (UI thread, before the GL thread starts): use this already open KMS device (the splash's screen,
 * fb612::handover: DRM master, the CRTC lit with `mode`, a struct drm_mode_modeinfo of 68 bytes) instead of opening
 * one. The fd is dup()ed: the caller keeps its own (master is shared by the two). fd < 0 = forget it. */
void gpufb_gbm_adopt(int drm_fd, uint32_t crtc, uint32_t conn, const void *mode68);

/* GL thread: where the swap time went since the last call, per frame: "async egl 1.20 flip 0.40 wait 0.10 ms/frame,
 * lost 0" (egl = eglSwapBuffers, flip = the page flip ioctl, wait = waiting for a flip's vertical blank). Resets. */
void gpufb_gbm_swap_stats(char *out, int n);

#ifdef __cplusplus
}
#endif
#endif
