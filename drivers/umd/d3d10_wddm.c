/*
 * d3d10_wddm.c - Freedreno (Adreno 710) pipe_screen entrypoint for ruanumd.dll.
 * SPDX-License-Identifier: MIT.
 */

#include <stdlib.h>
#include "freedreno/drm/freedreno_drm_public.h"
#include "pipe/p_screen.h"

struct pipe_screen *d3d10_create_screen(void);

struct pipe_screen *
d3d10_create_screen(void)
{
   if (!getenv("FD_MESA_DEBUG"))
      _putenv_s("FD_MESA_DEBUG", "noubwc");

   return fd_drm_screen_create_renderonly(-1, NULL, NULL);
}
