// OpenGL context creation for the Unix SDL2 host.
// Uses SDL_GL_* to create a core-profile OpenGL 3.3 context.

#include "indep/inc/Ecstasy.hpp"

#ifdef HP2_ENABLE_OPENGL

#include <SDL.h>
#include <stdexcept>

namespace hp2 {

// Creates an OpenGL 3.3 core context bound to the SDL window.
// The caller must make it current before constructing EcstasyOpenGLDevice.
void* CreateOpenGLContext(SDL_Window* window)
{
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_MAJOR_VERSION, 3);
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_MINOR_VERSION, 3);
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_PROFILE_MASK, SDL_GL_CONTEXT_PROFILE_CORE);
    SDL_GL_SetAttribute(SDL_GL_DOUBLEBUFFER, 1);
    SDL_GL_SetAttribute(SDL_GL_DEPTH_SIZE, 24);
    SDL_GL_SetAttribute(SDL_GL_STENCIL_SIZE, 8);

    SDL_GLContext context=SDL_GL_CreateContext(window);
    if(!context)
        throw std::runtime_error(std::string("SDL_GL_CreateContext failed: ")+SDL_GetError());

    if(SDL_GL_MakeCurrent(window,context)!=0)
        throw std::runtime_error(std::string("SDL_GL_MakeCurrent failed: ")+SDL_GetError());

    return static_cast<void*>(context);
}

void DestroyOpenGLContext(void* context)
{
    if(context)
        SDL_GL_DeleteContext(static_cast<SDL_GLContext>(context));
}

// Callbacks for EcstasyOpenGLDevice: no SDL dependency inside ecstasyo.cpp.
void MakeOpenGLCurrent(void* window,void* context)
{
    SDL_GL_MakeCurrent(static_cast<SDL_Window*>(window),static_cast<SDL_GLContext>(context));
}

void SwapOpenGLBuffers(void* window)
{
    SDL_GL_SwapWindow(static_cast<SDL_Window*>(window));
}

void GetOpenGLDrawableSize(void* window,int* width,int* height)
{
    SDL_GL_GetDrawableSize(static_cast<SDL_Window*>(window),width,height);
}

void* GetOpenGLProcAddress(const char* name)
{
    return SDL_GL_GetProcAddress(name);
}

void SetOpenGLSwapInterval(void* window,int interval)
{
    (void)window;
    SDL_GL_SetSwapInterval(interval);
}

} // namespace hp2

#endif // HP2_ENABLE_OPENGL
