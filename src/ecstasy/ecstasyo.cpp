// OpenGL 3.3 core backend for Ecstasy.
//
// Geometry is preprocessed on the CPU by the shared native transform
// (ecstasynative.cpp), exactly as the Vulkan backend does, so every vertex
// arrives here in Vulkan clip conventions: y down, z in [0,1], viewport and
// scissor with a top-left origin. All offscreen rendering keeps those
// conventions untouched (an FBO row 0 is the "top" row in both APIs); the
// only flip happens when the finished scene is blitted to the window.
// The vertex shader remaps z to GL's [-w,w] clip range.
//
// The host owns the window and context. GL entry points are loaded through
// the getProcAddress callback; there is no libGL link and no loader library.

#include "indep/inc/Ecstasy.hpp"
#include "indep/inc/NativeRenderSettings.hpp"
#include "indep/inc/Texture.hpp"
#include "indep/inc/FlailerChunks.hpp"

#ifdef HP2_ENABLE_OPENGL

#include "ecstasogl_shaders.hpp"
#include "ecstasynative.hpp"
#include <GL/glcorearb.h>
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <stdexcept>
#include <type_traits>
#include <unordered_map>
#include <vector>

namespace hp2 {

namespace {

// Tokens that are not part of the GL 3.3 core header.
constexpr unsigned int kTextureMaxAnisotropy=0x84FE;
constexpr unsigned int kMaxTextureMaxAnisotropy=0x84FF;
constexpr unsigned int kDebugOutput=0x92E0;
constexpr unsigned int kDebugOutputSynchronous=0x8242;
constexpr unsigned int kDebugSeverityHigh=0x9146;
constexpr unsigned int kDebugSeverityMedium=0x9147;

struct GLProcs {
    void (*ClearColor)(float,float,float,float){};
    void (*ClearDepth)(double){};
    void (*Clear)(unsigned int){};
    void (*Viewport)(int,int,int,int){};
    void (*DrawBuffer)(unsigned int){};
    void (*ReadBuffer)(unsigned int){};
    void (*Enable)(unsigned int){};
    void (*Disable)(unsigned int){};
    void (*BlendFuncSeparate)(unsigned int,unsigned int,unsigned int,unsigned int){};
    void (*BlendEquationSeparate)(unsigned int,unsigned int){};
    void (*BlendColor)(float,float,float,float){};
    void (*Scissor)(int,int,int,int){};
    void (*DepthFunc)(unsigned int){};
    void (*DepthMask)(unsigned char){};
    void (*ColorMask)(unsigned char,unsigned char,unsigned char,unsigned char){};
    void (*ActiveTexture)(unsigned int){};
    void (*BindTexture)(unsigned int,unsigned int){};
    void (*TexParameteri)(unsigned int,unsigned int,int){};
    void (*TexImage2D)(unsigned int,int,int,int,int,int,unsigned int,unsigned int,const void*){};
    void (*DeleteTextures)(int,const unsigned int*){};
    void (*GenTextures)(int,unsigned int*){};
    void (*PixelStorei)(unsigned int,int){};
    void (*GenSamplers)(int,unsigned int*){};
    void (*DeleteSamplers)(int,const unsigned int*){};
    void (*BindSampler)(unsigned int,unsigned int){};
    void (*SamplerParameteri)(unsigned int,unsigned int,int){};
    void (*SamplerParameterf)(unsigned int,unsigned int,float){};
    unsigned int (*CreateProgram)(){};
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
    void (*GenVertexArrays)(int,unsigned int*){};
    void (*DeleteVertexArrays)(int,const unsigned int*){};
    void (*BindVertexArray)(unsigned int){};
    void (*GenBuffers)(int,unsigned int*){};
    void (*DeleteBuffers)(int,const unsigned int*){};
    void (*BindBuffer)(unsigned int,unsigned int){};
    void (*BufferData)(unsigned int,long long,const void*,unsigned int){};
    void (*VertexAttribPointer)(unsigned int,int,unsigned int,unsigned char,int,const void*){};
    void (*EnableVertexAttribArray)(unsigned int){};
    void (*DrawElements)(unsigned int,int,unsigned int,const void*){};
    void (*DrawArrays)(unsigned int,int,int){};
    void (*Finish)(){};
    void (*DepthRange)(double,double){};
    void (*GenQueries)(int,unsigned int*){};
    void (*DeleteQueries)(int,const unsigned int*){};
    void (*BeginQuery)(unsigned int,unsigned int){};
    void (*EndQuery)(unsigned int){};
    void (*GetQueryObjectiv)(unsigned int,unsigned int,int*){};
    void (*GetQueryObjectui64v)(unsigned int,unsigned int,unsigned long long*){};
    unsigned int (*GetError)(){};
    void (*GetIntegerv)(unsigned int,int*){};
    const unsigned char* (*GetString)(unsigned int){};
    const unsigned char* (*GetStringi)(unsigned int,unsigned int){};
    void (*ReadPixels)(int,int,int,int,unsigned int,unsigned int,void*){};
    void (*DebugMessageCallback)(void(*)(unsigned int,unsigned int,unsigned int,
        unsigned int,int,const char*,const void*),const void*){};
    void (*BindFramebuffer)(unsigned int,unsigned int){};
    void (*DeleteFramebuffers)(int,const unsigned int*){};
    void (*GenFramebuffers)(int,unsigned int*){};
    void (*FramebufferTexture2D)(unsigned int,unsigned int,unsigned int,unsigned int,int){};
    unsigned int (*CheckFramebufferStatus)(unsigned int){};
    void (*BlitFramebuffer)(int,int,int,int,int,int,int,int,unsigned int,unsigned int){};
    void (*GenRenderbuffers)(int,unsigned int*){};
    void (*DeleteRenderbuffers)(int,const unsigned int*){};
    void (*BindRenderbuffer)(unsigned int,unsigned int){};
    void (*RenderbufferStorage)(unsigned int,unsigned int,int,int){};
    void (*RenderbufferStorageMultisample)(unsigned int,int,unsigned int,int,int){};
    void (*FramebufferRenderbuffer)(unsigned int,unsigned int,unsigned int,unsigned int){};

    bool load(void* (*getProcAddress)(const char*))
    {
        if(!getProcAddress)return false;
        bool complete=true;
        auto bind=[&](auto& function,const char* name,bool required=true) {
            function=reinterpret_cast<std::remove_reference_t<decltype(function)>>(getProcAddress(name));
            if(!function && required) {
                std::fprintf(stderr,"[OpenGL] missing required function %s\n",name);
                complete=false;
            }
        };
        bind(ClearColor,"glClearColor");bind(ClearDepth,"glClearDepth");bind(Clear,"glClear");
        bind(Viewport,"glViewport");bind(Enable,"glEnable");bind(Disable,"glDisable");
        bind(DrawBuffer,"glDrawBuffer");bind(ReadBuffer,"glReadBuffer");
        bind(BlendFuncSeparate,"glBlendFuncSeparate");bind(BlendEquationSeparate,"glBlendEquationSeparate");
        bind(BlendColor,"glBlendColor");bind(Scissor,"glScissor");bind(DepthFunc,"glDepthFunc");
        bind(DepthMask,"glDepthMask");bind(ColorMask,"glColorMask");bind(ActiveTexture,"glActiveTexture");
        bind(BindTexture,"glBindTexture");bind(TexParameteri,"glTexParameteri");bind(TexImage2D,"glTexImage2D");
        bind(DeleteTextures,"glDeleteTextures");bind(GenTextures,"glGenTextures");bind(PixelStorei,"glPixelStorei");
        bind(GenSamplers,"glGenSamplers");bind(DeleteSamplers,"glDeleteSamplers");bind(BindSampler,"glBindSampler");
        bind(SamplerParameteri,"glSamplerParameteri");bind(SamplerParameterf,"glSamplerParameterf");
        bind(CreateProgram,"glCreateProgram");bind(DeleteProgram,"glDeleteProgram");
        bind(CreateShader,"glCreateShader");bind(DeleteShader,"glDeleteShader");bind(ShaderSource,"glShaderSource");
        bind(CompileShader,"glCompileShader");bind(AttachShader,"glAttachShader");bind(LinkProgram,"glLinkProgram");
        bind(UseProgram,"glUseProgram");bind(GetShaderiv,"glGetShaderiv");bind(GetShaderInfoLog,"glGetShaderInfoLog");
        bind(GetProgramiv,"glGetProgramiv");bind(GetProgramInfoLog,"glGetProgramInfoLog");
        bind(GetUniformLocation,"glGetUniformLocation");bind(Uniform1i,"glUniform1i");bind(Uniform1f,"glUniform1f");
        bind(Uniform4f,"glUniform4f");
        bind(GenVertexArrays,"glGenVertexArrays");bind(DeleteVertexArrays,"glDeleteVertexArrays");
        bind(BindVertexArray,"glBindVertexArray");bind(GenBuffers,"glGenBuffers");bind(DeleteBuffers,"glDeleteBuffers");
        bind(BindBuffer,"glBindBuffer");bind(BufferData,"glBufferData");
        bind(VertexAttribPointer,"glVertexAttribPointer");bind(EnableVertexAttribArray,"glEnableVertexAttribArray");
        bind(DrawElements,"glDrawElements");bind(DrawArrays,"glDrawArrays");bind(Finish,"glFinish");bind(DepthRange,"glDepthRange");
        bind(GenQueries,"glGenQueries");bind(DeleteQueries,"glDeleteQueries");bind(BeginQuery,"glBeginQuery");
        bind(EndQuery,"glEndQuery");bind(GetQueryObjectiv,"glGetQueryObjectiv");
        bind(GetQueryObjectui64v,"glGetQueryObjectui64v");bind(GetError,"glGetError");
        bind(GetIntegerv,"glGetIntegerv");bind(GetString,"glGetString");bind(GetStringi,"glGetStringi");
        bind(ReadPixels,"glReadPixels");
        bind(BindFramebuffer,"glBindFramebuffer");bind(DeleteFramebuffers,"glDeleteFramebuffers");
        bind(GenFramebuffers,"glGenFramebuffers");bind(FramebufferTexture2D,"glFramebufferTexture2D");
        bind(CheckFramebufferStatus,"glCheckFramebufferStatus");bind(BlitFramebuffer,"glBlitFramebuffer");
        bind(GenRenderbuffers,"glGenRenderbuffers");bind(DeleteRenderbuffers,"glDeleteRenderbuffers");
        bind(BindRenderbuffer,"glBindRenderbuffer");bind(RenderbufferStorage,"glRenderbufferStorage");
        bind(RenderbufferStorageMultisample,"glRenderbufferStorageMultisample");
        bind(FramebufferRenderbuffer,"glFramebufferRenderbuffer");
        bind(DebugMessageCallback,"glDebugMessageCallback",false); // KHR_debug, optional
        return complete;
    }
};

void GlDebugMessage(unsigned int,unsigned int,unsigned int id,unsigned int severity,
    int,const char* message,const void*)
{
    if(severity!=kDebugSeverityHigh && severity!=kDebugSeverityMedium)return;
    std::fprintf(stderr,"[OpenGL] debug id=%u: %s\n",id,message?message:"");
}

// Everything a GL texture needs to sample like the Vulkan descriptor does.
struct GlTexture {
    unsigned int id{};
    unsigned int samplers[3]{}; // authored/min, magnification, UI-linear
    std::uint64_t signature{};
    std::uint64_t validatedFrame{~0ull};
    std::uint64_t lastUsedFrame{};
    bool valid{};
    bool failed{};
};

struct GlTextureKey {
    const TextureInfo* source{};
    bool repeatedPadding{true};
    bool operator==(const GlTextureKey& other) const noexcept
    {return source==other.source && repeatedPadding==other.repeatedPadding;}
};
struct GlTextureKeyHash {
    std::size_t operator()(const GlTextureKey& key) const noexcept
    {return std::hash<const TextureInfo*>{}(key.source)^(key.repeatedPadding ? 0x9e3779b9u:0u);}
};

// An offscreen colour/depth pair. Id 0 (the scene) additionally owns the
// multisampled attachments and the resolved copy.
struct GlColorTarget {
    unsigned int fbo{};
    unsigned int colorTexture{};
    unsigned int depthRenderbuffer{};
    std::uint32_t width{},height{};
    bool complete{};
    bool initialized{}; // color contents are defined (first-use black clear)
};

struct GlScene {
    unsigned int fbo{};          // draw target (multisampled when samples>0)
    unsigned int colorRenderbuffer{};
    unsigned int depthRenderbuffer{};
    unsigned int depthCopyTexture{}; // scene depth copied for fog/focus lookup
    unsigned int depthCopyFbo{};
    GlColorTarget resolved;      // single-sample copy used for present/readback
    GlColorTarget previous;      // last frame, sampled by feedback effects
    GlColorTarget feedback;      // current-frame copy for B&W/destination filter
    GlColorTarget focusBlur;     // half-resolution accumulated depth-of-field taps
    int samples{};
    std::uint32_t width{},height{};
    bool complete{};
};

struct GlProgram {
    unsigned int id{};
    int image{-1},magnified{-1},ui{-1},depthTexture{-1},palette{-1};
    int textureFunction{-1},alphaTest{-1},minification{-1},texturing{-1},clampTopLeft{-1};
    int lodScale{-1},lodK{-1},qScale{-1},filterScale{-1},glyphBounds{-1};
    int showcaseBlend{-1},linearColor{-1};
    bool valid{};
};

struct GlBlendState {
    bool enable{};
    unsigned int source{},destination{},equation{};
};

} // namespace

struct EcstasyOpenGLDevice::Storage {
    std::uint32_t width{},height{};
    std::uint32_t logicalWidth{644},logicalHeight{480};
    bool vsync{};
    EcstasyTextureFilter textureFilter{EcstasyTextureFilter::Authored};
    EcstasyAntialiasing antialiasing{EcstasyAntialiasing::Off};
    bool sharpScaling{};
    std::uint32_t anisotropy{1};
    float maxAnisotropy{1.0f};
    void* nativeWindow{};
    void* context{};
    void (*makeCurrent)(void* window,void* context){};
    void (*swapBuffers)(void* window){};
    void (*setSwapInterval)(void* window,int interval){};
    void* (*getProcAddress)(const char* name){};
    void (*destroyContext)(void* context){};
    GLProcs gl{};
    bool ready{};
    bool debug{};
    unsigned skipPasses{}; // HP2_GL_SKIP bitmask, bisecting aid
    unsigned int errorsLogged{};
    std::uint64_t frameNumber{};
    bool previousNeeded{};

