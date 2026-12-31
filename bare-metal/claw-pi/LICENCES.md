# Licences of what claw-pi adds to Flow OS

The licences of Flow OS itself, with the texts: [../flow-os-pi/LICENCES.md](../flow-os-pi/LICENCES.md). Here is only what the graphics chip brings (issue #199).

| What | Whose | From |
|---|---|---|
| the words of three programs in [src/orb3d-code.h](src/orb3d-code.h) | our shader [shader/orb-chip.frag](shader/orb-chip.frag), compiled by Mesa 25.2.4. Its driver vc4 is MIT, Copyright 2014 Scott Mansell, 2014 Broadcom. Nothing of Mesa's text is in the image | https://archive.mesa3d.org |
| [shader/mesa-25.2.4.patch](shader/mesa-25.2.4.patch), only to make those words | changes files of Mesa that are MIT | the same |
| lists and records ([src/orb3d.c](src/orb3d.c)), registers ([src/v3d-run.c](src/v3d-run.c)), layers ([src/chip.cpp](src/chip.cpp)) | ours, after Broadcom's "VideoCore IV 3D Architecture Reference Guide". The order of the writes, the caches to clear, the counters and the message for a layer are facts read in Linux (`drivers/gpu/drm/vc4`), none of its code is here | https://docs.broadcom.com/doc/12358545 |
| the order of the records | as in `../flow-os-pi/src/core/v3d.c`, from asurati/x03: BSD-2-Clause, Copyright (c) 2021 Amol Surati. The text is in the file of Flow OS, "BSD licence of x03" | https://github.com/asurati/x03 |
