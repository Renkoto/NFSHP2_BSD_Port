// OpenGL context creation for the Unix SDL2 host.
// Uses SDL_GL_* to create a core-profile OpenGL 3.3 context.

#include "indep/inc/Ecstasy.hpp"

#ifdef HP2_ENABLE_OPENGL

#include <SDL.h>
#include <stdexcept>
#include <string>

namespace hp2 {

// Requests an OpenGL 3.3 core context. SDL reads these attributes when the
// window is created (pixel format) and when the context is created, so call
// this before SDL_CreateWindow with SDL_WINDOW_OPENGL. The scene is rendered
// offscreen, so the default framebuffer only needs colour.
void PrepareOpenGLWindowAttributes()
{
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_MAJOR_VERSION, 3);
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_MINOR_VERSION, 3);
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_PROFILE_MASK, SDL_GL_CONTEXT_PROFILE_CORE);
    SDL_GL_SetAttribute(SDL_GL_DOUBLEBUFFER, 1);
}

// Creates an OpenGL 3.3 core context bound to the SDL window.
// The caller must make it current before constructing EcstasyOpenGLDevice.
void* CreateOpenGLContext(SDL_Window* window)
{
    PrepareOpenGLWindowAttributes();

    SDL_GLContext context=SDL_GL_CreateContext(window);
    if(!context)
        throw std::runtime_error(std::string("OpenGL 3.3 core context creation failed: ")+SDL_GetError());

    if(SDL_GL_MakeCurrent(window,context)!=0) {
        SDL_GL_DeleteContext(context);
        throw std::runtime_error(std::string("SDL_GL_MakeCurrent failed: ")+SDL_GetError());
    }

    // The driver may hand back something other than what was asked for.
    int major=0,minor=0,profile=0;
    SDL_GL_GetAttribute(SDL_GL_CONTEXT_MAJOR_VERSION,&major);
    SDL_GL_GetAttribute(SDL_GL_CONTEXT_MINOR_VERSION,&minor);
    SDL_GL_GetAttribute(SDL_GL_CONTEXT_PROFILE_MASK,&profile);
    if(major<3 || (major==3 && minor<3) || (profile&SDL_GL_CONTEXT_PROFILE_CORE)==0) {
        SDL_GL_DeleteContext(context);
        throw std::runtime_error("The driver did not provide an OpenGL 3.3 core context (got "+
            std::to_string(major)+"."+std::to_string(minor)+(profile&SDL_GL_CONTEXT_PROFILE_CORE?" core":" non-core")+")");
    }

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