    GlProgram program{};
    unsigned int linearSampler{};   // render-target sampling
    GlTexture white{};
    unsigned int paletteTexture{};  // 256x1 RGBA32F fog/focus palette

    std::unordered_map<GlTextureKey,GlTexture,GlTextureKeyHash> textures{};
    std::unordered_map<int,GlColorTarget> targets{};
    GlScene scene{};

    unsigned int vao{},vbo{},ibo{};
    std::size_t vboCapacity{},iboCapacity{};

    // Prepared-frame support: retain the last rendered native draws so the
    // host can ask for a repeated presentation without re-gathering the
    // source frame. Vulkan replays its recorded command buffer; OpenGL is
    // immediate-mode, so we keep a shallow copy of the per-draw state.
    struct GlPreparedDraw {
        EcstasyNativeDraw native;
        unsigned int texture{};      // GL texture id (0 = none/white)
        unsigned int targetFbo{};    // 0 = scene FBO
        std::uint32_t targetWidth{}, targetHeight{};
        bool blendEnable{};
        unsigned int blendSource{}, blendDestination{}, blendEquation{};
        float blendConstant{};
        bool depth{}, depthWrite{};
        int alphaTest{};
        int textureFunction{};
        float minification{};
        float lodScale{}, lodK{};
        float qScale{};
        bool lineTopology{};
        bool showcaseBlend{};
    };
    std::vector<GlPreparedDraw> preparedDraws{};
    bool preparedValid{}; // true when preparedDraws holds a complete scene
    bool preparedHasPostProcess{}; // true if any post-process pass was in the frame

    EcstasyVulkanFrameStatistics statistics{};
    // GL_TIME_ELAPSED queries, double buffered so reading never stalls.
    unsigned int timerQueries[2]{};
    std::uint64_t timerFrames[2]{};
    bool timerPending[2]{};
    bool warnedUnsupported[17]{};
};

namespace {

using Storage=EcstasyOpenGLDevice::Storage;

// ---------------------------------------------------------------------------
// Diagnostics
// ---------------------------------------------------------------------------

void CheckError(Storage& s,const char* where)
{
    if(!s.debug)return;
    for(unsigned int error=s.gl.GetError();error;error=s.gl.GetError()) {
        if(s.errorsLogged++<64)std::fprintf(stderr,"[OpenGL] error 0x%04x after %s\n",error,where);
    }
}

// ---------------------------------------------------------------------------
// Shaders
// ---------------------------------------------------------------------------

unsigned int CompileStage(GLProcs& gl,unsigned int type,const char* source)
{
    const auto shader=gl.CreateShader(type);
    gl.ShaderSource(shader,1,&source,nullptr);
    gl.CompileShader(shader);
    int ok=0;gl.GetShaderiv(shader,GL_COMPILE_STATUS,&ok);
    if(!ok) {
        char log[2048]{};int length=0;
        gl.GetShaderInfoLog(shader,sizeof(log)-1,&length,log);
        std::fprintf(stderr,"[OpenGL] shader compile error: %.*s\n",length,log);
        gl.DeleteShader(shader);
        return 0;
    }
    return shader;
}

void EnsureProgram(Storage& s)
{
    if(s.program.valid)return;
    GLProcs& gl=s.gl;
    const auto vertex=CompileStage(gl,GL_VERTEX_SHADER,opengl::glVertexShader);
    const auto fragment=CompileStage(gl,GL_FRAGMENT_SHADER,opengl::glFragmentShader);
    if(!vertex || !fragment) {
        if(vertex)gl.DeleteShader(vertex);
        if(fragment)gl.DeleteShader(fragment);
        throw std::runtime_error("OpenGL backend: shader compilation failed");
    }
    const auto id=gl.CreateProgram();
    gl.AttachShader(id,vertex);gl.AttachShader(id,fragment);
    gl.LinkProgram(id);
    gl.DeleteShader(vertex);gl.DeleteShader(fragment);
    int ok=0;gl.GetProgramiv(id,GL_LINK_STATUS,&ok);
    if(!ok) {
        char log[2048]{};int length=0;
        gl.GetProgramInfoLog(id,sizeof(log)-1,&length,log);
        std::fprintf(stderr,"[OpenGL] program link error: %.*s\n",length,log);
        gl.DeleteProgram(id);
        throw std::runtime_error("OpenGL backend: shader link failed");
    }
    auto& p=s.program;
    p.id=id;
    p.image=gl.GetUniformLocation(id,"u_image");p.magnified=gl.GetUniformLocation(id,"u_magnified");
    p.ui=gl.GetUniformLocation(id,"u_ui");
    p.depthTexture=gl.GetUniformLocation(id,"u_depthTexture");
    p.palette=gl.GetUniformLocation(id,"u_palette");
    p.textureFunction=gl.GetUniformLocation(id,"u_textureFunction");
    p.alphaTest=gl.GetUniformLocation(id,"u_alphaTest");
    p.minification=gl.GetUniformLocation(id,"u_minification");
    p.texturing=gl.GetUniformLocation(id,"u_texturing");
    p.clampTopLeft=gl.GetUniformLocation(id,"u_clampTopLeft");
    p.lodScale=gl.GetUniformLocation(id,"u_lodScale");p.lodK=gl.GetUniformLocation(id,"u_lodK");
    p.qScale=gl.GetUniformLocation(id,"u_qScale");
    p.filterScale=gl.GetUniformLocation(id,"u_filterScale");
    p.glyphBounds=gl.GetUniformLocation(id,"u_glyphBounds");
    p.showcaseBlend=gl.GetUniformLocation(id,"u_showcaseBlend");
    p.linearColor=gl.GetUniformLocation(id,"u_linearColor");
    p.valid=true;
    gl.UseProgram(id);
    gl.Uniform1i(p.image,0);gl.Uniform1i(p.magnified,1);gl.Uniform1i(p.ui,2);
    gl.Uniform1i(p.depthTexture,3);gl.Uniform1i(p.palette,4);
}

// ---------------------------------------------------------------------------
// Samplers and textures
// ---------------------------------------------------------------------------

unsigned int MakeSampler(Storage& s,bool linearTexel,int mipmap /*-1 none,0 nearest,1 linear*/,
    bool repeatS,bool repeatT,float maxLod,float anisotropy)
{
    GLProcs& gl=s.gl;
    unsigned int sampler{};
    gl.GenSamplers(1,&sampler);
    unsigned int minFilter=linearTexel ? GL_LINEAR:GL_NEAREST;
    if(mipmap==0)minFilter=linearTexel ? GL_LINEAR_MIPMAP_NEAREST:GL_NEAREST_MIPMAP_NEAREST;
    else if(mipmap==1)minFilter=linearTexel ? GL_LINEAR_MIPMAP_LINEAR:GL_NEAREST_MIPMAP_LINEAR;
    gl.SamplerParameteri(sampler,GL_TEXTURE_MIN_FILTER,static_cast<int>(minFilter));
    gl.SamplerParameteri(sampler,GL_TEXTURE_MAG_FILTER,linearTexel ? GL_LINEAR:GL_NEAREST);
    gl.SamplerParameteri(sampler,GL_TEXTURE_WRAP_S,repeatS ? GL_REPEAT:GL_CLAMP_TO_EDGE);
    gl.SamplerParameteri(sampler,GL_TEXTURE_WRAP_T,repeatT ? GL_REPEAT:GL_CLAMP_TO_EDGE);
    gl.SamplerParameterf(sampler,GL_TEXTURE_MIN_LOD,0.0f);
    gl.SamplerParameterf(sampler,GL_TEXTURE_MAX_LOD,maxLod);
    if(anisotropy>1.0f)gl.SamplerParameterf(sampler,kTextureMaxAnisotropy,anisotropy);
    return sampler;
}

std::uint64_t HashBytes(const std::uint8_t* data,std::size_t size,std::uint64_t seed)
{
    std::uint64_t hash=seed^0xcbf29ce484222325ull;
    std::size_t i=0;
    for(;i+8<=size;i+=8) {
        std::uint64_t word;std::memcpy(&word,data+i,8);
        hash=(hash^word)*0x100000001b3ull;hash^=hash>>29;
    }
    for(;i<size;++i)hash=(hash^data[i])*0x100000001b3ull;
    return hash;
}

// Identity of the bytes a texture decodes from. Published read-only storage
// cannot change behind our back, so its identity is enough; anything else
// (movie planes, animated palettes) is hashed.
std::uint64_t ViewSignature(const TextureByteView& view,std::uint64_t seed)
{
    if(!view.Data())return seed;
    if(!view.borrowed && view.owner && view.owner->PublishedReadOnly()) {
        const auto owner=reinterpret_cast<std::uintptr_t>(view.owner.get());
        return HashBytes(reinterpret_cast<const std::uint8_t*>(&owner),sizeof(owner),seed^view.offset^(view.size<<1));
    }
    return HashBytes(view.Data(),view.size,seed);
}

std::uint64_t TextureSignature(const TextureInfo& texture)
{
    const auto* descriptor=texture.descriptor;
    std::uint64_t signature=0x9e3779b97f4a7c15ull;
    if(descriptor && descriptor->authoredRecord && descriptor->authoredRecordSize>=164)
        signature=HashBytes(descriptor->authoredRecord,164,signature);
    signature=ViewSignature(texture.pixels,signature);
    signature=ViewSignature(texture.palette,signature^static_cast<std::uint64_t>(texture.paletteBytes));
    return signature^(texture.palette.nativeLinearPalette ? 1ull:0ull);
}

std::uint32_t ReadWireU32(const std::uint8_t* p)
{
    return static_cast<std::uint32_t>(p[0])|(static_cast<std::uint32_t>(p[1])<<8)|
        (static_cast<std::uint32_t>(p[2])<<16)|(static_cast<std::uint32_t>(p[3])<<24);
}

std::uint16_t ReadWireU16(const std::uint8_t* p)
{
    return static_cast<std::uint16_t>(p[0]|(p[1]<<8));
}

void DestroyTexture(Storage& s,GlTexture& texture)
{
    if(texture.valid && texture.id)s.gl.DeleteTextures(1,&texture.id);
    for(auto& sampler:texture.samplers)
        if(texture.valid && sampler)s.gl.DeleteSamplers(1,&sampler);
    texture=GlTexture{};
}

// Uploads the complete authored mip chain and builds the same three samplers
// the Vulkan backend creates (min/authored, magnification, PC UI).
bool UploadTexture(Storage& s,const TextureInfo& info,bool repeatedPadding,GlTexture& out)
{
    GLProcs& gl=s.gl;
    const auto* descriptor=info.descriptor;
    if(!descriptor || !descriptor->authoredRecord || descriptor->authoredRecordSize<164)return false;
    const auto* wire=descriptor->authoredRecord;
    const auto levels=static_cast<std::uint32_t>(wire[0x6e])+1u;
    if(levels>7 || wire[0x6f]>1 || wire[0x70]>5 || wire[0x71]>3)return false;
    const auto baseBytes=static_cast<std::size_t>(ReadWireU32(wire+0x44));
    if(!baseBytes)return false;

    std::vector<std::vector<std::uint8_t>> mips;
    std::vector<std::pair<std::uint32_t,std::uint32_t>> extents;
    try {
        std::size_t offset=0;
        for(std::uint32_t level=0;level<levels;++level) {
            const auto bytes=baseBytes>>(2u*level);
            std::uint32_t width{},height{};
            mips.push_back(DecodeTextureMipRgba(info,level,offset,bytes,width,height,repeatedPadding));
            extents.emplace_back(width,height);
            offset+=bytes;
        }
    } catch(const std::exception& error) {
        std::fprintf(stderr,"[OpenGL] texture decode failed: %s\n",error.what());
        return false;
    }

    DestroyTexture(s,out);
    gl.GenTextures(1,&out.id);
    gl.ActiveTexture(GL_TEXTURE0);
    gl.BindTexture(GL_TEXTURE_2D,out.id);
    gl.PixelStorei(GL_UNPACK_ALIGNMENT,1);
    for(std::uint32_t level=0;level<levels;++level) {
        gl.TexImage2D(GL_TEXTURE_2D,static_cast<int>(level),GL_RGBA8,static_cast<int>(extents[level].first),
            static_cast<int>(extents[level].second),0,GL_RGBA,GL_UNSIGNED_BYTE,mips[level].data());
    }
    gl.TexParameteri(GL_TEXTURE_2D,GL_TEXTURE_BASE_LEVEL,0);
    gl.TexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MAX_LEVEL,static_cast<int>(levels-1));

