// OpenGL graphics backend for Ecstasy.
// Step 1: textured screen polygon rendering for UI/menu.
// No SDL dependency: the host passes window/context lifecycle callbacks.
//
// OpenGL functions are loaded at runtime via the getProcAddress callback
// (SDL_GL_GetProcAddress on Unix). No libGL link, no GLAD/GLEW.

#include "indep/inc/Ecstasy.hpp"
#include "indep/inc/NativeRenderSettings.hpp"
#include "indep/inc/Texture.hpp"
#include "indep/inc/FlailerChunks.hpp"

#ifdef HP2_ENABLE_OPENGL

#include "ecstasogl_shaders.hpp"
#include <GL/glcorearb.h>
#include <cstdio>
#include <cstring>
#include <stdexcept>
#include <unordered_map>
#include <vector>

namespace hp2 {

namespace {

// OpenGL function pointers loaded at runtime.
struct GLProcs {
    void (*ClearColor)(float,float,float,float){};
    void (*Clear)(unsigned int){};
    void (*Viewport)(int,int,int,int){};
    void (*Enable)(unsigned int){};
    void (*Disable)(unsigned int){};
    void (*BlendFunc)(unsigned int,unsigned int){};
    void (*BlendEquation)(unsigned int){};
    void (*BlendColor)(float,float,float,float){};
    void (*Scissor)(int,int,int,int){};
    void (*DepthFunc)(unsigned int){};
    void (*DepthMask)(bool){};
    void (*ColorMask)(bool,bool,bool,bool){};
    void (*ProvokingVertex)(unsigned int){};
    void (*ActiveTexture)(unsigned int){};
    void (*BindTexture)(unsigned int,unsigned int){};
    void (*TexParameteri)(unsigned int,unsigned int,int){};
    void (*TexImage2D)(unsigned int,int,int,int,int,int,unsigned int,unsigned int,const void*){};
    void (*GenerateMipmap)(unsigned int){};
    void (*DeleteTextures)(int,const unsigned int*){};
    void (*GenTextures)(int,unsigned int*){};
    void (*PixelStorei)(unsigned int,int){};
    void (*CreateProgram)(){};
    unsigned int (*CreateProgramId)(){};
    void (*DeleteProgram)(unsigned int){};
    unsigned int (*CreateShader)(unsigned int){};
    void (*DeleteShader)(unsigned int){};
    void (*ShaderSource)(unsigned int,int,const char*const*,const int*){};
    void (*CompileShader)(unsigned int){};
    void (*AttachShader)(unsigned int,unsigned int){};
    void (*LinkProgram)(unsigned int){};
    void (*UseProgram)(unsigned int){};
    void (*GetShaderiv)(unsigned int,unsigned int,int*){};
    void (*GetShaderInfoLog)(unsigned int,int,int*,char*){};
    void (*GetProgramiv)(unsigned int,unsigned int,int*){};
    void (*GetProgramInfoLog)(unsigned int,int,int*,char*){};
    int (*GetUniformLocation)(unsigned int,const char*){};
    void (*Uniform1i)(int,int){};
    void (*Uniform1f)(int,float){};
    void (*Uniform4f)(int,float,float,float,float){};
    void (*UniformMatrix4fv)(int,int,bool,const float*){};
    void (*GenVertexArrays)(int,unsigned int*){};
    void (*DeleteVertexArrays)(int,const unsigned int*){};
    void (*BindVertexArray)(unsigned int){};
    void (*GenBuffers)(int,unsigned int*){};
    void (*DeleteBuffers)(int,const unsigned int*){};
    void (*BindBuffer)(unsigned int,unsigned int){};
    void (*BufferData)(unsigned int,long long,const void*,unsigned int){};
    void (*VertexAttribPointer)(unsigned int,int,unsigned int,bool,int,const void*){};
    void (*EnableVertexAttribArray)(unsigned int){};
    void (*DisableVertexAttribArray)(unsigned int){};
    void (*DrawArrays)(unsigned int,int,int){};
    void (*DrawElements)(unsigned int,int,unsigned int,const void*){};
    void (*Flush)(){};
    void (*Finish)(){};
    const unsigned char* (*GetString)(unsigned int){};
    void (*DebugMessageCallback)(void(*)(unsigned int,unsigned int,unsigned int,
        unsigned int,int,const char*,const void*),const void*){};
    void (*DebugMessageControl)(unsigned int,unsigned int,unsigned int,
        int,const unsigned int*,bool){};
    // Framebuffer objects.
    void (*BindFramebuffer)(unsigned int,unsigned int){};
    void (*DeleteFramebuffers)(int,const unsigned int*){};
    void (*GenFramebuffers)(int,unsigned int*){};
    void (*FramebufferTexture2D)(unsigned int,unsigned int,unsigned int,unsigned int,int){};
    unsigned int (*CheckFramebufferStatus)(unsigned int){};
    void (*BlitFramebuffer)(int,int,int,int,int,int,int,int,unsigned int,unsigned int){};
    void (*ReadBuffer)(unsigned int){};
    void (*DrawBuffer)(unsigned int){};
    // Renderbuffers (MSAA).
    void (*GenRenderbuffers)(int,unsigned int*){};
    void (*DeleteRenderbuffers)(int,const unsigned int*){};
    void (*BindRenderbuffer)(unsigned int,unsigned int){};
    void (*RenderbufferStorageMultisample)(unsigned int,unsigned int,unsigned int,int,int){};
    void (*FramebufferRenderbuffer)(unsigned int,unsigned int,unsigned int,unsigned int){};

