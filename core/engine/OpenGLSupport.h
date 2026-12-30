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

    Modified by PenguinDS (2026-12-29): stripped unused compute/cache APIs for GLES 3.0.
*/

#ifndef OPENGLSUPPORT_H
#define OPENGLSUPPORT_H

#include <initializer_list>
#include <string>

#include "Platform.h"
#include "PlatformOGL.h"

namespace melonDS::OpenGL
{

struct AttributeTarget
{
    const char* Name;
    u32 Location;
};

bool CompileVertexFragmentProgram(GLuint& result,
    const std::string& vs, const std::string& fs,
    const std::string& name,
    const std::initializer_list<AttributeTarget>& vertexInAttrs);

}

#endif // OPENGLSUPPORT_H