    const bool repeatS=(wire[0x4c]&1u)!=0,repeatT=(wire[0x4c]&2u)!=0;
    const auto minification=wire[0x70];
    bool linear=minification==1 || minification>=4;
    int mipmap=minification==3 || minification==5 ? 1:0;
    float anisotropy=1.0f;
    if(s.textureFilter!=EcstasyTextureFilter::Authored) {
        linear=true;
        mipmap=s.textureFilter==EcstasyTextureFilter::Bilinear ? 0:1;
        if(s.textureFilter==EcstasyTextureFilter::Anisotropic)
            anisotropy=std::min(static_cast<float>(s.anisotropy),s.maxAnisotropy);
    }
    const auto maxLod=static_cast<float>(levels-1);
    out.samplers[0]=MakeSampler(s,linear,mipmap,repeatS,repeatT,maxLod,anisotropy);
    out.samplers[1]=MakeSampler(s,wire[0x6f]!=0,-1,repeatS,repeatT,0.0f,1.0f);
    out.samplers[2]=MakeSampler(s,true,-1,repeatS,repeatT,0.0f,1.0f);
    out.signature=TextureSignature(info);
    out.valid=true;
    return true;
}

// Vulkan's NativeTextureKey: a forced region clamp only keeps the original
// padded image for textures that repeat while being smaller than their
// power-of-two storage; everything else uses the repaired extension.
bool RepeatsNonPowerOfTwo(const TextureInfo& info)
{
    const auto* wire=info.descriptor ? info.descriptor->authoredRecord:nullptr;
    if(!wire)return false;
    const auto u16=[&](std::size_t offset) {
        return static_cast<unsigned>(wire[offset])|(static_cast<unsigned>(wire[offset+1])<<8);
    };
    return ((wire[0x4c]&1u) && u16(0x24)<(1u<<wire[0x48])) ||
        ((wire[0x4c]&2u) && u16(0x26)<(1u<<wire[0x49]));
}

GlTexture& ResolveTexture(Storage& s,const TextureInfo& info,bool repeatedPadding)
{
    auto& entry=s.textures[GlTextureKey{&info,repeatedPadding}];
    entry.lastUsedFrame=s.frameNumber;
    if(entry.validatedFrame==s.frameNumber)return entry;
    entry.validatedFrame=s.frameNumber;
    const auto signature=TextureSignature(info);
    if(entry.signature==signature && (entry.valid || entry.failed))return entry;
    if(!UploadTexture(s,info,repeatedPadding,entry)) {
        // Keep sampling something sane instead of dropping the draw; do not
        // retry until the source bytes change.
        DestroyTexture(s,entry);
        entry.id=s.white.id;
        for(auto& sampler:entry.samplers)sampler=s.linearSampler;
        entry.signature=signature;entry.failed=true;
        entry.validatedFrame=s.frameNumber;entry.lastUsedFrame=s.frameNumber;
    }
    return entry;
}

void SweepTextures(Storage& s)
{
    for(auto it=s.textures.begin();it!=s.textures.end();) {
        if(s.frameNumber-it->second.lastUsedFrame>900) {
            if(it->second.valid)DestroyTexture(s,it->second);
            it=s.textures.erase(it);
        } else ++it;
    }
}

// ---------------------------------------------------------------------------
// Render targets
// ---------------------------------------------------------------------------

void DestroyColorTarget(GLProcs& gl,GlColorTarget& target)
{
    if(target.fbo)gl.DeleteFramebuffers(1,&target.fbo);
    if(target.colorTexture)gl.DeleteTextures(1,&target.colorTexture);
    if(target.depthRenderbuffer)gl.DeleteRenderbuffers(1,&target.depthRenderbuffer);
    target=GlColorTarget{};
}

void CreateColorTarget(Storage& s,GlColorTarget& target,std::uint32_t width,std::uint32_t height,bool withDepth)
{
    GLProcs& gl=s.gl;
    DestroyColorTarget(gl,target);
    target.width=width;target.height=height;
    gl.GenTextures(1,&target.colorTexture);
    gl.BindTexture(GL_TEXTURE_2D,target.colorTexture);
    gl.TexImage2D(GL_TEXTURE_2D,0,GL_RGBA8,static_cast<int>(width),static_cast<int>(height),0,
        GL_RGBA,GL_UNSIGNED_BYTE,nullptr);
    gl.TexParameteri(GL_TEXTURE_2D,GL_TEXTURE_BASE_LEVEL,0);
    gl.TexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MAX_LEVEL,0);
    gl.TexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MIN_FILTER,GL_LINEAR);
    gl.TexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MAG_FILTER,GL_LINEAR);
    // Render-target samplers clamp in Vulkan; wrap would fold the DOF tap
    // jitter and any edge overlap of a sampled region onto the wrong texel.
    gl.TexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_S,GL_CLAMP_TO_EDGE);
    gl.TexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_T,GL_CLAMP_TO_EDGE);
    gl.GenFramebuffers(1,&target.fbo);
    gl.BindFramebuffer(GL_FRAMEBUFFER,target.fbo);
    gl.FramebufferTexture2D(GL_FRAMEBUFFER,GL_COLOR_ATTACHMENT0,GL_TEXTURE_2D,target.colorTexture,0);
    if(withDepth) {
        gl.GenRenderbuffers(1,&target.depthRenderbuffer);
        gl.BindRenderbuffer(GL_RENDERBUFFER,target.depthRenderbuffer);
        gl.RenderbufferStorage(GL_RENDERBUFFER,GL_DEPTH_COMPONENT32F,static_cast<int>(width),static_cast<int>(height));
        gl.FramebufferRenderbuffer(GL_FRAMEBUFFER,GL_DEPTH_ATTACHMENT,GL_RENDERBUFFER,target.depthRenderbuffer);
    }
    target.complete=gl.CheckFramebufferStatus(GL_FRAMEBUFFER)==GL_FRAMEBUFFER_COMPLETE;
    if(!target.complete)std::fprintf(stderr,"[OpenGL] incomplete %ux%u framebuffer\n",width,height);
    gl.BindFramebuffer(GL_FRAMEBUFFER,0);
    gl.BindRenderbuffer(GL_RENDERBUFFER,0);
    gl.BindTexture(GL_TEXTURE_2D,0);
}

GlColorTarget& OffscreenTarget(Storage& s,int id,std::uint32_t width,std::uint32_t height)
{
    auto& target=s.targets[id];
    // The rear-view mirror target (id 7) is scaled up like Vulkan's mirror
    // presentation so the full PAL canvas fits without clipping edge texels.
    if(id==7) {
        int maxTexSize=0;s.gl.GetIntegerv(GL_MAX_TEXTURE_SIZE,&maxTexSize);
        const double sourceWidth=512.0,sourceHeight=448.0;
        const double scale=std::max(1.0,std::min(
            std::max(static_cast<double>(s.width)/sourceWidth,
                     static_cast<double>(s.height)/sourceHeight),
            static_cast<double>(maxTexSize)/256.0));
        width=static_cast<std::uint32_t>(std::min<double>(maxTexSize,std::ceil(256.0*scale)));
        height=static_cast<std::uint32_t>(std::min<double>(maxTexSize,std::ceil(64.0*scale)));
    }
    if(!target.fbo || target.width!=width || target.height!=height)CreateColorTarget(s,target,width,height,true);
    return target;
}

void DestroyScene(Storage& s)
{
    GLProcs& gl=s.gl;
    auto& scene=s.scene;
    if(scene.fbo)gl.DeleteFramebuffers(1,&scene.fbo);
    if(scene.colorRenderbuffer)gl.DeleteRenderbuffers(1,&scene.colorRenderbuffer);
    if(scene.depthRenderbuffer)gl.DeleteRenderbuffers(1,&scene.depthRenderbuffer);
    if(scene.depthCopyFbo)gl.DeleteFramebuffers(1,&scene.depthCopyFbo);
    if(scene.depthCopyTexture)gl.DeleteTextures(1,&scene.depthCopyTexture);
    DestroyColorTarget(gl,scene.feedback);
    DestroyColorTarget(gl,scene.focusBlur);
    DestroyColorTarget(gl,scene.resolved);
    DestroyColorTarget(gl,scene.previous);
    scene=GlScene{};
}

int MsaaSamples(const Storage& s,int maximum)
{
    int requested=0;
    switch(s.antialiasing) {
        case EcstasyAntialiasing::Msaa2:requested=2;break;
        case EcstasyAntialiasing::Msaa4:requested=4;break;
        case EcstasyAntialiasing::Msaa8:requested=8;break;
        default:break;
    }
    return std::min(requested,maximum);
}

// The scene is the Vulkan-oriented image every target-0 draw lands in. With
// MSAA it renders into multisampled renderbuffers and resolves into
// scene.resolved; otherwise it renders straight into scene.resolved.
void EnsureScene(Storage& s)
{
    auto& scene=s.scene;
    if(scene.fbo && scene.width==s.width && scene.height==s.height)return;
    GLProcs& gl=s.gl;
    DestroyScene(s);
    scene.width=s.width;scene.height=s.height;
    CreateColorTarget(s,scene.resolved,s.width,s.height,true);
    scene.complete=scene.resolved.complete;
    scene.fbo=scene.resolved.fbo;
    int maximum=0;gl.GetIntegerv(GL_MAX_SAMPLES,&maximum);
    scene.samples=MsaaSamples(s,maximum);
    if(scene.samples>1) {
        gl.GenRenderbuffers(1,&scene.colorRenderbuffer);
        gl.BindRenderbuffer(GL_RENDERBUFFER,scene.colorRenderbuffer);
        gl.RenderbufferStorageMultisample(GL_RENDERBUFFER,scene.samples,GL_RGBA8,
            static_cast<int>(s.width),static_cast<int>(s.height));
        gl.GenRenderbuffers(1,&scene.depthRenderbuffer);
        gl.BindRenderbuffer(GL_RENDERBUFFER,scene.depthRenderbuffer);
        gl.RenderbufferStorageMultisample(GL_RENDERBUFFER,scene.samples,GL_DEPTH_COMPONENT32F,
            static_cast<int>(s.width),static_cast<int>(s.height));
        unsigned int fbo{};
        gl.GenFramebuffers(1,&fbo);
        gl.BindFramebuffer(GL_FRAMEBUFFER,fbo);
        gl.FramebufferRenderbuffer(GL_FRAMEBUFFER,GL_COLOR_ATTACHMENT0,GL_RENDERBUFFER,scene.colorRenderbuffer);
        gl.FramebufferRenderbuffer(GL_FRAMEBUFFER,GL_DEPTH_ATTACHMENT,GL_RENDERBUFFER,scene.depthRenderbuffer);
        if(gl.CheckFramebufferStatus(GL_FRAMEBUFFER)==GL_FRAMEBUFFER_COMPLETE) {
            scene.fbo=fbo;
        } else {
            std::fprintf(stderr,"[OpenGL] multisampled framebuffer is incomplete; MSAA disabled\n");
            gl.DeleteFramebuffers(1,&fbo);
            gl.DeleteRenderbuffers(1,&scene.colorRenderbuffer);
            gl.DeleteRenderbuffers(1,&scene.depthRenderbuffer);
            scene.colorRenderbuffer=scene.depthRenderbuffer=0;scene.samples=0;
        }
        gl.BindFramebuffer(GL_FRAMEBUFFER,0);
        gl.BindRenderbuffer(GL_RENDERBUFFER,0);
    } else scene.samples=0;

    // Single-sample depth copy used to sample scene depth in the fog/focus
    // palette passes. Keeping it separate avoids a read/write feedback loop
    // with the depth attachment we are rendering into.
    gl.GenTextures(1,&scene.depthCopyTexture);
    gl.BindTexture(GL_TEXTURE_2D,scene.depthCopyTexture);
    gl.TexImage2D(GL_TEXTURE_2D,0,GL_DEPTH_COMPONENT32F,static_cast<int>(s.width),
        static_cast<int>(s.height),0,GL_DEPTH_COMPONENT,GL_FLOAT,nullptr);
    gl.TexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MIN_FILTER,GL_NEAREST);
    gl.TexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MAG_FILTER,GL_NEAREST);
    gl.TexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_S,GL_CLAMP_TO_EDGE);
    gl.TexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_T,GL_CLAMP_TO_EDGE);
    gl.TexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MAX_LEVEL,0);
    gl.GenFramebuffers(1,&scene.depthCopyFbo);
    gl.BindFramebuffer(GL_FRAMEBUFFER,scene.depthCopyFbo);
    gl.FramebufferTexture2D(GL_FRAMEBUFFER,GL_DEPTH_ATTACHMENT,GL_TEXTURE_2D,
        scene.depthCopyTexture,0);
    gl.DrawBuffer(GL_NONE);
    gl.ReadBuffer(GL_NONE);
    if(gl.CheckFramebufferStatus(GL_FRAMEBUFFER)!=GL_FRAMEBUFFER_COMPLETE) {
        std::fprintf(stderr,"[OpenGL] depth copy framebuffer is incomplete; fog disabled\n");
        gl.DeleteFramebuffers(1,&scene.depthCopyFbo);
        gl.DeleteTextures(1,&scene.depthCopyTexture);
        scene.depthCopyFbo=scene.depthCopyTexture=0;
    }
    gl.BindFramebuffer(GL_FRAMEBUFFER,0);
    gl.BindTexture(GL_TEXTURE_2D,0);

    // Current-frame colour copy for the B&W and destination-filter feedback
    // passes. Created lazily alongside the scene.
    CreateColorTarget(s,scene.feedback,s.width,s.height,false);
    // Half-resolution accumulation buffer for the depth-of-field taps.
    CreateColorTarget(s,scene.focusBlur,std::max(1u,s.width/2),std::max(1u,s.height/2),false);
    // Previous-frame history is always present so first-frame screen filters
    // sample a defined black image instead of dropping the draw.
    CreateColorTarget(s,scene.previous,s.width,s.height,false);
    gl.BindFramebuffer(GL_FRAMEBUFFER,scene.previous.fbo);
    gl.ClearColor(0.0f,0.0f,0.0f,1.0f);
    gl.Clear(GL_COLOR_BUFFER_BIT);
    gl.BindFramebuffer(GL_FRAMEBUFFER,0);
}