    bool load(void* (*getProcAddress)(const char*))
    {
        if(!getProcAddress)return false;
        // Explicit mapping: member name -> OpenGL function name.
        auto sym=[&](const char* glName) -> void* {
            return getProcAddress(glName);
        };
        ClearColor=reinterpret_cast<decltype(ClearColor)>(sym("glClearColor"));
        Clear=reinterpret_cast<decltype(Clear)>(sym("glClear"));
        Viewport=reinterpret_cast<decltype(Viewport)>(sym("glViewport"));
        Enable=reinterpret_cast<decltype(Enable)>(sym("glEnable"));
        Disable=reinterpret_cast<decltype(Disable)>(sym("glDisable"));
        BlendFunc=reinterpret_cast<decltype(BlendFunc)>(sym("glBlendFunc"));
        BlendEquation=reinterpret_cast<decltype(BlendEquation)>(sym("glBlendEquation"));
        BlendColor=reinterpret_cast<decltype(BlendColor)>(sym("glBlendColor"));
        Scissor=reinterpret_cast<decltype(Scissor)>(sym("glScissor"));
        DepthFunc=reinterpret_cast<decltype(DepthFunc)>(sym("glDepthFunc"));
        DepthMask=reinterpret_cast<decltype(DepthMask)>(sym("glDepthMask"));
        ColorMask=reinterpret_cast<decltype(ColorMask)>(sym("glColorMask"));
        ProvokingVertex=reinterpret_cast<decltype(ProvokingVertex)>(sym("glProvokingVertex"));
        ActiveTexture=reinterpret_cast<decltype(ActiveTexture)>(sym("glActiveTexture"));
        BindTexture=reinterpret_cast<decltype(BindTexture)>(sym("glBindTexture"));
        TexParameteri=reinterpret_cast<decltype(TexParameteri)>(sym("glTexParameteri"));
        TexImage2D=reinterpret_cast<decltype(TexImage2D)>(sym("glTexImage2D"));
        GenerateMipmap=reinterpret_cast<decltype(GenerateMipmap)>(sym("glGenerateMipmap"));
        DeleteTextures=reinterpret_cast<decltype(DeleteTextures)>(sym("glDeleteTextures"));
        GenTextures=reinterpret_cast<decltype(GenTextures)>(sym("glGenTextures"));
        PixelStorei=reinterpret_cast<decltype(PixelStorei)>(sym("glPixelStorei"));
        CreateProgramId=reinterpret_cast<decltype(CreateProgramId)>(sym("glCreateProgram"));
        DeleteProgram=reinterpret_cast<decltype(DeleteProgram)>(sym("glDeleteProgram"));
        CreateShader=reinterpret_cast<decltype(CreateShader)>(sym("glCreateShader"));
        DeleteShader=reinterpret_cast<decltype(DeleteShader)>(sym("glDeleteShader"));
        ShaderSource=reinterpret_cast<decltype(ShaderSource)>(sym("glShaderSource"));
        CompileShader=reinterpret_cast<decltype(CompileShader)>(sym("glCompileShader"));
        AttachShader=reinterpret_cast<decltype(AttachShader)>(sym("glAttachShader"));
        LinkProgram=reinterpret_cast<decltype(LinkProgram)>(sym("glLinkProgram"));
        UseProgram=reinterpret_cast<decltype(UseProgram)>(sym("glUseProgram"));
        GetShaderiv=reinterpret_cast<decltype(GetShaderiv)>(sym("glGetShaderiv"));
        GetShaderInfoLog=reinterpret_cast<decltype(GetShaderInfoLog)>(sym("glGetShaderInfoLog"));
        GetProgramiv=reinterpret_cast<decltype(GetProgramiv)>(sym("glGetProgramiv"));
        GetProgramInfoLog=reinterpret_cast<decltype(GetProgramInfoLog)>(sym("glGetProgramInfoLog"));
        GetUniformLocation=reinterpret_cast<decltype(GetUniformLocation)>(sym("glGetUniformLocation"));
        Uniform1i=reinterpret_cast<decltype(Uniform1i)>(sym("glUniform1i"));
        Uniform1f=reinterpret_cast<decltype(Uniform1f)>(sym("glUniform1f"));
        Uniform4f=reinterpret_cast<decltype(Uniform4f)>(sym("glUniform4f"));
        UniformMatrix4fv=reinterpret_cast<decltype(UniformMatrix4fv)>(sym("glUniformMatrix4fv"));
        GenVertexArrays=reinterpret_cast<decltype(GenVertexArrays)>(sym("glGenVertexArrays"));
        DeleteVertexArrays=reinterpret_cast<decltype(DeleteVertexArrays)>(sym("glDeleteVertexArrays"));
        BindVertexArray=reinterpret_cast<decltype(BindVertexArray)>(sym("glBindVertexArray"));
        GenBuffers=reinterpret_cast<decltype(GenBuffers)>(sym("glGenBuffers"));
        DeleteBuffers=reinterpret_cast<decltype(DeleteBuffers)>(sym("glDeleteBuffers"));
        BindBuffer=reinterpret_cast<decltype(BindBuffer)>(sym("glBindBuffer"));
        BufferData=reinterpret_cast<decltype(BufferData)>(sym("glBufferData"));
        VertexAttribPointer=reinterpret_cast<decltype(VertexAttribPointer)>(sym("glVertexAttribPointer"));
        EnableVertexAttribArray=reinterpret_cast<decltype(EnableVertexAttribArray)>(sym("glEnableVertexAttribArray"));
        DisableVertexAttribArray=reinterpret_cast<decltype(DisableVertexAttribArray)>(sym("glDisableVertexAttribArray"));
        DrawArrays=reinterpret_cast<decltype(DrawArrays)>(sym("glDrawArrays"));
        DrawElements=reinterpret_cast<decltype(DrawElements)>(sym("glDrawElements"));
        Flush=reinterpret_cast<decltype(Flush)>(sym("glFlush"));
        Finish=reinterpret_cast<decltype(Finish)>(sym("glFinish"));
        GetString=reinterpret_cast<decltype(GetString)>(sym("glGetString"));
        DebugMessageCallback=reinterpret_cast<decltype(DebugMessageCallback)>(sym("glDebugMessageCallback"));
        DebugMessageControl=reinterpret_cast<decltype(DebugMessageControl)>(sym("glDebugMessageControl"));
        BindFramebuffer=reinterpret_cast<decltype(BindFramebuffer)>(sym("glBindFramebuffer"));
        DeleteFramebuffers=reinterpret_cast<decltype(DeleteFramebuffers)>(sym("glDeleteFramebuffers"));
        GenFramebuffers=reinterpret_cast<decltype(GenFramebuffers)>(sym("glGenFramebuffers"));
        FramebufferTexture2D=reinterpret_cast<decltype(FramebufferTexture2D)>(sym("glFramebufferTexture2D"));
        CheckFramebufferStatus=reinterpret_cast<decltype(CheckFramebufferStatus)>(sym("glCheckFramebufferStatus"));
        BlitFramebuffer=reinterpret_cast<decltype(BlitFramebuffer)>(sym("glBlitFramebuffer"));
        ReadBuffer=reinterpret_cast<decltype(ReadBuffer)>(sym("glReadBuffer"));
        DrawBuffer=reinterpret_cast<decltype(DrawBuffer)>(sym("glDrawBuffer"));
        GenRenderbuffers=reinterpret_cast<decltype(GenRenderbuffers)>(sym("glGenRenderbuffers"));
        DeleteRenderbuffers=reinterpret_cast<decltype(DeleteRenderbuffers)>(sym("glDeleteRenderbuffers"));
        BindRenderbuffer=reinterpret_cast<decltype(BindRenderbuffer)>(sym("glBindRenderbuffer"));
        RenderbufferStorageMultisample=reinterpret_cast<decltype(RenderbufferStorageMultisample)>(sym("glRenderbufferStorageMultisample"));
        FramebufferRenderbuffer=reinterpret_cast<decltype(FramebufferRenderbuffer)>(sym("glFramebufferRenderbuffer"));
        return ClearColor && Clear && Viewport && Enable && Disable &&
               BlendFunc && Scissor && BindTexture && TexParameteri && TexImage2D &&
               CreateProgramId && CreateShader && ShaderSource && CompileShader &&
               AttachShader && LinkProgram && UseProgram && GetUniformLocation &&
               GenVertexArrays && BindVertexArray && GenBuffers && BindBuffer &&
               BufferData && VertexAttribPointer && EnableVertexAttribArray &&
               DrawArrays && GetString &&
               BindFramebuffer && FramebufferTexture2D && CheckFramebufferStatus &&
               GenRenderbuffers && BindRenderbuffer && RenderbufferStorageMultisample &&
               FramebufferRenderbuffer;
    }
};

// KHR_debug callback (no GLAPIENTRY in GL 3.3 core headers).
void GlDebugMessageCallback(unsigned int source,unsigned int type,
    unsigned int id,unsigned int severity,int length,const char* message,
    const void* /*userParam*/)
{
    const char* sev="?";
    switch(severity) {
        case 0x91B6: sev="HIGH";break;
        case 0x91B7: sev="MEDIUM";break;
        case 0x91B8: sev="LOW";break;
        case 0x8268: sev="INFO";break;
    }
    std::fprintf(stderr,"[GL %s] %s (id=%u)\n",sev,message?message:"",id);
}

} // namespace

// OpenGL texture handle for a TextureInfo.
struct GlTexture {
    unsigned int id{};
    std::uint32_t width{};
    std::uint32_t height{};
    bool uploaded{};
};

// OpenGL framebuffer object for a render target.
struct GlRenderTarget {
    unsigned int fbo{};
    unsigned int colorTexture{};
    unsigned int depthTexture{};
    std::uint32_t width{};
    std::uint32_t height{};
    bool complete{};
};

// Compiled shader program.
struct GlProgram {
    unsigned int id{};
    int locModelToClip{-1};
    int locClipMapping{-1};
    int locDrawParams{-1};
    int locImageTexture{-1};
    int locTextureFunction{-1};
    bool valid{};
};

struct EcstasyOpenGLDevice::Storage {
    std::uint32_t width{};
    std::uint32_t height{};
    bool vsync{};
    EcstasyTextureFilter textureFilter{EcstasyTextureFilter::Authored};
    EcstasyAntialiasing antialiasing{EcstasyAntialiasing::Off};
    bool sharpScaling{};
    std::uint32_t anisotropy{1};
    void* nativeWindow{};
    void* context{};
    void (*makeCurrent)(void* window,void* context){};
    void (*swapBuffers)(void* window){};
    void (*setSwapInterval)(void* window,int interval){};
    void* (*getProcAddress)(const char* name){};
    void (*destroyContext)(void* context){};
    GLProcs gl{};
    bool ready{};

