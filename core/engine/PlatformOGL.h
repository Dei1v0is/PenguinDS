/*
    Copyright 2016-2026 melonDS team

    This file is part of melonDS.

    melonDS is free software: you can redistribute it and/or modify it under
    the terms of the GNU General Public License as published by the Free
    Software Foundation, either version 3 of the License, or (at your option)
    any later version.

    melonDS is distributed in the hope that it will be useful, but WITHOUT ANY
    WARRANTY; without even the implied warranty of MERCHANTABILITY or FITNESS
    FOR A PARTICULAR PURPOSE. See the GNU General Public License for more details.

    You should have received a copy of the GNU General Public License along
    with melonDS. If not, see http://www.gnu.org/licenses/.

    Modified by PenguinDS (2026-12-29): Android OpenGL ES 3.0 / EGL backend headers.
*/

#ifndef PLATFORMOGL_H
#define PLATFORMOGL_H

#if defined(PENGUINDS_GLES3_3D)
#include <EGL/egl.h>
#include <GLES3/gl3.h>
#else
#error "PlatformOGL.h is configured for PENGUINDS_GLES3_3D (Android OpenGL ES 3.0)."
#endif

#endif // PLATFORMOGL_H