// ---------------------------------------------------------------------------
// Draw state
// ---------------------------------------------------------------------------

// Exact reduction of the GS ALPHA equation (A-B)*C+D, mirroring the Vulkan
// pipeline builder. Lanes: 0=source colour, 1=destination colour, 2=zero.
// Equations that need destination feedback fall back to plain blending.
GlBlendState DecodeBlend(std::uint32_t packed)
{
    const int a=static_cast<int>(packed&255u),b=static_cast<int>((packed>>8)&255u),
        c=static_cast<int>((packed>>16)&255u),d=static_cast<int>(packed>>24);
    GlBlendState fallback{true,GL_SRC_ALPHA,GL_ONE_MINUS_SRC_ALPHA,GL_FUNC_ADD};
    if(a>2 || b>2 || c>2 || d>2)return fallback;
    const unsigned int factor=c==0 ? GL_SRC_ALPHA:c==1 ? GL_DST_ALPHA:GL_CONSTANT_ALPHA;
    const unsigned int inverse=c==0 ? GL_ONE_MINUS_SRC_ALPHA:c==1 ? GL_ONE_MINUS_DST_ALPHA:GL_ONE_MINUS_CONSTANT_ALPHA;
    bool unsupported=false;
    auto coefficient=[&](int lane,bool& negative) -> unsigned int {
        const int variable=(a==lane ? 1:0)-(b==lane ? 1:0),constant=d==lane ? 1:0;
        negative=variable<0 && constant==0;
        if(!variable)return constant ? GL_ONE:GL_ZERO;
        if(variable==1 && !constant)return factor;
        if(variable==-1)return constant ? inverse:factor;
        unsupported=true;return GL_ONE;
    };
    bool sourceNegative{},destinationNegative{};
    GlBlendState state;
    state.source=coefficient(0,sourceNegative);
    state.destination=coefficient(1,destinationNegative);
    if(unsupported || (sourceNegative && destinationNegative))return fallback;
    state.equation=sourceNegative ? GL_FUNC_REVERSE_SUBTRACT:destinationNegative ? GL_FUNC_SUBTRACT:GL_FUNC_ADD;
    state.enable=!(state.source==GL_ONE && state.destination==GL_ZERO && state.equation==GL_FUNC_ADD);
    return state;
}

void EnsureBuffers(Storage& s)
{
    if(s.vao)return;
    GLProcs& gl=s.gl;
    gl.GenVertexArrays(1,&s.vao);
    gl.GenBuffers(1,&s.vbo);
    gl.GenBuffers(1,&s.ibo);
    gl.BindVertexArray(s.vao);
    gl.BindBuffer(GL_ARRAY_BUFFER,s.vbo);
    gl.BindBuffer(GL_ELEMENT_ARRAY_BUFFER,s.ibo); // part of the VAO state
    const int stride=static_cast<int>(sizeof(EcstasyNativeVertex));
    gl.EnableVertexAttribArray(0);
    gl.VertexAttribPointer(0,4,GL_FLOAT,0,stride,reinterpret_cast<const void*>(offsetof(EcstasyNativeVertex,position)));
    gl.EnableVertexAttribArray(1);
    gl.VertexAttribPointer(1,3,GL_FLOAT,0,stride,reinterpret_cast<const void*>(offsetof(EcstasyNativeVertex,uvq)));
    gl.EnableVertexAttribArray(2);
    gl.VertexAttribPointer(2,4,GL_FLOAT,0,stride,reinterpret_cast<const void*>(offsetof(EcstasyNativeVertex,color)));
}

void BindSceneOrTarget(Storage& s,const EcstasyDrawCommand& draw,
    unsigned int& fbo,std::uint32_t& width,std::uint32_t& height)
{
    if(draw.target->id>=7) {
        auto& target=OffscreenTarget(s,draw.target->id,static_cast<std::uint32_t>(draw.target->width),
            static_cast<std::uint32_t>(draw.target->height));
        fbo=target.complete ? target.fbo:0;width=target.width;height=target.height;
    } else {
        fbo=s.scene.complete ? s.scene.fbo:0;width=s.width;height=s.height;
    }
}

void ClearTarget(Storage& s,unsigned int fbo)
{
    GLProcs& gl=s.gl;
    gl.BindFramebuffer(GL_FRAMEBUFFER,fbo);
    gl.Disable(GL_SCISSOR_TEST);
    gl.ColorMask(1,1,1,1);
    gl.DepthMask(1);
    gl.ClearColor(0.0f,0.0f,0.0f,1.0f);
    gl.ClearDepth(1.0);
    gl.Clear(GL_COLOR_BUFFER_BIT|GL_DEPTH_BUFFER_BIT);
}

// Target 14 accumulates partially updated environment faces and must retain
// its colour between frames; only its private depth is cleared.
void ClearDepthTarget(Storage& s,unsigned int fbo)
{
    GLProcs& gl=s.gl;
    gl.BindFramebuffer(GL_FRAMEBUFFER,fbo);
    gl.Disable(GL_SCISSOR_TEST);
    gl.DepthMask(1);
    gl.ClearDepth(1.0);
    gl.Clear(GL_DEPTH_BUFFER_BIT);
}

// Binds the image the draw samples (texture, previous-frame copy or an
// offscreen target) on units 0..2 with the matching samplers.
bool BindDrawImage(Storage& s,const EcstasyDrawCommand& draw,bool clamp,bool& textured)
{
    GLProcs& gl=s.gl;
    unsigned int texture=s.white.id;
    unsigned int samplers[3]={s.linearSampler,s.linearSampler,s.linearSampler};
    textured=false;
    if(draw.sampledTarget) {
        const int id=draw.sampledTarget->id>=7 ? draw.sampledTarget->id:0;
        if(id>=7) {
            const auto found=s.targets.find(id);
            if(found==s.targets.end() || !found->second.complete)return false;
            texture=found->second.colorTexture;
        } else {
            if(!s.scene.previous.colorTexture)return false;
            texture=s.scene.previous.colorTexture;
            s.previousNeeded=true;
        }
        textured=true;
    } else if(draw.texture) {
        auto& resolved=ResolveTexture(s,*draw.texture,!(clamp && RepeatsNonPowerOfTwo(*draw.texture)));
        texture=resolved.id;
        for(int i=0;i<3;++i)samplers[i]=resolved.samplers[i];
        textured=resolved.valid;
    }
    for(unsigned int unit=0;unit<3;++unit) {
        gl.ActiveTexture(GL_TEXTURE0+unit);
        gl.BindTexture(GL_TEXTURE_2D,texture);
        gl.BindSampler(unit,samplers[unit]);
    }
    return true;
}

// Returns the GL texture id the draw would sample, without binding anything.
// Mirrors BindDrawImage's resolution logic so prepared draws can redraw
// without re-resolving the authored texture.
unsigned int GetDrawTextureId(Storage& s,const EcstasyDrawCommand& draw,bool clamp,bool& textured)
{
    GLProcs& gl=s.gl;
    unsigned int texture=s.white.id;
    textured=false;
    if(draw.sampledTarget) {
        const int id=draw.sampledTarget->id>=7 ? draw.sampledTarget->id:0;
        if(id>=7) {
            const auto found=s.targets.find(id);
            if(found==s.targets.end() || !found->second.complete)return 0;
            texture=found->second.colorTexture;
        } else {
            if(!s.scene.previous.colorTexture)return 0;
            texture=s.scene.previous.colorTexture;
            s.previousNeeded=true;
        }
        textured=true;
    } else if(draw.texture) {
        auto& resolved=ResolveTexture(s,*draw.texture,!(clamp && RepeatsNonPowerOfTwo(*draw.texture)));
        texture=resolved.id;
        textured=resolved.valid;
    }
    return texture;
}

bool IsPostProcessKind(EcstasyDrawKind kind)
{
    return kind==EcstasyDrawKind::FogPass || kind==EcstasyDrawKind::FocusMaskPass ||
        kind==EcstasyDrawKind::DepthOfFieldPass || kind==EcstasyDrawKind::BlackAndWhitePass ||
        kind==EcstasyDrawKind::DestinationFilterPass;
}

// Replicate the Vulkan alpha-command ordering (PAL10B838): transparent
// depth-sorted commands are drawn far-to-near, grouped by target, texture
// priority and original depth key; opaque commands keep arrival order. This
// matches ecstasye.cpp's FlushPendingAlphaCommands so particles and alpha
// blended geometry sort identically on both backends.
std::vector<EcstasyDrawCommand> SortAlphaCommands(const std::vector<EcstasyDrawCommand>& commands)
{
    std::vector<EcstasyDrawCommand> opaque;
    std::vector<std::size_t> alpha;
    opaque.reserve(commands.size());
    alpha.reserve(commands.size());
    for(std::size_t i=0;i<commands.size();++i) {
        if(commands[i].depthSorted)alpha.push_back(i);
        else opaque.push_back(commands[i]);
    }
    if(alpha.empty())return commands;

    struct Packet {
        std::size_t begin{},end{};
        std::int32_t target{};
        std::uint8_t priority{};
        std::uint32_t key{},bits{};
        bool negative{};
    };
    std::vector<Packet> packets;
    packets.reserve(alpha.size());

    for(std::size_t i=0;i<alpha.size();) {
        const auto& cmd=commands[alpha[i]];
        const auto* tex=cmd.orderingTexture ? cmd.orderingTexture:cmd.texture;
        std::uint8_t priority=7;
        if(tex && tex->descriptor && tex->descriptor->authoredRecord &&
           tex->descriptor->authoredRecordSize>0x29) {
            priority=tex->descriptor->authoredRecord[0x29];
            if(priority>=8)priority=7;
        }
        std::uint32_t bits;
        std::memcpy(&bits,&cmd.sortDepth,sizeof(bits));
        const bool negative=(bits&0x80000000u)!=0;
        const std::uint32_t key=negative ? ~bits:(bits^0x80000000u);

        std::size_t end=i+1;
        if(cmd.alphaGroup) {
            while(end<alpha.size()) {
                const auto& member=commands[alpha[end]];
                const auto* mtex=member.orderingTexture ? member.orderingTexture:member.texture;
                if(!member.depthSorted || !mtex || mtex!=tex || member.target!=cmd.target ||
                   member.alphaGroup!=cmd.alphaGroup)break;
                ++end;
            }
        }
        packets.push_back(Packet{i,end,
            cmd.target ? static_cast<std::int32_t>(cmd.target->id):-1,
            priority,key,bits,negative});
        i=end;
    }

    std::sort(packets.begin(),packets.end(),[](const Packet& a,const Packet& b) {
        if(a.target!=b.target)return a.target<b.target;
        if(a.priority!=b.priority)return a.priority<b.priority;
        if(a.key!=b.key)return a.key>b.key; // far-to-near
        return a.begin<b.begin;             // stable arrival order
    });

    std::vector<EcstasyDrawCommand> result;
    result.reserve(opaque.size()+alpha.size());
    result.insert(result.end(),opaque.begin(),opaque.end());
    for(const auto& pkt:packets)
        for(std::size_t i=pkt.begin;i<pkt.end;++i)
            result.push_back(commands[alpha[i]]);
    return result;
}

void ApplyBlend(GLProcs& gl,const GlBlendState& blend,float constant)
{
    if(blend.enable) {
        gl.Enable(GL_BLEND);
        gl.BlendEquationSeparate(blend.equation,GL_FUNC_ADD);
        gl.BlendFuncSeparate(blend.source,blend.destination,GL_ONE,GL_ZERO);
        gl.BlendColor(constant,constant,constant,constant);
    } else gl.Disable(GL_BLEND);
}

// A single oversized triangle covers the viewport with no index buffer.
void DrawFullScreenTriangle(Storage& s)
{
    GLProcs& gl=s.gl;
    static const EcstasyNativeVertex triangle[3]={
        {{{-1.0f,-1.0f,0.0f,1.0f}},{{0.0f,0.0f,1.0f}},{{1.0f,1.0f,1.0f,1.0f}}},
        {{{ 3.0f,-1.0f,0.0f,1.0f}},{{0.0f,0.0f,1.0f}},{{1.0f,1.0f,1.0f,1.0f}}},
        {{{-1.0f, 3.0f,0.0f,1.0f}},{{0.0f,0.0f,1.0f}},{{1.0f,1.0f,1.0f,1.0f}}}
    };
    gl.BindVertexArray(s.vao);
    gl.BindBuffer(GL_ARRAY_BUFFER,s.vbo);
    gl.BufferData(GL_ARRAY_BUFFER,static_cast<long long>(sizeof(triangle)),triangle,GL_STREAM_DRAW);
    gl.DrawArrays(GL_TRIANGLES,0,3);
}