    // Shader programs.
    GlProgram screenProgram{};
    GlProgram postProcessProgram{};

    // Default 1x1 white texture for draws without a texture.
    GlTexture whiteTexture{};

    // Texture cache: TextureInfo* -> OpenGL texture id.
    std::unordered_map<const TextureInfo*,GlTexture> textures{};

    // Render target cache: target id -> OpenGL framebuffer.
    std::unordered_map<int,GlRenderTarget> renderTargets{};

    // Vertex buffer for screen polygons.
    unsigned int vao{};
    unsigned int vbo{};
    std::size_t vboCapacity{};

    // MSAA renderbuffers and framebuffer for the default target.
    int msaaSamples{};
    unsigned int msaaFbo{};
    unsigned int msaaColorRb{};
    unsigned int msaaDepthRb{};
};

// ---------------------------------------------------------------------------
// Shader utilities (take GLProcs& explicitly)
// ---------------------------------------------------------------------------

static unsigned int CompileShader(GLProcs& gl,unsigned int type,const char* source)
{
    unsigned int shader=gl.CreateShader(type);
    const char* src=source;
    gl.ShaderSource(shader,1,&src,nullptr);
    gl.CompileShader(shader);
    int ok=0;gl.GetShaderiv(shader,0x8B81,&ok); // GL_COMPILE_STATUS
    if(!ok) {
        char log[1024]{};int len=0;
        gl.GetShaderInfoLog(shader,sizeof(log)-1,&len,log);
        std::fprintf(stderr,"[GL] Shader compile error: %.*s\n",len,log);
        gl.DeleteShader(shader);
        return 0;
    }
    return shader;
}

static unsigned int LinkProgram(GLProcs& gl,unsigned int vert,unsigned int frag)
{
    unsigned int prog=gl.CreateProgramId();
    gl.AttachShader(prog,vert);gl.AttachShader(prog,frag);
    gl.LinkProgram(prog);
    int ok=0;gl.GetProgramiv(prog,0x8B82,&ok); // GL_LINK_STATUS
    if(!ok) {
        char log[1024]{};int len=0;
        gl.GetProgramInfoLog(prog,sizeof(log)-1,&len,log);
        std::fprintf(stderr,"[GL] Program link error: %.*s\n",len,log);
        gl.DeleteProgram(prog);
        return 0;
    }
    return prog;
}

static void EnsureScreenProgram(EcstasyOpenGLDevice::Storage& s)
{
    if(s.screenProgram.valid)return;
    GLProcs& gl=s.gl;
    unsigned int vert=CompileShader(gl,0x8B31,opengl::glScreenVertex);   // GL_VERTEX_SHADER
    unsigned int frag=CompileShader(gl,0x8B30,opengl::glScreenFragment); // GL_FRAGMENT_SHADER
    if(!vert || !frag)return;
    unsigned int prog=LinkProgram(gl,vert,frag);
    gl.DeleteShader(vert);gl.DeleteShader(frag);
    if(!prog)return;
    s.screenProgram.id=prog;
    s.screenProgram.locModelToClip=gl.GetUniformLocation(prog,"u_modelToClip");
    s.screenProgram.locClipMapping=gl.GetUniformLocation(prog,"u_clipMapping");
    s.screenProgram.locDrawParams=gl.GetUniformLocation(prog,"u_drawParams");
    s.screenProgram.locImageTexture=gl.GetUniformLocation(prog,"u_imageTexture");
    s.screenProgram.valid=true;
}

static void EnsurePostProcessProgram(EcstasyOpenGLDevice::Storage& s)
{
    if(s.postProcessProgram.valid)return;
    GLProcs& gl=s.gl;
    unsigned int vert=CompileShader(gl,0x8B31,opengl::glPostProcessVertex);   // GL_VERTEX_SHADER
    unsigned int frag=CompileShader(gl,0x8B30,opengl::glPostProcessFragment); // GL_FRAGMENT_SHADER
    if(!vert || !frag)return;
    unsigned int prog=LinkProgram(gl,vert,frag);
    gl.DeleteShader(vert);gl.DeleteShader(frag);
    if(!prog)return;
    s.postProcessProgram.id=prog;
    s.postProcessProgram.locClipMapping=gl.GetUniformLocation(prog,"u_clipMapping");
    s.postProcessProgram.locImageTexture=gl.GetUniformLocation(prog,"u_imageTexture");
    s.postProcessProgram.locTextureFunction=gl.GetUniformLocation(prog,"u_textureFunction");
    s.postProcessProgram.locDrawParams=gl.GetUniformLocation(prog,"u_drawParams");
    s.postProcessProgram.valid=true;
}

// ---------------------------------------------------------------------------
// Texture upload
// ---------------------------------------------------------------------------

static GlTexture UploadTexture(GLProcs& gl,const TextureInfo& info)
{
    GlTexture result{};
    gl.GenTextures(1,&result.id);
    gl.BindTexture(0x0DE1,result.id); // GL_TEXTURE_2D

    // Decode to RGBA using the shared decoder.
    std::uint32_t width=0,height=0;
    auto rgba=DecodeTextureMipRgba(info,0,0,info.pixels.size,width,height,true);
    if(rgba.empty()) {
        // Fallback: 1x1 white texture.
        std::uint8_t white[4]={255,255,255,255};
        gl.TexImage2D(0x0DE1,0,0x1908,1,1,0,0x1908,0x1401,white); // GL_RGBA, GL_UNSIGNED_BYTE
        result.width=1;result.height=1;
    } else {
        gl.PixelStorei(0x0D01,1); // GL_UNPACK_ALIGNMENT = 1
        gl.TexImage2D(0x0DE1,0,0x1908,static_cast<int>(width),static_cast<int>(height),0,
            0x1908,0x1401,rgba.data()); // GL_RGBA, GL_UNSIGNED_BYTE
        result.width=width;result.height=height;
    }

    gl.TexParameteri(0x0DE1,0x2801,0x2600); // GL_TEXTURE_MIN_FILTER, GL_NEAREST
    gl.TexParameteri(0x0DE1,0x2800,0x2600); // GL_TEXTURE_MAG_FILTER, GL_NEAREST
    gl.TexParameteri(0x0DE1,0x2802,0x2901); // GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE
    gl.TexParameteri(0x0DE1,0x2803,0x2901); // GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE

    result.uploaded=true;
    return result;
}

static void BindTexture(GLProcs& gl,EcstasyOpenGLDevice::Storage& s,const TextureInfo* info)
{
    if(!info) {
        gl.ActiveTexture(0x84C0); // GL_TEXTURE0
        gl.BindTexture(0x0DE1,0);
        return;
    }
    auto it=s.textures.find(info);
    if(it==s.textures.end()) {
        it=s.textures.emplace(info,UploadTexture(gl,*info)).first;
    }
    gl.ActiveTexture(0x84C0); // GL_TEXTURE0
    gl.BindTexture(0x0DE1,it->second.id);
}

// ---------------------------------------------------------------------------
// Render target (framebuffer) management
// ---------------------------------------------------------------------------

static GlRenderTarget& GetOrCreateRenderTarget(GLProcs& gl,EcstasyOpenGLDevice::Storage& s,int targetId,std::uint32_t width,std::uint32_t height)
{
    auto it=s.renderTargets.find(targetId);
    if(it!=s.renderTargets.end()) {
        auto& rt=it->second;
        if(rt.width==width && rt.height==height)return rt;
        // Size changed: rebuild.
        if(rt.fbo)gl.DeleteFramebuffers(1,&rt.fbo);
        if(rt.colorTexture)gl.DeleteTextures(1,&rt.colorTexture);
        if(rt.depthTexture)gl.DeleteTextures(1,&rt.depthTexture);
        rt=GlRenderTarget{};
    }
    auto& rt=s.renderTargets[targetId];
    rt.width=width;rt.height=height;

    // Color texture.
    gl.GenTextures(1,&rt.colorTexture);
    gl.BindTexture(0x0DE1,rt.colorTexture);
    gl.TexImage2D(0x0DE1,0,0x1908,static_cast<int>(width),static_cast<int>(height),0,
        0x1908,0x1401,nullptr); // GL_RGBA, GL_UNSIGNED_BYTE
    gl.TexParameteri(0x0DE1,0x2801,0x2600); // GL_NEAREST
    gl.TexParameteri(0x0DE1,0x2800,0x2600);
    gl.TexParameteri(0x0DE1,0x2802,0x2901); // GL_CLAMP_TO_EDGE
    gl.TexParameteri(0x0DE1,0x2803,0x2901);

    // Depth texture.
    gl.GenTextures(1,&rt.depthTexture);
    gl.BindTexture(0x0DE1,rt.depthTexture);
    gl.TexImage2D(0x0DE1,0,0x1902,static_cast<int>(width),static_cast<int>(height),0,
        0x1902,0x1401,nullptr); // GL_DEPTH_COMPONENT, GL_UNSIGNED_BYTE
    gl.TexParameteri(0x0DE1,0x2801,0x2600);
    gl.TexParameteri(0x0DE1,0x2800,0x2600);

    // Framebuffer.
    gl.GenFramebuffers(1,&rt.fbo);
    gl.BindFramebuffer(0x8D40,rt.fbo); // GL_FRAMEBUFFER
    gl.FramebufferTexture2D(0x8D40,0x8D00,0x0DE1,rt.colorTexture,0); // GL_COLOR_ATTACHMENT0
    gl.FramebufferTexture2D(0x8D40,0x8D00,0x0DE1,rt.depthTexture,0); // GL_DEPTH_ATTACHMENT (reuse enum)
    auto status=gl.CheckFramebufferStatus(0x8D40); // GL_FRAMEBUFFER
    rt.complete=(status==0x8CD5); // GL_FRAMEBUFFER_COMPLETE
    gl.BindFramebuffer(0x8D40,0); // Unbind
    gl.BindTexture(0x0DE1,0);

    return rt;
}

static void BindRenderTarget(GLProcs& gl,EcstasyOpenGLDevice::Storage& s,const EcstasyRenderTarget* target)
{
    if(!target || target->id==0) {
        if(s.msaaFbo) {
            gl.BindFramebuffer(0x8D40,s.msaaFbo); // MSAA framebuffer
        } else {
            gl.BindFramebuffer(0x8D40,0); // Default framebuffer
        }
        gl.Viewport(0,0,static_cast<int>(s.width),static_cast<int>(s.height));
        return;
    }
    auto& rt=GetOrCreateRenderTarget(gl,s,target->id,
        static_cast<std::uint32_t>(target->width),
        static_cast<std::uint32_t>(target->height));
    gl.BindFramebuffer(0x8D40,rt.fbo);
    gl.Viewport(0,0,static_cast<int>(rt.width),static_cast<int>(rt.height));
}

static void DestroyRenderTargets(GLProcs& gl,EcstasyOpenGLDevice::Storage& s)
{
    for(auto& [id,rt]:s.renderTargets) { (void)id;
        if(rt.fbo)gl.DeleteFramebuffers(1,&rt.fbo);
        if(rt.colorTexture)gl.DeleteTextures(1,&rt.colorTexture);
        if(rt.depthTexture)gl.DeleteTextures(1,&rt.depthTexture);
    }
    s.renderTargets.clear();
}

static void DestroyMsaaFramebuffer(GLProcs& gl,EcstasyOpenGLDevice::Storage& s)
{
    if(s.msaaFbo)gl.DeleteFramebuffers(1,&s.msaaFbo);
    if(s.msaaColorRb)gl.DeleteRenderbuffers(1,&s.msaaColorRb);
    if(s.msaaDepthRb)gl.DeleteRenderbuffers(1,&s.msaaDepthRb);
    s.msaaFbo=0;s.msaaColorRb=0;s.msaaDepthRb=0;
}

static void EnsureMsaaFramebuffer(GLProcs& gl,EcstasyOpenGLDevice::Storage& s,
    std::uint32_t width,std::uint32_t height)
{
    if(s.msaaSamples<=0)return;
    if(s.msaaFbo && s.msaaColorRb && s.msaaDepthRb)return;
    // Recreate if size changed (simple approach: destroy and recreate).
    DestroyMsaaFramebuffer(gl,s);
    gl.GenRenderbuffers(1,&s.msaaColorRb);
    gl.BindRenderbuffer(0x8D41,s.msaaColorRb); // GL_RENDERBUFFER
    gl.RenderbufferStorageMultisample(0x8D41,s.msaaSamples,0x8058,
        static_cast<int>(width),static_cast<int>(height)); // GL_RGBA8
    gl.GenRenderbuffers(1,&s.msaaDepthRb);
    gl.BindRenderbuffer(0x8D41,s.msaaDepthRb);
    gl.RenderbufferStorageMultisample(0x8D41,s.msaaSamples,0x81A7,
        static_cast<int>(width),static_cast<int>(height)); // GL_DEPTH_COMPONENT24
    gl.GenFramebuffers(1,&s.msaaFbo);
    gl.BindFramebuffer(0x8D40,s.msaaFbo); // GL_FRAMEBUFFER
    gl.FramebufferRenderbuffer(0x8D40,0x8D00,0x8D41,s.msaaColorRb); // GL_COLOR_ATTACHMENT0
    gl.FramebufferRenderbuffer(0x8D40,0x8D00,0x8D41,s.msaaDepthRb); // GL_DEPTH_ATTACHMENT
    auto status=gl.CheckFramebufferStatus(0x8D40);
    if(status!=0x8CD5) { // GL_FRAMEBUFFER_COMPLETE
        DestroyMsaaFramebuffer(gl,s);
    }
    gl.BindFramebuffer(0x8D40,0);
    gl.BindRenderbuffer(0x8D41,0);
}

// ---------------------------------------------------------------------------
// Vertex buffer helpers
// ---------------------------------------------------------------------------

struct ScreenVertex {
    float px,py,pz,pw;
    float tu,tv,tq;
    float cr,cg,cb,ca;
};

static void EnsureVertexBuffer(EcstasyOpenGLDevice::Storage& s,std::size_t needed)
{
    if(s.vboCapacity>=needed)return;
    if(s.vbo)s.gl.DeleteBuffers(1,&s.vbo);
    if(s.vao)s.gl.DeleteVertexArrays(1,&s.vao);
    s.vboCapacity=std::max<std::size_t>(needed*2,1024);
    GLProcs& gl=s.gl;
    gl.GenVertexArrays(1,&s.vao);
    gl.GenBuffers(1,&s.vbo);
    gl.BindVertexArray(s.vao);
    gl.BindBuffer(0x8892,s.vbo); // GL_ARRAY_BUFFER
    gl.BufferData(0x8892,s.vboCapacity*sizeof(ScreenVertex),nullptr,0x88E4); // GL_DYNAMIC_DRAW
    // position
    gl.EnableVertexAttribArray(0);
    gl.VertexAttribPointer(0,4,0x1401,false,sizeof(ScreenVertex),nullptr);
    // uvq
    gl.EnableVertexAttribArray(1);
    gl.VertexAttribPointer(1,3,0x1401,false,sizeof(ScreenVertex),
        reinterpret_cast<const void*>(offsetof(ScreenVertex,tu)));
    // color
    gl.EnableVertexAttribArray(2);
    gl.VertexAttribPointer(2,4,0x1401,false,sizeof(ScreenVertex),
        reinterpret_cast<const void*>(offsetof(ScreenVertex,cr)));
    gl.BindVertexArray(0);
}

// ---------------------------------------------------------------------------
// EcstasyOpenGLDevice implementation
// ---------------------------------------------------------------------------

EcstasyOpenGLDevice::EcstasyOpenGLDevice(const EcstasyOpenGLOptions& options)
    :storage_(std::make_unique<Storage>())
{
    storage_->width=0;
    storage_->height=0;
    storage_->vsync=options.vsync;
    storage_->textureFilter=options.textureFilter;
    storage_->antialiasing=options.antialiasing;
    // MSAA sample count: Off/Fxaa/SMAA -> 0, Msaa2 -> 2, Msaa4 -> 4, Msaa8 -> 8.
    switch(options.antialiasing) {
        case EcstasyAntialiasing::Msaa2:storage_->msaaSamples=2;break;
        case EcstasyAntialiasing::Msaa4:storage_->msaaSamples=4;break;
        case EcstasyAntialiasing::Msaa8:storage_->msaaSamples=8;break;
        default:storage_->msaaSamples=0;
    }
    storage_->sharpScaling=options.sharpScaling;
    storage_->anisotropy=options.anisotropy;
    storage_->nativeWindow=options.nativeWindow;
    storage_->context=options.context;
    storage_->makeCurrent=options.makeCurrent;
    storage_->swapBuffers=options.swapBuffers;
    storage_->setSwapInterval=options.setSwapInterval;
    storage_->getProcAddress=options.getProcAddress;
    storage_->destroyContext=options.destroyContext;

    if(storage_->makeCurrent)
        storage_->makeCurrent(storage_->nativeWindow,storage_->context);

    if(!storage_->gl.load(storage_->getProcAddress))
        throw std::runtime_error("OpenGL backend: failed to load core GL functions");

    const auto* vendor=storage_->gl.GetString(0x1F00); // GL_VENDOR
    const auto* renderer=storage_->gl.GetString(0x1F01); // GL_RENDERER
    const auto* version=storage_->gl.GetString(0x1F02); // GL_VERSION
    std::fprintf(stderr,"[OpenGL] vendor=%s renderer=%s version=%s\n",
        vendor?reinterpret_cast<const char*>(vendor):"?",
        renderer?reinterpret_cast<const char*>(renderer):"?",
        version?reinterpret_cast<const char*>(version):"?");

    if(storage_->gl.DebugMessageCallback && storage_->gl.DebugMessageControl) {
        storage_->gl.Enable(0x9291); // GL_DEBUG_OUTPUT
        storage_->gl.Enable(0x9292); // GL_DEBUG_OUTPUT_SYNCHRONOUS
        storage_->gl.DebugMessageCallback(GlDebugMessageCallback,nullptr);
        unsigned int ids[]={};
        storage_->gl.DebugMessageControl(0,0,0x8268,0,ids,false); // DONT_CARE, NOTIFICATION
    }

    storage_->ready=true;

    // Create a default 1x1 white texture for draws without a texture.
    if(storage_->gl.GenTextures && storage_->gl.BindTexture &&
       storage_->gl.TexImage2D && storage_->gl.TexParameteri) {
        storage_->gl.GenTextures(1,&storage_->whiteTexture.id);
        storage_->gl.BindTexture(0x0DE1,storage_->whiteTexture.id);
        std::uint8_t white[4]={255,255,255,255};
        storage_->gl.TexImage2D(0x0DE1,0,0x1908,1,1,0,0x1908,0x1401,white);
        storage_->gl.TexParameteri(0x0DE1,0x2801,0x2600); // GL_NEAREST
        storage_->gl.TexParameteri(0x0DE1,0x2800,0x2600);
        storage_->gl.TexParameteri(0x0DE1,0x2802,0x2901); // GL_CLAMP_TO_EDGE
        storage_->gl.TexParameteri(0x0DE1,0x2803,0x2901);
        storage_->whiteTexture.width=1;
        storage_->whiteTexture.height=1;
        storage_->whiteTexture.uploaded=true;
    }
}

EcstasyOpenGLDevice::~EcstasyOpenGLDevice()
{
    if(storage_ && storage_->ready && storage_->makeCurrent && storage_->context) {
        storage_->makeCurrent(storage_->nativeWindow,storage_->context);
        DestroyRenderTargets(storage_->gl,*storage_);
        DestroyMsaaFramebuffer(storage_->gl,*storage_);
        std::vector<unsigned int> ids;
        ids.reserve(storage_->textures.size()+1);
        ids.push_back(storage_->whiteTexture.id);
        for(auto& [info,tex]:storage_->textures) { (void)info; ids.push_back(tex.id); }
        if(!ids.empty())storage_->gl.DeleteTextures(static_cast<int>(ids.size()),ids.data());
        if(storage_->screenProgram.id)storage_->gl.DeleteProgram(storage_->screenProgram.id);
        if(storage_->postProcessProgram.id)storage_->gl.DeleteProgram(storage_->postProcessProgram.id);
        if(storage_->vbo)storage_->gl.DeleteBuffers(1,&storage_->vbo);
        if(storage_->vao)storage_->gl.DeleteVertexArrays(1,&storage_->vao);
    }
}

void EcstasyOpenGLDevice::Render(EcstasyFrame& frame)
{
    if(!storage_->ready)
        throw std::runtime_error("OpenGL backend: device not initialised (Render not implemented)");
    (void)frame;

    if(storage_->makeCurrent)
        storage_->makeCurrent(storage_->nativeWindow,storage_->context);

    EnsureScreenProgram(*storage_);

    // Clear the default framebuffer at the start of the frame so drawn
    // content is not overwritten at present time.
    GLProcs& gl=storage_->gl;
    if(storage_->msaaFbo) {
        gl.BindFramebuffer(0x8D40,storage_->msaaFbo); // GL_FRAMEBUFFER
    } else {
        gl.BindFramebuffer(0x8D40,0); // Default framebuffer
    }
    gl.Viewport(0,0,static_cast<int>(storage_->width),static_cast<int>(storage_->height));
    gl.ClearColor(0.392f,0.584f,0.929f,1.0f);
    gl.Clear(0x4000 | 0x100); // GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT
    gl.BindFramebuffer(0x8D40,0); // Back to default for draws

    // Default framebuffer viewport (screen polygons are drawn before any
    // FBO bind, so we must set it explicitly here).
    if(gl.Viewport)
        gl.Viewport(0,0,static_cast<int>(storage_->width),static_cast<int>(storage_->height));

    // Step 1: render textured screen polygons (UI/menu).
    const auto& commands=frame.Commands();
    for(const auto& draw:commands) {
        if(draw.kind!=EcstasyDrawKind::ScreenPolygon &&
           draw.kind!=EcstasyDrawKind::FlailerPolygon &&
           draw.kind!=EcstasyDrawKind::WorldPolygon &&
           draw.kind!=EcstasyDrawKind::RenderTargetPolygon &&
           draw.kind!=EcstasyDrawKind::MirrorOverlayPolygon &&
           draw.kind!=EcstasyDrawKind::ScreenFilterPolygon)
            continue;

        const auto* poly=draw.polygon;
        if(!poly)continue;

        // Build vertex array.
        std::vector<ScreenVertex> verts;
        verts.reserve(poly->vertices.size());
        for(const auto& v:poly->vertices) {
            ScreenVertex sv{};
            sv.px=v.position[0];sv.py=v.position[1];sv.pz=v.position[2];sv.pw=v.position[3];
            sv.tu=v.textureCoordinate[0];sv.tv=v.textureCoordinate[1];sv.tq=v.textureCoordinate[2];
            // FlailerPolyVertex color is uint32_t RGBA.
            std::uint32_t c=v.color;
            sv.cr=static_cast<float>((c>>24)&0xFF)/255.0f;
            sv.cg=static_cast<float>((c>>16)&0xFF)/255.0f;
            sv.cb=static_cast<float>((c>>8)&0xFF)/255.0f;
            sv.ca=static_cast<float>(c&0xFF)/255.0f;
            verts.push_back(sv);
        }

        EnsureVertexBuffer(*storage_,verts.size());
        GLProcs& gl=storage_->gl;
        // Bind the render target for this draw command.
        BindRenderTarget(gl,*storage_,draw.target);
        gl.BindVertexArray(storage_->vao);
        gl.BindBuffer(0x8892,storage_->vbo); // GL_ARRAY_BUFFER
        gl.BufferData(0x8892,verts.size()*sizeof(ScreenVertex),verts.data(),0x88E4); // GL_DYNAMIC_DRAW

        // Raster state.
        gl.Disable(0x0C11); // GL_SCISSOR_TEST (no per-command scissor in step 1)

        // Blend state.
        gl.Enable(0x0BE2); // GL_BLEND
        gl.BlendFunc(0x0302,0x0303); // GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA

        // Depth.
        gl.DepthFunc(0x0203); // GL_LESS
        gl.DepthMask(draw.zWriteEnabled);

        // Provoking vertex for flat varyings.
        gl.ProvokingVertex(0x1C44); // GL_FIRST_VERTEX_CONVENTION

        // Shader.
        gl.UseProgram(storage_->screenProgram.id);

        // Uniforms: modelToClip from the draw command.
        float m[16];
        for(int i=0;i<16;++i)m[i]=draw.localToClip[i];
        gl.UniformMatrix4fv(storage_->screenProgram.locModelToClip,1,false,m);
        // clipMapping: use the first four components of clipToScreen as the
        // vec4 clip mapping, defaulting to identity if unavailable.
        float cm[4]={1.0f,1.0f,0.0f,0.0f};
        for(int i=0;i<4 && i<16;++i)cm[i]=draw.clipToScreen[i];
        gl.Uniform4f(storage_->screenProgram.locClipMapping,cm[0],cm[1],cm[2],cm[3]);
        gl.Uniform4f(storage_->screenProgram.locDrawParams,
            draw.textureQScale,0.0f,0.0f,0.0f);
        gl.Uniform1i(storage_->screenProgram.locImageTexture,0);

        // Texture: use whiteTexture when the draw has no texture.
        if(draw.texture) {
            BindTexture(gl,*storage_,draw.texture);
        } else {
            gl.ActiveTexture(0x84C0); // GL_TEXTURE0
            gl.BindTexture(0x0DE1,storage_->whiteTexture.id);
        }

        // Draw: source quads use triangle fan.
        gl.DrawArrays(0x0007,0,static_cast<int>(verts.size())); // GL_TRIANGLE_FAN
    }

    // Step 1b: render world strips (race geometry).
    for(const auto& draw:commands) {
        if(draw.kind!=EcstasyDrawKind::WorldStrip &&
           draw.kind!=EcstasyDrawKind::SolidStrip &&
           draw.kind!=EcstasyDrawKind::RenderTargetStrip &&
           draw.kind!=EcstasyDrawKind::SolidReflectionStrip &&
           draw.kind!=EcstasyDrawKind::SolidSpecularStrip)
            continue;

        const auto* strip=draw.strip;
        if(!strip || strip->positions.empty())continue;

        // Build expanded vertex array: one entry per triangle vertex.
        std::vector<ScreenVertex> verts;
        const auto& triOrder=strip->nativeTriangleOrder;
        const std::size_t triCount=triOrder.size()/3;
        verts.reserve(triCount*3);

        for(std::size_t t=0;t<triCount;++t) {
            for(int i=0;i<3;++i) {
                const auto vi=triOrder[t*3+i];
                if(vi>=strip->positions.size())continue;
                ScreenVertex sv{};
                const auto& p=strip->positions[vi];
                sv.px=p[0];sv.py=p[1];sv.pz=p[2];sv.pw=1.0f;
                if(vi<strip->textureCoordinates.size()) {
                    const auto& uv=strip->textureCoordinates[vi];
                    sv.tu=uv[0];sv.tv=uv[1];sv.tq=1.0f;
                } else {
                    sv.tu=0.0f;sv.tv=0.0f;sv.tq=1.0f;
                }
                // Color: uint16_t RGB555 -> float RGBA.
                if(vi<strip->colors.size()) {
                    const auto c=strip->colors[vi];
                    const auto r=static_cast<float>((c>>10)&31u)*(255.0f/31.0f);
                    const auto g=static_cast<float>((c>>5)&31u)*(255.0f/31.0f);
                    const auto b=static_cast<float>( c     &31u)*(255.0f/31.0f);
                    sv.cr=r/255.0f;sv.cg=g/255.0f;sv.cb=b/255.0f;sv.ca=1.0f;
                } else {
                    sv.cr=1.0f;sv.cg=1.0f;sv.cb=1.0f;sv.ca=1.0f;
                }
                verts.push_back(sv);
            }
        }

        if(verts.empty())continue;

        EnsureVertexBuffer(*storage_,verts.size());
        GLProcs& gl=storage_->gl;
        // Bind the render target for this draw command.
        BindRenderTarget(gl,*storage_,draw.target);
        gl.BindVertexArray(storage_->vao);
        gl.BindBuffer(0x8892,storage_->vbo); // GL_ARRAY_BUFFER
        gl.BufferData(0x8892,verts.size()*sizeof(ScreenVertex),verts.data(),0x88E4); // GL_DYNAMIC_DRAW

        // Raster state.
        gl.Disable(0x0C11); // GL_SCISSOR_TEST

        // Blend state.
        gl.Enable(0x0BE2); // GL_BLEND
        gl.BlendFunc(0x0302,0x0303); // GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA

        // Depth.
        gl.DepthFunc(0x0203); // GL_LESS
        gl.DepthMask(draw.zWriteEnabled);

        // Provoking vertex for flat varyings.
        gl.ProvokingVertex(0x1C44); // GL_FIRST_VERTEX_CONVENTION

        // Shader.
        gl.UseProgram(storage_->screenProgram.id);

        // Uniforms: modelToClip from the draw command.
        float m[16];
        for(int i=0;i<16;++i)m[i]=draw.localToClip[i];
        gl.UniformMatrix4fv(storage_->screenProgram.locModelToClip,1,false,m);
        float cm[4]={1.0f,1.0f,0.0f,0.0f};
        for(int i=0;i<4 && i<16;++i)cm[i]=draw.clipToScreen[i];
        gl.Uniform4f(storage_->screenProgram.locClipMapping,cm[0],cm[1],cm[2],cm[3]);
        gl.Uniform4f(storage_->screenProgram.locDrawParams,
            draw.textureQScale,0.0f,0.0f,0.0f);
        gl.Uniform1i(storage_->screenProgram.locImageTexture,0);

        // Texture.
        if(draw.texture) {
            BindTexture(gl,*storage_,draw.texture);
        } else {
            gl.ActiveTexture(0x84C0); // GL_TEXTURE0
            gl.BindTexture(0x0DE1,storage_->whiteTexture.id);
        }

        // Draw: triangles from native triangle order.
        gl.DrawArrays(0x0004,0,static_cast<int>(verts.size())); // GL_TRIANGLES
    }

    // Step 1c: render particle groups (exhaust, dust, sparks).
    // Particle quads are already in clip space; use identity modelToClip.
    for(const auto& draw:commands) {
        if(draw.kind!=EcstasyDrawKind::ParticleGroup)continue;

        const auto* group=draw.particleGroup;
        if(!group)continue;

        std::vector<ScreenVertex> verts;
        verts.reserve(group->size()*4);
        for(const auto& pq:*group) {
            for(int c=0;c<4;++c) {
                ScreenVertex sv{};
                sv.px=pq.clipXY[c][0];
                sv.py=pq.clipXY[c][1];
                sv.pz=pq.depth;
                sv.pw=1.0f;
                sv.tu=pq.uv[c][0];
                sv.tv=pq.uv[c][1];
                sv.tq=1.0f;
                std::uint32_t col=pq.color;
                sv.cr=static_cast<float>((col>>24)&0xFF)/255.0f;
                sv.cg=static_cast<float>((col>>16)&0xFF)/255.0f;
                sv.cb=static_cast<float>((col>>8)&0xFF)/255.0f;
                sv.ca=static_cast<float>(col&0xFF)/255.0f;
                verts.push_back(sv);
            }
        }

        if(verts.empty())continue;

        EnsureVertexBuffer(*storage_,verts.size());
        GLProcs& gl=storage_->gl;
        BindRenderTarget(gl,*storage_,draw.target);
        gl.BindVertexArray(storage_->vao);
        gl.BindBuffer(0x8892,storage_->vbo); // GL_ARRAY_BUFFER
        gl.BufferData(0x8892,verts.size()*sizeof(ScreenVertex),verts.data(),0x88E4); // GL_DYNAMIC_DRAW

        gl.Disable(0x0C11); // GL_SCISSOR_TEST
        gl.Enable(0x0BE2); // GL_BLEND
        gl.BlendFunc(0x0302,0x0303); // GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA
        gl.DepthFunc(0x0203); // GL_LESS
        gl.DepthMask(draw.zWriteEnabled);
        gl.ProvokingVertex(0x1C44); // GL_FIRST_VERTEX_CONVENTION

        gl.UseProgram(storage_->screenProgram.id);

        // Identity modelToClip: particle clipXY is already in clip space.
        float m[16]={1,0,0,0, 0,1,0,0, 0,0,1,0, 0,0,0,1};
        gl.UniformMatrix4fv(storage_->screenProgram.locModelToClip,1,false,m);
        float cm[4]={1.0f,1.0f,0.0f,0.0f};
        gl.Uniform4f(storage_->screenProgram.locClipMapping,cm[0],cm[1],cm[2],cm[3]);
        gl.Uniform4f(storage_->screenProgram.locDrawParams,
            draw.textureQScale,0.0f,0.0f,0.0f);
        gl.Uniform1i(storage_->screenProgram.locImageTexture,0);

        if(draw.texture) {
            BindTexture(gl,*storage_,draw.texture);
        } else {
            gl.ActiveTexture(0x84C0); // GL_TEXTURE0
            gl.BindTexture(0x0DE1,storage_->whiteTexture.id);
        }

        // Draw: each quad is a triangle fan of 4 vertices.
        gl.DrawArrays(0x0007,0,static_cast<int>(verts.size())); // GL_TRIANGLE_FAN
    }

    // Step 1d: render post-processing passes (fog, B&W, depth of field, etc.).
    // These render a full-screen triangle sampling from a source texture.
    for(const auto& draw:commands) {
        if(draw.kind!=EcstasyDrawKind::BlackAndWhitePass &&
           draw.kind!=EcstasyDrawKind::DestinationFilterPass &&
           draw.kind!=EcstasyDrawKind::FogPass &&
           draw.kind!=EcstasyDrawKind::FocusMaskPass &&
           draw.kind!=EcstasyDrawKind::DepthOfFieldPass)
            continue;

        EnsurePostProcessProgram(*storage_);
        if(!storage_->postProcessProgram.valid)continue;

        // Full-screen triangle in clip space: (-1,-1) to (3,3).
        std::vector<ScreenVertex> verts;
        verts.reserve(3);
        ScreenVertex v0{};v0.px=-1.0f;v0.py=-1.0f;v0.pz=0.0f;v0.pw=1.0f;
        v0.tu=0.0f;v0.tv=0.0f;v0.tq=1.0f;
        v0.cr=1.0f;v0.cg=1.0f;v0.cb=1.0f;v0.ca=1.0f;
        ScreenVertex v1{};v1.px=3.0f;v1.py=-1.0f;v1.pz=0.0f;v1.pw=1.0f;
        v1.tu=1.0f;v1.tv=0.0f;v1.tq=1.0f;
        v1.cr=1.0f;v1.cg=1.0f;v1.cb=1.0f;v1.ca=1.0f;
        ScreenVertex v2{};v2.px=-1.0f;v2.py=3.0f;v2.pz=0.0f;v2.pw=1.0f;
        v2.tu=0.0f;v2.tv=1.0f;v2.tq=1.0f;
        v2.cr=1.0f;v2.cg=1.0f;v2.cb=1.0f;v2.ca=1.0f;
        verts.push_back(v0);verts.push_back(v1);verts.push_back(v2);

        EnsureVertexBuffer(*storage_,verts.size());
        GLProcs& gl=storage_->gl;
        BindRenderTarget(gl,*storage_,draw.target);
        gl.BindVertexArray(storage_->vao);
        gl.BindBuffer(0x8892,storage_->vbo); // GL_ARRAY_BUFFER
        gl.BufferData(0x8892,verts.size()*sizeof(ScreenVertex),verts.data(),0x88E4); // GL_DYNAMIC_DRAW

        gl.Disable(0x0C11); // GL_SCISSOR_TEST
        gl.Enable(0x0BE2); // GL_BLEND
        gl.BlendFunc(0x0302,0x0303); // GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA
        gl.DepthFunc(0x0203); // GL_LESS
        gl.DepthMask(false); // Post-processing does not write depth
        gl.ProvokingVertex(0x1C44); // GL_FIRST_VERTEX_CONVENTION

        gl.UseProgram(storage_->postProcessProgram.id);

        // clipMapping from the draw command.
        float cm[4]={1.0f,1.0f,0.0f,0.0f};
        for(int i=0;i<4 && i<16;++i)cm[i]=draw.clipToScreen[i];
        gl.Uniform4f(storage_->postProcessProgram.locClipMapping,cm[0],cm[1],cm[2],cm[3]);
        gl.Uniform1i(storage_->postProcessProgram.locImageTexture,0);

        // Texture function selects the effect.
        int tf=0;
        switch(draw.kind) {
            case EcstasyDrawKind::FogPass: tf=5; break;
            case EcstasyDrawKind::FocusMaskPass: tf=6; break;
            case EcstasyDrawKind::DepthOfFieldPass: tf=8; break;
            case EcstasyDrawKind::BlackAndWhitePass: tf=9; break;
            case EcstasyDrawKind::DestinationFilterPass: tf=10; break;
            default: tf=0;
        }
        gl.Uniform1i(storage_->postProcessProgram.locTextureFunction,tf);

        gl.Uniform4f(storage_->postProcessProgram.locDrawParams,
            draw.textureQScale,0.0f,0.0f,0.0f);

        // Sample from sampledTarget if set, otherwise draw.texture, otherwise white.
        if(draw.sampledTarget && draw.sampledTarget->id>=0 &&
           draw.sampledTarget->width>0 && draw.sampledTarget->height>0) {
            auto& rt=GetOrCreateRenderTarget(gl,*storage_,draw.sampledTarget->id,
                static_cast<std::uint32_t>(draw.sampledTarget->width),
                static_cast<std::uint32_t>(draw.sampledTarget->height));
            gl.ActiveTexture(0x84C0); // GL_TEXTURE0
            gl.BindTexture(0x0DE1,rt.colorTexture);
        } else if(draw.texture) {
            BindTexture(gl,*storage_,draw.texture);
        } else {
            gl.ActiveTexture(0x84C0); // GL_TEXTURE0
            gl.BindTexture(0x0DE1,storage_->whiteTexture.id);
        }

        // Draw: full-screen triangle.
        gl.DrawArrays(0x0004,0,3); // GL_TRIANGLES
    }

    // Resolve MSAA to default framebuffer if MSAA is enabled.
    if(storage_->msaaFbo) {
        gl.BindFramebuffer(0x8CA8,storage_->msaaFbo); // GL_READ_FRAMEBUFFER
        gl.BindFramebuffer(0x8CA9,0); // GL_DRAW_FRAMEBUFFER = default
        gl.BlitFramebuffer(0,0,static_cast<int>(storage_->width),static_cast<int>(storage_->height),
            0,0,static_cast<int>(storage_->width),static_cast<int>(storage_->height),
            0x4000,0x2601); // GL_COLOR_BUFFER_BIT, GL_NEAREST
    }
    gl.BindFramebuffer(0x8D40,0); // Default framebuffer for present

    if(storage_->swapBuffers)
        storage_->swapBuffers(storage_->nativeWindow);

    // Mark the frame as submitted so the host can complete and reuse it.
    frame.MarkSubmitted();
    frame.Complete();
}

bool EcstasyOpenGLDevice::CanRenderPrepared() const noexcept
{
    return false;
}

bool EcstasyOpenGLDevice::RenderPrepared()
{
    return false;
}

void EcstasyOpenGLDevice::InvalidatePrepared() noexcept
{
}

void EcstasyOpenGLDevice::CollectCompletedSunDepth()
{
}

void EcstasyOpenGLDevice::Resize(std::uint32_t width,std::uint32_t height)
{
    storage_->width=width;
    storage_->height=height;
    if(storage_->makeCurrent)
        storage_->makeCurrent(storage_->nativeWindow,storage_->context);
    if(storage_->gl.Viewport)
        storage_->gl.Viewport(0,0,static_cast<int>(width),static_cast<int>(height));
    if(storage_->ready && storage_->gl.GenRenderbuffers)
        EnsureMsaaFramebuffer(storage_->gl,*storage_,width,height);
}

void EcstasyOpenGLDevice::ConfigurePresentation(bool vsync)
{
    storage_->vsync=vsync;
    if(storage_->setSwapInterval)
        storage_->setSwapInterval(storage_->nativeWindow,vsync?1:0);
}

void EcstasyOpenGLDevice::SetSharpScaling(bool sharp) noexcept
{
    storage_->sharpScaling=sharp;
}

void EcstasyOpenGLDevice::SetLogicalSize(std::uint32_t width,std::uint32_t height)
{
    storage_->width=width;
    storage_->height=height;
    if(storage_->makeCurrent)
        storage_->makeCurrent(storage_->nativeWindow,storage_->context);
    if(storage_->gl.Viewport)
        storage_->gl.Viewport(0,0,static_cast<int>(width),static_cast<int>(height));
    if(storage_->ready && storage_->gl.GenRenderbuffers)
        EnsureMsaaFramebuffer(storage_->gl,*storage_,width,height);
}

std::uint32_t EcstasyOpenGLDevice::Width() const noexcept
{
    return storage_->width;
}

std::uint32_t EcstasyOpenGLDevice::Height() const noexcept
{
    return storage_->height;
}

const EcstasyFrameStatistics* EcstasyOpenGLDevice::LastFrameStatistics() const noexcept
{
    return nullptr;
}

EcstasyColorReadback EcstasyOpenGLDevice::ReadColorTarget(std::int32_t target)
{
    (void)target;
    return EcstasyColorReadback{};
}

} // namespace hp2

#endif // HP2_ENABLE_OPENGL
