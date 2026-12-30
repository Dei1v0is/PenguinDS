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

    Modified by PenguinDS (2026-12-29): ported to OpenGL ES 3.0 (no glBindFragDataLocation).
*/

#include "OpenGLSupport.h"

#ifdef OGLRENDERER_ENABLED

namespace melonDS
{

using Platform::Log;
using Platform::LogLevel;

namespace OpenGL
{

static bool CompileShader(GLuint id, const std::string& source, const std::string& name, const char* type)
{
    const char* sourceC = source.c_str();
    GLint len = static_cast<GLint>(source.length());
    glShaderSource(id, 1, &sourceC, &len);
    glCompileShader(id);

    GLint res = GL_FALSE;
    glGetShaderiv(id, GL_COMPILE_STATUS, &res);
    if (res != GL_TRUE)
    {
        GLint logLen = 0;
        glGetShaderiv(id, GL_INFO_LOG_LENGTH, &logLen);
        if (logLen < 1) logLen = 1024;
        std::string log(static_cast<size_t>(logLen) + 1, '\0');
        glGetShaderInfoLog(id, logLen, nullptr, log.data());
        Log(LogLevel::Error, "GLES3: failed to compile %s shader %s: %s\n", type, name.c_str(), log.c_str());
        return false;
    }

    return true;
}

static bool LinkProgram(GLuint result, GLuint vsId, GLuint fsId, const std::string& name)
{
    glAttachShader(result, vsId);
    glAttachShader(result, fsId);
    glLinkProgram(result);
    glDetachShader(result, vsId);
    glDetachShader(result, fsId);

    GLint res = GL_FALSE;
    glGetProgramiv(result, GL_LINK_STATUS, &res);
    if (res != GL_TRUE)
    {
        GLint logLen = 0;
        glGetProgramiv(result, GL_INFO_LOG_LENGTH, &logLen);
        if (logLen < 1) logLen = 1024;
        std::string log(static_cast<size_t>(logLen) + 1, '\0');
        glGetProgramInfoLog(result, logLen, nullptr, log.data());
        Log(LogLevel::Error, "GLES3: failed to link shader program %s: %s\n", name.c_str(), log.c_str());
        return false;
    }

    return true;
}

bool CompileVertexFragmentProgram(GLuint& result,
    const std::string& vs, const std::string& fs,
    const std::string& name,
    const std::initializer_list<AttributeTarget>& vertexInAttrs)
{
    GLuint vsId = glCreateShader(GL_VERTEX_SHADER);
    GLuint fsId = glCreateShader(GL_FRAGMENT_SHADER);
    result = glCreateProgram();

    bool ok = false;
    if (vsId && fsId && result)
    {
        if (CompileShader(vsId, vs, name, "vertex") &&
            CompileShader(fsId, fs, name, "fragment"))
        {
            for (const AttributeTarget& target : vertexInAttrs)
            {
                glBindAttribLocation(result, target.Location, target.Name);
            }
            ok = LinkProgram(result, vsId, fsId, name);
        }
    }

    if (fsId) glDeleteShader(fsId);
    if (vsId) glDeleteShader(vsId);

    if (!ok && result)
    {
        glDeleteProgram(result);
        result = 0;
    }

    return ok;
}

}
}

#endif // OGLRENDERER_ENABLED