// Fog / focus-mask palette pass (Vulkan texture functions 5 and 6). The scene
// depth is copied once per frame so the palette lookup samples a stable image
// while the quad is blended into the same scene colour attachment.
bool RenderPalettePass(Storage& s,const EcstasyFrame& frame,const EcstasyDrawCommand& draw,
    bool& copiedDepth)
{
    GLProcs& gl=s.gl;
    if(!draw.depthPalette || !draw.target || draw.target->id<0 || draw.target->id>=7)return false;
    if(draw.target->width<=0 || draw.target->height<=0)return false;
    if(!s.scene.complete || !s.scene.depthCopyFbo || !s.paletteTexture)return false;

    const double sx=static_cast<double>(s.width)/s.logicalWidth;
    const double sy=static_cast<double>(s.height)/s.logicalHeight;
    const auto translation=frame.DisplayTranslation();
    const double x=static_cast<double>(draw.target->left)*sx+translation[0]*s.width;
    const double y=static_cast<double>(draw.target->top)*sy+translation[1]*s.height;
    const double left=std::clamp(x,0.0,static_cast<double>(s.width));
    const double top=std::clamp(y,0.0,static_cast<double>(s.height));
    const double right=std::clamp(x+static_cast<double>(draw.target->width)*sx,0.0,static_cast<double>(s.width));
    const double bottom=std::clamp(y+static_cast<double>(draw.target->height)*sy,0.0,static_cast<double>(s.height));
    if(right<=left || bottom<=top)return false;

    if(!copiedDepth) {
        gl.BindFramebuffer(GL_READ_FRAMEBUFFER,s.scene.fbo);
        gl.BindFramebuffer(GL_DRAW_FRAMEBUFFER,s.scene.depthCopyFbo);
        gl.Disable(GL_SCISSOR_TEST); // blits honour the scissor test; copy the whole image
        gl.BlitFramebuffer(0,0,static_cast<int>(s.width),static_cast<int>(s.height),
            0,0,static_cast<int>(s.width),static_cast<int>(s.height),
            GL_DEPTH_BUFFER_BIT,GL_NEAREST);
        copiedDepth=true;
    }

    std::array<float,256*4> values{};
    for(std::size_t index=0;index<256;++index) {
        const auto color=draw.depthPalette->palette[index];
        values[index*4+0]=static_cast<float>(color&255u)/255.0f;
        values[index*4+1]=static_cast<float>((color>>8)&255u)/255.0f;
        values[index*4+2]=static_cast<float>((color>>16)&255u)/255.0f;
        values[index*4+3]=static_cast<float>(color>>24)/128.0f;
    }
    gl.ActiveTexture(GL_TEXTURE4);
    gl.BindTexture(GL_TEXTURE_2D,s.paletteTexture);
    gl.BindSampler(4,s.linearSampler);
    gl.PixelStorei(GL_UNPACK_ALIGNMENT,1);
    gl.TexImage2D(GL_TEXTURE_2D,0,GL_RGBA32F,256,1,0,GL_RGBA,GL_FLOAT,values.data());
    gl.ActiveTexture(GL_TEXTURE3);
    gl.BindTexture(GL_TEXTURE_2D,s.scene.depthCopyTexture);
    gl.BindSampler(3,s.linearSampler);

    gl.BindFramebuffer(GL_FRAMEBUFFER,s.scene.fbo);
    const int vx=static_cast<int>(std::floor(left)),vy=static_cast<int>(std::floor(top));
    const int vw=static_cast<int>(std::ceil(right))-vx,vh=static_cast<int>(std::ceil(bottom))-vy;
    gl.Viewport(vx,vy,vw,vh);
    gl.Enable(GL_SCISSOR_TEST);
    gl.Scissor(vx,vy,vw,vh);
    gl.Disable(GL_DEPTH_TEST);
    gl.DepthMask(0);
    ApplyBlend(gl,DecodeBlend(draw.depthPalette->blend),draw.depthPalette->blendConstant);

    auto& p=s.program;
    gl.UseProgram(p.id);
    gl.Uniform1i(p.textureFunction,draw.kind==EcstasyDrawKind::FogPass ? 5:6);
    gl.Uniform1i(p.texturing,1);
    gl.Uniform1i(p.alphaTest,0);
    gl.Uniform1f(p.lodScale,draw.target->format==0x31 ? 16777215.0f:65535.0f);
    gl.Uniform4f(p.glyphBounds,0.0f,0.0f,0.0f,0.0f);
    DrawFullScreenTriangle(s);
    if(s.debug) {
        static bool logged=false;
        if(!logged) {logged=true;std::fprintf(stderr,"[OpenGL] fog/focus palette pass active\n");}
    }
    ++s.statistics.drawBatches;
    return true;
}

// A triangle whose UV spans the feedback rectangle; the geometry is the same
// oversized clip-space triangle used by the palette pass.
void DrawUvTriangle(Storage& s,const std::array<float,4>& rectangle,
    const std::array<float,4>& color)
{
    GLProcs& gl=s.gl;
    const float u0=rectangle[0],v0=rectangle[1],u1=rectangle[2],v1=rectangle[3];
    EcstasyNativeVertex triangle[3]={
        {{{-1.0f,-1.0f,0.0f,1.0f}},{{u0,v0,1.0f}},color},
        {{{ 3.0f,-1.0f,0.0f,1.0f}},{{u0+2.0f*(u1-u0),v0,1.0f}},color},
        {{{-1.0f, 3.0f,0.0f,1.0f}},{{u0,v0+2.0f*(v1-v0),1.0f}},color}
    };
    gl.BindVertexArray(s.vao);
    gl.BindBuffer(GL_ARRAY_BUFFER,s.vbo);
    gl.BufferData(GL_ARRAY_BUFFER,static_cast<long long>(sizeof(triangle)),triangle,GL_STREAM_DRAW);
    gl.DrawArrays(GL_TRIANGLES,0,3);
}

// Black-and-white (function 9) and destination filter (function 10). Both
// read an immutable copy of the current frame colour taken when their
// feedback group starts. The destination filter also samples its authored
// FilterGrey source.
bool RenderFeedbackPass(Storage& s,const EcstasyFrame& frame,const EcstasyDrawCommand& draw,
    std::uint32_t& copiedGroup)
{
    GLProcs& gl=s.gl;
    if(!draw.target || draw.target->id<0 || draw.target->id>=7 || !draw.feedbackGroup)return false;
    if(!s.scene.complete || !s.scene.feedback.complete)return false;
    const auto region=ecstasyNativeFeedbackRegion(*draw.target,s.width,s.height,
        s.logicalWidth,s.logicalHeight,frame.DisplayTranslation());
    if(region.scissor[2]<=0 || region.scissor[3]<=0)return true;

    if(draw.feedbackGroup!=copiedGroup) {
        gl.BindFramebuffer(GL_READ_FRAMEBUFFER,s.scene.fbo);
        gl.BindFramebuffer(GL_DRAW_FRAMEBUFFER,s.scene.feedback.fbo);
        gl.Disable(GL_SCISSOR_TEST); // blits honour the scissor test; copy the whole image
        gl.BlitFramebuffer(0,0,static_cast<int>(s.width),static_cast<int>(s.height),
            0,0,static_cast<int>(s.width),static_cast<int>(s.height),
            GL_COLOR_BUFFER_BIT,GL_NEAREST);
        copiedGroup=draw.feedbackGroup;
    }

    const bool destination=draw.kind==EcstasyDrawKind::DestinationFilterPass;
    if(destination) {
        if(!draw.texture)return false;
        auto& resolved=ResolveTexture(s,*draw.texture,false);
        for(unsigned int unit=0;unit<2;++unit) {
            gl.ActiveTexture(GL_TEXTURE0+unit);
            gl.BindTexture(GL_TEXTURE_2D,resolved.id);
            gl.BindSampler(unit,resolved.samplers[unit]);
        }
    } else {
        for(unsigned int unit=0;unit<2;++unit) {
            gl.ActiveTexture(GL_TEXTURE0+unit);
            gl.BindTexture(GL_TEXTURE_2D,s.scene.feedback.colorTexture);
            gl.BindSampler(unit,s.linearSampler);
        }
    }
    gl.ActiveTexture(GL_TEXTURE2);
    gl.BindTexture(GL_TEXTURE_2D,s.scene.feedback.colorTexture);
    gl.BindSampler(2,s.linearSampler);

    gl.BindFramebuffer(GL_FRAMEBUFFER,s.scene.fbo);
    const int vx=static_cast<int>(std::floor(region.viewport[0]));
    const int vy=static_cast<int>(std::floor(region.viewport[1]));
    const int vw=static_cast<int>(std::ceil(region.viewport[0]+region.viewport[2]))-vx;
    const int vh=static_cast<int>(std::ceil(region.viewport[1]+region.viewport[3]))-vy;
    gl.Viewport(vx,vy,vw,vh);
    gl.Enable(GL_SCISSOR_TEST);
    gl.Scissor(region.scissor[0],region.scissor[1],region.scissor[2],region.scissor[3]);
    gl.Disable(GL_DEPTH_TEST);
    gl.DepthMask(0);
    gl.Disable(GL_BLEND);

    auto& p=s.program;
    gl.UseProgram(p.id);
    gl.Uniform1i(p.textureFunction,destination ? 10:9);
    gl.Uniform1i(p.texturing,1);
    gl.Uniform1i(p.alphaTest,0);
    gl.Uniform1f(p.qScale,0.0f);
    gl.Uniform4f(p.glyphBounds,0.0f,0.0f,0.0f,0.0f);
    std::array<float,4> tint{{1.0f,1.0f,1.0f,1.0f}};
    if(destination) {
        const auto* wire=(draw.texture->descriptor ? draw.texture->descriptor->authoredRecord:nullptr);
        int minification=0;
        float lodScale=1.0f,lodK=0.0f;
        if(wire) {
            minification=s.textureFilter==EcstasyTextureFilter::Authored ? wire[0x70]:-2;
            std::int32_t mipK=static_cast<std::int32_t>(ReadWireU16(wire+0x72)&0xfff);
            if(mipK&0x800)mipK-=0x1000;
            lodScale=static_cast<float>(1u<<wire[0x71]);
            lodK=static_cast<float>(mipK)*0.0625f;
        }
        gl.Uniform1i(p.minification,minification);
        gl.Uniform1f(p.lodScale,lodScale);
        gl.Uniform1f(p.lodK,lodK);
        gl.Uniform1f(p.filterScale,static_cast<float>(draw.screenFilter.fixedAlpha)/128.0f);
        for(std::size_t lane=0;lane<4;++lane)
            tint[lane]=static_cast<float>(draw.screenFilter.color[lane])/128.0f;
    } else {
        gl.Uniform1i(p.minification,0);
        gl.Uniform1f(p.lodScale,1.0f);
        gl.Uniform1f(p.lodK,0.0f);
        gl.Uniform1f(p.filterScale,1.0f);
    }
    DrawUvTriangle(s,region.textureRectangle,tint);
    if(s.debug) {
        static bool logged=false;
        if(!logged) {logged=true;std::fprintf(stderr,"[OpenGL] colour feedback pass active (%s)\n",
            destination ? "destination filter":"black and white");}
    }
    ++s.statistics.drawBatches;
    return true;
}

// Native two-pass depth of field (Vulkan texture functions 7 and 8). Six
// jittered taps are accumulated into a half-resolution image, then a single
// bilinear composite blends that image back over the scene. Offsets are in
// native source pixels, matching the original GS sampling pattern.
bool RenderDepthOfFieldPass(Storage& s,const EcstasyFrame& frame,const EcstasyDrawCommand& draw,
    std::uint32_t& copiedFeedbackGroup)
{
    GLProcs& gl=s.gl;
    if(!draw.focus || !draw.target || draw.target->id<0 || draw.target->id>=7)return false;
    const auto& extent=frame.SourceDisplayExtent();
    if(!extent[0] || !extent[1])return false;
    if(!s.scene.complete || !s.scene.feedback.complete || !s.scene.focusBlur.complete)return false;
    const auto& focus=*draw.focus;
    // Complete 48-byte JitterOffsets PAL2DA750, matched to Beta2D1D20.
    static constexpr float jitter[6][2]={{0,0},{2,2},{2,0},{2,2},{0,2},{0,0}};
    if(focus.numPasses<0 || focus.numPasses>6)return false;

    // Resolve the current scene into the feedback copy so the multisampled
    // colour attachment is never sampled while it is still the draw target.
    gl.BindFramebuffer(GL_READ_FRAMEBUFFER,s.scene.fbo);
    gl.BindFramebuffer(GL_DRAW_FRAMEBUFFER,s.scene.feedback.fbo);
    gl.Disable(GL_SCISSOR_TEST); // blits honour the scissor test; copy the whole image
    gl.BlitFramebuffer(0,0,static_cast<int>(s.width),static_cast<int>(s.height),
        0,0,static_cast<int>(s.width),static_cast<int>(s.height),GL_COLOR_BUFFER_BIT,GL_NEAREST);
    // The feedback copy now holds the pre-composite scene; a later colour
    // feedback pass must take its own snapshot.
    copiedFeedbackGroup=0;

    auto& p=s.program;
    const int halfWidth=static_cast<int>(s.scene.focusBlur.width);
    const int halfHeight=static_cast<int>(s.scene.focusBlur.height);
    gl.BindFramebuffer(GL_FRAMEBUFFER,s.scene.focusBlur.fbo);
    gl.Viewport(0,0,halfWidth,halfHeight);
    gl.Disable(GL_SCISSOR_TEST);
    gl.Disable(GL_DEPTH_TEST);
    gl.DepthMask(0);
    gl.ClearColor(0.0f,0.0f,0.0f,1.0f);
    gl.Clear(GL_COLOR_BUFFER_BIT);
    // GS ALPHA equation 0x01020200: Cs*Ac + Cd*(1-Ac).
    gl.Enable(GL_BLEND);
    gl.BlendEquationSeparate(GL_FUNC_ADD,GL_FUNC_ADD);
    gl.BlendFuncSeparate(GL_CONSTANT_ALPHA,GL_ONE_MINUS_CONSTANT_ALPHA,GL_ONE,GL_ZERO);
    const float tapBlend=static_cast<float>(focus.jitterBlend)/128.0f;
    gl.BlendColor(tapBlend,tapBlend,tapBlend,tapBlend);
    for(unsigned int unit=0;unit<3;++unit) {
        gl.ActiveTexture(GL_TEXTURE0+unit);
        gl.BindTexture(GL_TEXTURE_2D,s.scene.feedback.colorTexture);
        gl.BindSampler(unit,s.linearSampler);
    }
    gl.UseProgram(p.id);
    gl.Uniform1i(p.textureFunction,7);
    gl.Uniform1i(p.texturing,1);
    gl.Uniform1i(p.alphaTest,0);
    gl.Uniform1i(p.minification,-1);
    gl.Uniform1f(p.lodScale,1.0f);
    gl.Uniform1f(p.lodK,0.0f);
    gl.Uniform1f(p.qScale,0.0f);
    gl.Uniform4f(p.glyphBounds,0.0f,0.0f,0.0f,0.0f);
    for(std::int32_t index=0;index<focus.numPasses;++index) {
        const float u=(jitter[index][0]-1.0f)/static_cast<float>(extent[0]);
        const float v=(jitter[index][1]-1.0f)/static_cast<float>(extent[1]);
        DrawUvTriangle(s,{{u,v,u+1.0f,v+1.0f}},{{1.0f,1.0f,1.0f,1.0f}});
    }

    // Composite the accumulated half-resolution taps back into the scene.
    gl.BindFramebuffer(GL_FRAMEBUFFER,s.scene.fbo);
    gl.Viewport(0,0,static_cast<int>(s.width),static_cast<int>(s.height));
    gl.Enable(GL_SCISSOR_TEST);
    gl.Scissor(0,0,static_cast<int>(s.width),static_cast<int>(s.height));
    ApplyBlend(gl,DecodeBlend(draw.rasterState[0]),
        static_cast<float>(focus.compositeBlend[4])/128.0f);
    gl.Disable(GL_DEPTH_TEST);
    gl.DepthMask(0);
    for(unsigned int unit=0;unit<3;++unit) {
        gl.ActiveTexture(GL_TEXTURE0+unit);
        gl.BindTexture(GL_TEXTURE_2D,s.scene.focusBlur.colorTexture);
        gl.BindSampler(unit,s.linearSampler);
    }
    gl.Uniform1i(p.textureFunction,8);
    gl.Uniform1i(p.minification,-1);
    const float u=focus.compositeOffsetPixels[0]/static_cast<float>(extent[0]);
    const float v=focus.compositeOffsetPixels[1]/static_cast<float>(extent[1]);
    DrawUvTriangle(s,{{u,v,u+1.0f,v+1.0f}},{{1.0f,1.0f,1.0f,1.0f}});
    ++s.statistics.drawBatches;
    if(s.debug) {
        static bool logged=false;
        if(!logged) {logged=true;std::fprintf(stderr,"[OpenGL] depth-of-field pass active\n");}
    }
    return true;
}

// PC final-image pass: FXAA and brightness/contrast/gamma (texture functions
// 4 and 11). Reads the resolved scene and writes the feedback target so the
// previous-frame history and readback keep the uncorrected image.
bool RenderFinalImagePass(Storage& s)
{
    const auto& picture=hp2::nativeRenderSettings();
    const bool fxaa=s.antialiasing==EcstasyAntialiasing::Fxaa;
    const bool correction=picture.brightness!=0 || picture.contrast!=100 || picture.gamma!=100;
    auto& p=s.program;
    if((!fxaa && !correction) || !p.valid || !s.scene.complete || !s.scene.feedback.complete ||
       picture.gamma<=0)return false;
    GLProcs& gl=s.gl;
    gl.BindFramebuffer(GL_FRAMEBUFFER,s.scene.feedback.fbo);
    gl.Viewport(0,0,static_cast<int>(s.width),static_cast<int>(s.height));
    gl.Disable(GL_SCISSOR_TEST);
    gl.Disable(GL_DEPTH_TEST);
    gl.Disable(GL_BLEND);
    gl.DepthMask(0);
    gl.ColorMask(1,1,1,1);
    for(unsigned int unit=0;unit<3;++unit) {
        gl.ActiveTexture(GL_TEXTURE0+unit);
        gl.BindTexture(GL_TEXTURE_2D,s.scene.resolved.colorTexture);
        gl.BindSampler(unit,s.linearSampler);
    }
    gl.UseProgram(p.id);
    gl.Uniform1i(p.textureFunction,fxaa ? 4:11);
    gl.Uniform1i(p.texturing,1);
    gl.Uniform1i(p.alphaTest,picture.brightness);
    gl.Uniform1i(p.minification,picture.gamma);
    gl.Uniform1f(p.lodScale,static_cast<float>(picture.contrast)/100.0f);
    gl.Uniform1f(p.lodK,0.0f);
    gl.Uniform1f(p.qScale,0.0f);
    gl.Uniform1i(p.showcaseBlend,0);
    gl.Uniform1i(p.linearColor,0);
    gl.Uniform4f(p.glyphBounds,0.0f,0.0f,0.0f,0.0f);
    DrawUvTriangle(s,{{0.0f,0.0f,1.0f,1.0f}},{{1.0f,1.0f,1.0f,1.0f}});
    gl.DepthMask(1);
    return true;
}

// Native sun-depth tiles. Vulkan defers the readback behind a fence and
// publishes at the next completed frame; OpenGL is synchronous, so the same
// source tiles are read from the completed scene depth here. Sample positions
// retain the native target grid and display calibration translation.
void PublishDepthTransfers(Storage& s,const EcstasyFrame& frame)
{
    const auto& requests=frame.DepthTransfers();
    if(requests.empty())return;
    if(!s.scene.complete || !s.scene.depthCopyFbo || !s.scene.depthCopyTexture)return;
    GLProcs& gl=s.gl;
    gl.BindFramebuffer(GL_READ_FRAMEBUFFER,s.scene.fbo);
    gl.BindFramebuffer(GL_DRAW_FRAMEBUFFER,s.scene.depthCopyFbo);
    gl.Disable(GL_SCISSOR_TEST); // blits honour the scissor test; copy the whole image
    gl.BlitFramebuffer(0,0,static_cast<int>(s.width),static_cast<int>(s.height),
        0,0,static_cast<int>(s.width),static_cast<int>(s.height),
        GL_DEPTH_BUFFER_BIT,GL_NEAREST);
    gl.BindFramebuffer(GL_READ_FRAMEBUFFER,s.scene.depthCopyFbo);

    const double scaleX=static_cast<double>(s.width)/s.logicalWidth;
    const double scaleY=static_cast<double>(s.height)/s.logicalHeight;
    const auto translation=frame.DisplayTranslation();
    const double translationX=translation[0]*s.width;
    const double translationY=translation[1]*s.height;
    const auto clipCoordinate=[](double coordinate,std::uint32_t extent) {
        return static_cast<int>(std::clamp(coordinate,0.0,static_cast<double>(extent)));
    };
    const auto sampleX=[&](const EcstasyDepthTransfer& request,int index) {
        const float source=static_cast<float>(static_cast<std::int64_t>(request.x)+index)+0.5f;
        return (static_cast<float>(request.targetLeft)+source*request.nativeSampleScale)*
            scaleX+translationX;
    };
    const auto sampleY=[&](const EcstasyDepthTransfer& request,int index) {
        const float source=static_cast<float>(static_cast<std::int64_t>(request.y)+index)+0.5f;
        return (static_cast<float>(request.targetTop)+source*request.nativeSampleScale)*
            scaleY+translationY;
    };

    std::vector<float> pixels;
    gl.PixelStorei(GL_PACK_ALIGNMENT,4);
    if(s.debug && !requests.empty()) {
        static bool logged=false;
        if(!logged) {logged=true;std::fprintf(stderr,"[OpenGL] sun depth readback active (%zu tiles)\n",requests.size());}
    }
    for(const auto& request:requests) {
        if(!request.destination || request.width<=0 || request.height<=0)continue;
        const int left=clipCoordinate(std::floor(sampleX(request,0)),s.width);
        const int top=clipCoordinate(std::floor(sampleY(request,0)),s.height);
        const int right=clipCoordinate(std::floor(sampleX(request,request.width-1))+1.0,s.width);
        const int bottom=clipCoordinate(std::floor(sampleY(request,request.height-1))+1.0,s.height);
        const int readWidth=right-left,readHeight=bottom-top;
        pixels.clear();
        if(readWidth>0 && readHeight>0) {
            pixels.resize(static_cast<std::size_t>(readWidth)*static_cast<std::size_t>(readHeight));
            gl.ReadPixels(left,top,readWidth,readHeight,GL_DEPTH_COMPONENT,GL_FLOAT,pixels.data());
        }
        auto completed=*request.destination;
        bool valid=true;
        for(int y=0;y<request.height;++y) {
            for(int x=0;x<request.width;++x) {
                const int pixelX=static_cast<int>(std::floor(sampleX(request,x)))-left;
                const int pixelY=static_cast<int>(std::floor(sampleY(request,y)))-top;
                // Pixels outside the attachment are clear sky, never a
                // clamped border sample.
                std::uint32_t value=request.maximumDepth;
                if(pixelX>=0 && pixelY>=0 && pixelX<readWidth && pixelY<readHeight) {
                    const float depth=pixels[static_cast<std::size_t>(pixelY)*
                        static_cast<std::size_t>(readWidth)+static_cast<std::size_t>(pixelX)];
                    if(!std::isfinite(depth) || depth<0.0f || depth>1.0f) {
                        valid=false;
                    } else {
                        value=static_cast<std::uint32_t>(std::llround(
                            (1.0-static_cast<double>(depth))*request.maximumDepth));
                    }
                }
                completed.values[static_cast<std::size_t>(y)*static_cast<std::size_t>(request.width)+
                    static_cast<std::size_t>(x)]=value;
            }
        }
        if(!valid)
            std::fprintf(stderr,"[OpenGL] sun depth tile contains an invalid sample\n");
        completed.bounds=request.sampleBounds;
        *request.destination=completed;
    }
}

// Collects the oldest finished GL_TIME_ELAPSED result without stalling.
void CollectGpuTime(Storage& s)
{
    if(!s.gl.GetQueryObjectiv || !s.gl.GetQueryObjectui64v)return;
    for(unsigned int slot=0;slot<2;++slot) {
        if(!s.timerPending[slot] || s.timerFrames[slot]==s.frameNumber)continue;
        int available=0;
        s.gl.GetQueryObjectiv(s.timerQueries[slot],GL_QUERY_RESULT_AVAILABLE,&available);
        if(!available)continue;
        unsigned long long nanoseconds=0;
        s.gl.GetQueryObjectui64v(s.timerQueries[slot],GL_QUERY_RESULT,&nanoseconds);
        s.timerPending[slot]=false;
        if(s.timerFrames[slot]>s.statistics.completedGpuFrame) {
            s.statistics.gpuMilliseconds=static_cast<double>(nanoseconds)*1.0e-6;
            s.statistics.completedGpuFrame=s.timerFrames[slot];
            s.statistics.gpuTimeAvailable=true;
        }
    }
}

} // namespace

// ---------------------------------------------------------------------------
// EcstasyOpenGLDevice
// ---------------------------------------------------------------------------

EcstasyOpenGLDevice::EcstasyOpenGLDevice(const EcstasyOpenGLOptions& options)
    :storage_(std::make_unique<Storage>())
{
    auto& s=*storage_;
    s.vsync=options.vsync;
    s.textureFilter=options.textureFilter;
    s.antialiasing=options.antialiasing;
    s.sharpScaling=options.sharpScaling;
    s.anisotropy=options.anisotropy;
    s.nativeWindow=options.nativeWindow;
    s.context=options.context;
    s.makeCurrent=options.makeCurrent;
    s.swapBuffers=options.swapBuffers;
    s.setSwapInterval=options.setSwapInterval;
    s.getProcAddress=options.getProcAddress;
    s.destroyContext=options.destroyContext;

    if(s.makeCurrent)s.makeCurrent(s.nativeWindow,s.context);
    if(!s.gl.load(s.getProcAddress))
        throw std::runtime_error("OpenGL backend: failed to load core GL functions");
    GLProcs& gl=s.gl;

    const auto text=[&](unsigned int name) {
        const auto* value=gl.GetString(name);
        return value ? reinterpret_cast<const char*>(value):"?";
    };
    std::fprintf(stderr,"[OpenGL] vendor=%s renderer=%s version=%s\n",
        text(GL_VENDOR),text(GL_RENDERER),text(GL_VERSION));

    // HP2_GL_SKIP=fog,focus,dof,bw,filter drops those post passes to bisect artefacts.
    if(const char* skip=std::getenv("HP2_GL_SKIP")) {
        static constexpr const char* names[]={"fog","focus","dof","bw","filter"};
        for(unsigned bit=0;bit<5;++bit)
            if(std::strstr(skip,names[bit]))s.skipPasses|=1u<<bit;
    }
    const char* debug=std::getenv("HP2_GL_DEBUG");
    s.debug=debug && *debug && *debug!='0';
    if(s.debug && gl.DebugMessageCallback) {
        gl.Enable(kDebugOutput);
        gl.Enable(kDebugOutputSynchronous);
        gl.DebugMessageCallback(GlDebugMessage,nullptr);
    }

    // Anisotropic filtering is an extension (core only from 4.6).
    if(gl.GetStringi) {
        int count=0;gl.GetIntegerv(GL_NUM_EXTENSIONS,&count);
        for(int i=0;i<count;++i) {
            const auto* name=gl.GetStringi(GL_EXTENSIONS,static_cast<unsigned int>(i));
            if(name && std::strcmp(reinterpret_cast<const char*>(name),"GL_EXT_texture_filter_anisotropic")==0) {
                float maximum=1.0f;
                // GetFloatv is not in our table; the integer query is exact for small values.
                int integer=1;gl.GetIntegerv(kMaxTextureMaxAnisotropy,&integer);
                maximum=static_cast<float>(std::max(integer,1));
                s.maxAnisotropy=maximum;
                break;
            }
        }
        gl.GetError();
    }

    // Sampler for render-target sampling and the 1x1 white fallback texture.
    s.linearSampler=MakeSampler(s,true,-1,false,false,0.0f,1.0f);
    s.white.id=0;
    gl.GenTextures(1,&s.white.id);
    gl.BindTexture(GL_TEXTURE_2D,s.white.id);
    const std::uint8_t white[4]={255,255,255,255};
    gl.TexImage2D(GL_TEXTURE_2D,0,GL_RGBA8,1,1,0,GL_RGBA,GL_UNSIGNED_BYTE,white);
    gl.TexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MAX_LEVEL,0);
    gl.TexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MIN_FILTER,GL_NEAREST);
    gl.TexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MAG_FILTER,GL_NEAREST);

    // 256x1 RGBA32F palette for the fog/focus depth lookup. Alpha is stored
    // in the native 128-unit range, so a float texture is required.
    gl.GenTextures(1,&s.paletteTexture);
    gl.BindTexture(GL_TEXTURE_2D,s.paletteTexture);
    gl.TexImage2D(GL_TEXTURE_2D,0,GL_RGBA32F,256,1,0,GL_RGBA,GL_FLOAT,nullptr);
    gl.TexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MIN_FILTER,GL_NEAREST);
    gl.TexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MAG_FILTER,GL_NEAREST);
    gl.TexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_S,GL_CLAMP_TO_EDGE);
    gl.TexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_T,GL_CLAMP_TO_EDGE);
    gl.TexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MAX_LEVEL,0);

    EnsureProgram(s);
    EnsureBuffers(s);
    gl.GenQueries(2,s.timerQueries);
    gl.GetError();
    CheckError(s,"initialisation");
    s.ready=true;
}

EcstasyOpenGLDevice::~EcstasyOpenGLDevice()
{
    if(!storage_ || !storage_->ready)return;
    auto& s=*storage_;
    if(s.makeCurrent)s.makeCurrent(s.nativeWindow,s.context);
    GLProcs& gl=s.gl;
    for(auto& entry:s.textures)
        if(entry.second.valid)DestroyTexture(s,entry.second);
    s.textures.clear();
    for(auto& entry:s.targets)DestroyColorTarget(gl,entry.second);
    s.targets.clear();
    DestroyScene(s);
    if(s.white.id)gl.DeleteTextures(1,&s.white.id);
    if(s.paletteTexture)gl.DeleteTextures(1,&s.paletteTexture);
    if(s.linearSampler)gl.DeleteSamplers(1,&s.linearSampler);
    if(s.program.id)gl.DeleteProgram(s.program.id);
    if(s.vbo)gl.DeleteBuffers(1,&s.vbo);
    if(s.ibo)gl.DeleteBuffers(1,&s.ibo);
    if(s.vao)gl.DeleteVertexArrays(1,&s.vao);
    if(s.timerQueries[0])gl.DeleteQueries(2,s.timerQueries);
}

void EcstasyOpenGLDevice::Render(EcstasyFrame& frame)
{
    auto& s=*storage_;
    if(!s.ready)throw std::runtime_error("OpenGL backend: device not initialised");
    if(s.makeCurrent)s.makeCurrent(s.nativeWindow,s.context);
    GLProcs& gl=s.gl;
    if(!s.width || !s.height) {
        int viewport[4]{};gl.GetIntegerv(GL_VIEWPORT,viewport);
        s.width=static_cast<std::uint32_t>(std::max(viewport[2],1));
        s.height=static_cast<std::uint32_t>(std::max(viewport[3],1));
    }
    ++s.frameNumber;
    s.preparedDraws.clear();
    s.preparedValid=false;
    s.preparedHasPostProcess=false;
    bool gpuTimerRunning=false;
    const auto frameStart=std::chrono::steady_clock::now();
    double gatherMs=0.0;
    CollectGpuTime(s);
    {
        auto kept=s.statistics;
        s.statistics=EcstasyVulkanFrameStatistics{};
        s.statistics.gpuMilliseconds=kept.gpuMilliseconds;
        s.statistics.completedGpuFrame=kept.completedGpuFrame;
        s.statistics.gpuTimeAvailable=kept.gpuTimeAvailable;
    }
    const auto timerSlot=static_cast<unsigned int>(s.frameNumber&1u);
    if(s.timerQueries[timerSlot] && !s.timerPending[timerSlot]) {
        s.gl.BeginQuery(GL_TIME_ELAPSED,s.timerQueries[timerSlot]);
        s.timerPending[timerSlot]=true;s.timerFrames[timerSlot]=s.frameNumber;
        gpuTimerRunning=true;
    }
    EnsureScene(s);

    EnsureProgram(s);
    EnsureBuffers(s);
    gl.UseProgram(s.program.id);
    gl.BindVertexArray(s.vao);
    gl.Enable(GL_DEPTH_TEST);
    gl.DepthFunc(GL_LEQUAL);

    // Offscreen targets are cleared the first time a frame draws into them,
    // exactly like the Vulkan passes that begin with a clear.
    std::vector<int> clearedTargets;
    bool copiedDepth=false;
    std::uint32_t copiedFeedbackGroup=0;
    if(s.scene.complete)ClearTarget(s,s.scene.fbo);

    // Alpha-transparent commands must be drawn far-to-near; reorder them
    // here (Vulkan does the same in its gather path) so particles and
    // alpha geometry sort identically on both backends.
    auto commands=SortAlphaCommands(frame.Commands());
    for(const auto& draw:commands) {
        if(IsPostProcessKind(draw.kind)) {
            if(s.skipPasses) {
                const unsigned bit=draw.kind==EcstasyDrawKind::FogPass ? 0u:
                    draw.kind==EcstasyDrawKind::FocusMaskPass ? 1u:
                    draw.kind==EcstasyDrawKind::DepthOfFieldPass ? 2u:
                    draw.kind==EcstasyDrawKind::BlackAndWhitePass ? 3u:
                    draw.kind==EcstasyDrawKind::DestinationFilterPass ? 4u:5u;
                if(s.skipPasses&(1u<<bit))continue;
            }
            if((draw.kind==EcstasyDrawKind::FogPass || draw.kind==EcstasyDrawKind::FocusMaskPass) &&
               RenderPalettePass(s,frame,draw,copiedDepth))
                continue;
            if((draw.kind==EcstasyDrawKind::BlackAndWhitePass ||
                draw.kind==EcstasyDrawKind::DestinationFilterPass) &&
               RenderFeedbackPass(s,frame,draw,copiedFeedbackGroup))
                continue;
            if(draw.kind==EcstasyDrawKind::DepthOfFieldPass &&
               RenderDepthOfFieldPass(s,frame,draw,copiedFeedbackGroup))
                continue;
            const auto index=static_cast<std::size_t>(draw.kind);
            if(index<std::size(s.warnedUnsupported) && !s.warnedUnsupported[index]) {
                s.warnedUnsupported[index]=true;
                std::fprintf(stderr,"[OpenGL] post-process pass kind %zu is not implemented yet\n",index);
            }
            s.preparedHasPostProcess=true;
            continue;
        }
        if(!draw.target)continue;

        unsigned int fbo{};std::uint32_t targetWidth{},targetHeight{};
        BindSceneOrTarget(s,draw,fbo,targetWidth,targetHeight);
        if(!fbo || !targetWidth || !targetHeight)continue;

        const auto prepareStart=std::chrono::steady_clock::now();
        auto prep=EcstasyPrepareNativeDraw(frame,draw,targetWidth,targetHeight,
            s.logicalWidth,s.logicalHeight);
        gatherMs+=std::chrono::duration<double,std::milli>(std::chrono::steady_clock::now()-prepareStart).count();
        if(!prep.valid)continue;

        if(draw.target->id>=7 &&
           std::find(clearedTargets.begin(),clearedTargets.end(),draw.target->id)==clearedTargets.end()) {
            clearedTargets.push_back(draw.target->id);
            const auto found=s.targets.find(draw.target->id);
            if(found!=s.targets.end()) {
                auto& target=found->second;
                if(draw.target->id==14) {
                    // The environment target is updated partially; retain
                    // every untouched face from the previous frame.
                    if(!target.initialized) {ClearTarget(s,fbo);target.initialized=true;}
                    else ClearDepthTarget(s,fbo);
                } else {
                    ClearTarget(s,fbo);target.initialized=true;
                }
            }
        }
        gl.BindFramebuffer(GL_FRAMEBUFFER,fbo);

        const bool clamp=(draw.nativeRenderEggState&EcstasyRenderEggClampTopLeft)!=0 &&
            !draw.sampledTarget && draw.kind!=EcstasyDrawKind::ScreenFilterPolygon &&
            draw.kind!=EcstasyDrawKind::RenderTargetStrip;
        bool textured=false;
        if(!BindDrawImage(s,draw,clamp,textured))continue;

        // Retain a shallow copy of this draw so a later RenderPrepared can
        // redraw it without re-gathering the source frame.
        Storage::GlPreparedDraw pd;
        pd.native=prep;
        pd.texture=GetDrawTextureId(s,draw,clamp,textured);
        pd.targetFbo=fbo;
        pd.targetWidth=targetWidth;
        pd.targetHeight=targetHeight;
        const auto bs=DecodeBlend(prep.blend);
        pd.blendEnable=bs.enable;
        pd.blendSource=bs.source;
        pd.blendDestination=bs.destination;
        pd.blendEquation=bs.equation;
        pd.blendConstant=prep.blendConstant;
        pd.depth=prep.depth;
        pd.depthWrite=prep.depthWrite;
        pd.alphaTest=prep.alphaTest;
        pd.textureFunction=prep.textureFunction;
        pd.minification=prep.minification;
        pd.lodScale=prep.lodScale;
        pd.lodK=prep.lodK;
        pd.qScale=prep.textureQScale;
        pd.lineTopology=prep.lineTopology;
        pd.showcaseBlend=draw.kind==EcstasyDrawKind::SolidReflectionStrip &&
            draw.showcaseEnvironmentBlend && !((draw.nativeRenderEggState&EcstasyRenderEggTexturing)==0);
        s.preparedDraws.push_back(std::move(pd));

        // Raster state. Viewport and scissor keep the top-left origin used by
        // the shared transform; see the file header.
        const int vx=static_cast<int>(prep.viewport[0]),vy=static_cast<int>(prep.viewport[1]);
        const int vw=static_cast<int>(prep.viewport[2]),vh=static_cast<int>(prep.viewport[3]);
        if(vw<=0 || vh<=0)continue;
        gl.Viewport(vx,vy,vw,vh);
        gl.DepthRange(prep.depthRange[0],prep.depthRange[1]);
        if(prep.scissor[2]>0 && prep.scissor[3]>0) {
            gl.Enable(GL_SCISSOR_TEST);
            gl.Scissor(prep.scissor[0],prep.scissor[1],prep.scissor[2],prep.scissor[3]);
        } else continue; // empty scissor rejects everything, as in Vulkan

        const auto blend=DecodeBlend(prep.blend);
        if(blend.enable) {
            gl.Enable(GL_BLEND);
            gl.BlendEquationSeparate(blend.equation,GL_FUNC_ADD);
            gl.BlendFuncSeparate(blend.source,blend.destination,GL_ONE,GL_ZERO);
            gl.BlendColor(prep.blendConstant,prep.blendConstant,prep.blendConstant,prep.blendConstant);
        } else gl.Disable(GL_BLEND);

        const bool solid=draw.kind==EcstasyDrawKind::SolidStrip ||
            draw.kind==EcstasyDrawKind::SolidReflectionStrip || draw.kind==EcstasyDrawKind::SolidSpecularStrip;
        const bool untextured=solid && (draw.nativeRenderEggState&EcstasyRenderEggTexturing)==0;
        // Select Car body environment map: the shader folds Cs*As into RGB and
        // the fixed blend only sums (GS ALPHA_2 0x48), as in the Vulkan pipeline.
        const bool showcase=draw.kind==EcstasyDrawKind::SolidReflectionStrip &&
            draw.showcaseEnvironmentBlend && !untextured;
        if(showcase) {
            gl.Enable(GL_BLEND);
            gl.BlendEquationSeparate(GL_FUNC_ADD,GL_FUNC_ADD);
            gl.BlendFuncSeparate(GL_ONE,GL_ONE,GL_ONE,GL_ZERO);
        }

        if(prep.depth)gl.Enable(GL_DEPTH_TEST);else gl.Disable(GL_DEPTH_TEST);
        gl.DepthMask(prep.depthWrite ? 1:0);

        int minification=static_cast<int>(prep.minification);
        if(!draw.sampledTarget && draw.kind!=EcstasyDrawKind::FlailerPolygon &&
           s.textureFilter!=EcstasyTextureFilter::Authored)minification=-2;
        auto& p=s.program;
        gl.Uniform1i(p.textureFunction,prep.textureFunction);
        gl.Uniform1i(p.alphaTest,prep.alphaTest);
        gl.Uniform1i(p.minification,minification);
        gl.Uniform1i(p.texturing,untextured ? 0:1);
        gl.Uniform1i(p.showcaseBlend,showcase ? 1:0);
        gl.Uniform1i(p.linearColor,prep.screenLinearColor ? 1:0);
        gl.Uniform1i(p.clampTopLeft,clamp ? 1:0);
        gl.Uniform1f(p.lodScale,prep.lodScale);
        gl.Uniform1f(p.lodK,prep.lodK);
        gl.Uniform1f(p.qScale,draw.kind==EcstasyDrawKind::FlailerPolygon ? 0.0f:prep.textureQScale);
        if(prep.hasGlyphBounds)
            gl.Uniform4f(p.glyphBounds,prep.glyphBounds[0],prep.glyphBounds[1],
                prep.glyphBounds[2],prep.glyphBounds[3]);
        else gl.Uniform4f(p.glyphBounds,0.0f,0.0f,0.0f,0.0f);

        gl.BindBuffer(GL_ARRAY_BUFFER,s.vbo);
        gl.BufferData(GL_ARRAY_BUFFER,static_cast<long long>(prep.vertices.size()*sizeof(EcstasyNativeVertex)),
            prep.vertices.data(),GL_STREAM_DRAW);
        gl.BufferData(GL_ELEMENT_ARRAY_BUFFER,static_cast<long long>(prep.indices.size()*sizeof(std::uint32_t)),
            prep.indices.data(),GL_STREAM_DRAW);
        gl.DrawElements(prep.lineTopology ? GL_LINES:GL_TRIANGLES,
            static_cast<int>(prep.indices.size()),GL_UNSIGNED_INT,nullptr);
        ++s.statistics.drawBatches;
        if(draw.kind==EcstasyDrawKind::ParticleGroup && draw.particleGroup)
            s.statistics.particles+=draw.particleGroup->size();
    }
    CheckError(s,"scene draws");
    // A complete scene was rendered; it can be re-presented via
    // RenderPrepared as long as no post-process pass was in the frame.
    if(!s.preparedHasPostProcess)s.preparedValid=true;

    // Publish any native source-depth tiles from the completed scene before
    // the depth attachment is retired for presentation.
    PublishDepthTransfers(s,frame);

    // Resolve the scene, keep a copy for next frame's feedback effects, then
    // present with the single vertical flip between Vulkan and GL window space.
    gl.Disable(GL_SCISSOR_TEST);
    gl.Disable(GL_BLEND);
    gl.DepthMask(1);
    const int w=static_cast<int>(s.width),h=static_cast<int>(s.height);
    if(s.scene.samples>0 && s.scene.complete) {
        gl.BindFramebuffer(GL_READ_FRAMEBUFFER,s.scene.fbo);
        gl.BindFramebuffer(GL_DRAW_FRAMEBUFFER,s.scene.resolved.fbo);
        gl.BlitFramebuffer(0,0,w,h,0,0,w,h,GL_COLOR_BUFFER_BIT,GL_NEAREST);
    }
    if(s.scene.previous.fbo) {
        gl.BindFramebuffer(GL_READ_FRAMEBUFFER,s.scene.resolved.fbo);
        gl.BindFramebuffer(GL_DRAW_FRAMEBUFFER,s.scene.previous.fbo);
        gl.BlitFramebuffer(0,0,w,h,0,0,w,h,GL_COLOR_BUFFER_BIT,GL_NEAREST);
    }
    unsigned int presentSource=s.scene.resolved.fbo;
    if(RenderFinalImagePass(s))presentSource=s.scene.feedback.fbo;
    gl.BindFramebuffer(GL_READ_FRAMEBUFFER,presentSource);
    gl.BindFramebuffer(GL_DRAW_FRAMEBUFFER,0);
    gl.ColorMask(1,1,1,1);
    gl.ClearColor(0.0f,0.0f,0.0f,1.0f);
    gl.Clear(GL_COLOR_BUFFER_BIT);
    gl.BlitFramebuffer(0,0,w,h,0,h,w,0,GL_COLOR_BUFFER_BIT,s.sharpScaling ? GL_NEAREST:GL_LINEAR);
    gl.BindFramebuffer(GL_FRAMEBUFFER,0);
    CheckError(s,"present");

    if(gpuTimerRunning)gl.EndQuery(GL_TIME_ELAPSED);
    const auto presentStart=std::chrono::steady_clock::now();
    if(s.swapBuffers)s.swapBuffers(s.nativeWindow);
    const auto presentEnd=std::chrono::steady_clock::now();
    if((s.frameNumber&255u)==0)SweepTextures(s);
    s.statistics.gatherMilliseconds=gatherMs;
    s.statistics.presentMilliseconds=std::chrono::duration<double,std::milli>(presentEnd-presentStart).count();
    s.statistics.recordSubmitMilliseconds=std::max(0.0,
        std::chrono::duration<double,std::milli>(presentStart-frameStart).count()-gatherMs);
    s.statistics.availableCpuThreads=1;s.statistics.commandRecordingThreads=1;

    s.statistics.submittedFrame=s.frameNumber;
    s.statistics.presentationTarget=true;
    s.statistics.presentAccepted=true;
    frame.MarkSubmitted();
    frame.Complete();
}

bool EcstasyOpenGLDevice::CanRenderPrepared() const noexcept
{
    auto& s=*storage_;
    return s.preparedValid && !s.preparedDraws.empty();
}

bool EcstasyOpenGLDevice::RenderPrepared()
{
    auto& s=*storage_;
    if(!s.ready || !s.preparedValid || s.preparedDraws.empty())return false;
    if(s.makeCurrent)s.makeCurrent(s.nativeWindow,s.context);
    GLProcs& gl=s.gl;
    EnsureScene(s);
    EnsureProgram(s);
    EnsureBuffers(s);
    gl.UseProgram(s.program.id);
    gl.BindVertexArray(s.vao);
    gl.Enable(GL_DEPTH_TEST);
    gl.DepthFunc(GL_LEQUAL);

    for(const auto& pd:s.preparedDraws) {
        gl.BindFramebuffer(GL_FRAMEBUFFER,pd.targetFbo ? pd.targetFbo : s.scene.fbo);
        const int vx=static_cast<int>(pd.native.viewport[0]);
        const int vy=static_cast<int>(pd.native.viewport[1]);
        const int vw=static_cast<int>(pd.native.viewport[2]);
        const int vh=static_cast<int>(pd.native.viewport[3]);
        if(vw<=0 || vh<=0)continue;
        gl.Viewport(vx,vy,vw,vh);
        gl.DepthRange(pd.native.depthRange[0],pd.native.depthRange[1]);
        if(pd.native.scissor[2]>0 && pd.native.scissor[3]>0) {
            gl.Enable(GL_SCISSOR_TEST);
            gl.Scissor(pd.native.scissor[0],pd.native.scissor[1],pd.native.scissor[2],pd.native.scissor[3]);
        } else continue; // empty scissor rejects everything, as in Vulkan

        if(pd.blendEnable) {
            gl.Enable(GL_BLEND);
            gl.BlendEquationSeparate(pd.blendEquation,GL_FUNC_ADD);
            gl.BlendFuncSeparate(pd.blendSource,pd.blendDestination,GL_ONE,GL_ZERO);
            gl.BlendColor(pd.blendConstant,pd.blendConstant,pd.blendConstant,pd.blendConstant);
        } else gl.Disable(GL_BLEND);

        if(pd.showcaseBlend) {
            gl.Enable(GL_BLEND);
            gl.BlendEquationSeparate(GL_FUNC_ADD,GL_FUNC_ADD);
            gl.BlendFuncSeparate(GL_ONE,GL_ONE,GL_ONE,GL_ZERO);
        }

        if(pd.depth)gl.Enable(GL_DEPTH_TEST);else gl.Disable(GL_DEPTH_TEST);
        gl.DepthMask(pd.depthWrite ? 1:0);

        if(pd.texture) {
            gl.ActiveTexture(GL_TEXTURE0);
            gl.BindTexture(GL_TEXTURE_2D,pd.texture);
            gl.BindSampler(0,s.linearSampler);
        } else {
            gl.ActiveTexture(GL_TEXTURE0);
            gl.BindTexture(GL_TEXTURE_2D,s.white.id);
            gl.BindSampler(0,s.linearSampler);
        }

        auto& p=s.program;
        gl.Uniform1i(p.textureFunction,pd.textureFunction);
        gl.Uniform1i(p.alphaTest,pd.alphaTest);
        gl.Uniform1i(p.minification,static_cast<int>(pd.minification));
        gl.Uniform1i(p.texturing,1);
        gl.Uniform1i(p.clampTopLeft,0);
        gl.Uniform1i(p.showcaseBlend,pd.showcaseBlend ? 1:0);
        gl.Uniform1i(p.linearColor,0);
        gl.Uniform1f(p.lodScale,pd.lodScale);
        gl.Uniform1f(p.lodK,pd.lodK);
        gl.Uniform1f(p.qScale,pd.qScale);
        if(pd.native.hasGlyphBounds)
            gl.Uniform4f(p.glyphBounds,pd.native.glyphBounds[0],pd.native.glyphBounds[1],
                pd.native.glyphBounds[2],pd.native.glyphBounds[3]);
        else gl.Uniform4f(p.glyphBounds,0.0f,0.0f,0.0f,0.0f);

        gl.BindBuffer(GL_ARRAY_BUFFER,s.vbo);
        gl.BufferData(GL_ARRAY_BUFFER,static_cast<long long>(pd.native.vertices.size()*sizeof(EcstasyNativeVertex)),
            pd.native.vertices.data(),GL_STREAM_DRAW);
        gl.BufferData(GL_ELEMENT_ARRAY_BUFFER,static_cast<long long>(pd.native.indices.size()*sizeof(std::uint32_t)),
            pd.native.indices.data(),GL_STREAM_DRAW);
        gl.DrawElements(pd.lineTopology ? GL_LINES:GL_TRIANGLES,
            static_cast<int>(pd.native.indices.size()),GL_UNSIGNED_INT,nullptr);
        ++s.statistics.drawBatches;
    }
    CheckError(s,"prepared draws");
    return true;
}

void EcstasyOpenGLDevice::InvalidatePrepared() noexcept
{
    auto& s=*storage_;
    s.preparedDraws.clear();
    s.preparedValid=false;
    s.preparedHasPostProcess=false;
}

void EcstasyOpenGLDevice::CollectCompletedSunDepth()
{
}

void EcstasyOpenGLDevice::Resize(std::uint32_t width,std::uint32_t height)
{
    // The scene is rebuilt lazily on the next Render. A resize invalidates
    // any prepared frame: viewport/target dimensions changed.
    auto& s=*storage_;
    s.width=width;
    s.height=height;
    s.preparedDraws.clear();
    s.preparedValid=false;
    s.preparedHasPostProcess=false;
}

void EcstasyOpenGLDevice::ConfigurePresentation(bool vsync)
{
    storage_->vsync=vsync;
    if(storage_->setSwapInterval)
        storage_->setSwapInterval(storage_->nativeWindow,vsync ? 1:0);
}

void EcstasyOpenGLDevice::SetSharpScaling(bool sharp) noexcept
{
    storage_->sharpScaling=sharp;
}

void EcstasyOpenGLDevice::SetLogicalSize(std::uint32_t width,std::uint32_t height)
{
    // Design-canvas size for the shared preprocessing; the framebuffer is unchanged.
    storage_->logicalWidth=width;
    storage_->logicalHeight=height;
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
    return &storage_->statistics;
}

EcstasyColorReadback EcstasyOpenGLDevice::ReadColorTarget(std::int32_t target)
{
    auto& s=*storage_;
    EcstasyColorReadback result;
    if(!s.ready)return result;
    if(s.makeCurrent)s.makeCurrent(s.nativeWindow,s.context);
    GLProcs& gl=s.gl;
    unsigned int fbo{};std::uint32_t width{},height{};
    if(target>=7) {
        const auto found=s.targets.find(target);
        if(found==s.targets.end() || !found->second.complete)return result;
        fbo=found->second.fbo;width=found->second.width;height=found->second.height;
    } else {
        if(!s.scene.complete)return result;
        fbo=s.scene.resolved.fbo;width=s.scene.width;height=s.scene.height;
    }
    result.width=width;result.height=height;
    result.rgba.resize(static_cast<std::size_t>(width)*height*4u);
    gl.BindFramebuffer(GL_READ_FRAMEBUFFER,fbo);
    gl.PixelStorei(GL_PACK_ALIGNMENT,1);
    // Rows come back in the same top-first order Vulkan reads them.
    gl.ReadPixels(0,0,static_cast<int>(width),static_cast<int>(height),GL_RGBA,GL_UNSIGNED_BYTE,result.rgba.data());
    gl.BindFramebuffer(GL_FRAMEBUFFER,0);
    return result;
}

} // namespace hp2

#else // !HP2_ENABLE_OPENGL

namespace hp2 {}

#endif
