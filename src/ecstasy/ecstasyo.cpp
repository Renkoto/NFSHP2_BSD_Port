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
    void (*Finish)(){};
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
        bind(GenVertexArrays,"glGenVertexArrays");bind(DeleteVertexArrays,"glDeleteVertexArrays");
        bind(BindVertexArray,"glBindVertexArray");bind(GenBuffers,"glGenBuffers");bind(DeleteBuffers,"glDeleteBuffers");
        bind(BindBuffer,"glBindBuffer");bind(BufferData,"glBufferData");
        bind(VertexAttribPointer,"glVertexAttribPointer");bind(EnableVertexAttribArray,"glEnableVertexAttribArray");
        bind(DrawElements,"glDrawElements");bind(Finish,"glFinish");bind(GetError,"glGetError");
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
};

struct GlScene {
    unsigned int fbo{};          // draw target (multisampled when samples>0)
    unsigned int colorRenderbuffer{};
    unsigned int depthRenderbuffer{};
    GlColorTarget resolved;      // single-sample copy used for present/readback
    GlColorTarget previous;      // last frame, sampled by feedback effects
    int samples{};
    std::uint32_t width{},height{};
    bool complete{};
};

struct GlProgram {
    unsigned int id{};
    int image{-1},magnified{-1},ui{-1};
    int textureFunction{-1},alphaTest{-1},minification{-1},texturing{-1},clampTopLeft{-1};
    int lodScale{-1},lodK{-1},qScale{-1};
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
    unsigned int errorsLogged{};
    std::uint64_t frameNumber{};
    bool previousNeeded{};

    GlProgram program{};
    unsigned int linearSampler{};   // render-target sampling
    GlTexture white{};

    std::unordered_map<GlTextureKey,GlTexture,GlTextureKeyHash> textures{};
    std::unordered_map<int,GlColorTarget> targets{};
    GlScene scene{};

    unsigned int vao{},vbo{},ibo{};
    std::size_t vboCapacity{},iboCapacity{};

    EcstasyFrameStatistics statistics{};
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
    p.textureFunction=gl.GetUniformLocation(id,"u_textureFunction");
    p.alphaTest=gl.GetUniformLocation(id,"u_alphaTest");
    p.minification=gl.GetUniformLocation(id,"u_minification");
    p.texturing=gl.GetUniformLocation(id,"u_texturing");
    p.clampTopLeft=gl.GetUniformLocation(id,"u_clampTopLeft");
    p.lodScale=gl.GetUniformLocation(id,"u_lodScale");p.lodK=gl.GetUniformLocation(id,"u_lodK");
    p.qScale=gl.GetUniformLocation(id,"u_qScale");
    p.valid=true;
    gl.UseProgram(id);
    gl.Uniform1i(p.image,0);gl.Uniform1i(p.magnified,1);gl.Uniform1i(p.ui,2);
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
        auto& resolved=ResolveTexture(s,*draw.texture,!clamp);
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

bool IsPostProcessKind(EcstasyDrawKind kind)
{
    return kind==EcstasyDrawKind::FogPass || kind==EcstasyDrawKind::FocusMaskPass ||
        kind==EcstasyDrawKind::DepthOfFieldPass || kind==EcstasyDrawKind::BlackAndWhitePass ||
        kind==EcstasyDrawKind::DestinationFilterPass;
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

    EnsureProgram(s);
    EnsureBuffers(s);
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
    if(s.linearSampler)gl.DeleteSamplers(1,&s.linearSampler);
    if(s.program.id)gl.DeleteProgram(s.program.id);
    if(s.vbo)gl.DeleteBuffers(1,&s.vbo);
    if(s.ibo)gl.DeleteBuffers(1,&s.ibo);
    if(s.vao)gl.DeleteVertexArrays(1,&s.vao);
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
    s.statistics=EcstasyFrameStatistics{};
    EnsureScene(s);
    if(s.previousNeeded && !s.scene.previous.fbo)
        CreateColorTarget(s,s.scene.previous,s.width,s.height,false);

    EnsureProgram(s);
    EnsureBuffers(s);
    gl.UseProgram(s.program.id);
    gl.BindVertexArray(s.vao);
    gl.Enable(GL_DEPTH_TEST);
    gl.DepthFunc(GL_LEQUAL);

    // Offscreen targets are cleared the first time a frame draws into them,
    // exactly like the Vulkan passes that begin with a clear.
    std::vector<int> clearedTargets;
    if(s.scene.complete)ClearTarget(s,s.scene.fbo);

    for(const auto& draw:frame.Commands()) {
        if(IsPostProcessKind(draw.kind)) {
            const auto index=static_cast<std::size_t>(draw.kind);
            if(index<std::size(s.warnedUnsupported) && !s.warnedUnsupported[index]) {
                s.warnedUnsupported[index]=true;
                std::fprintf(stderr,"[OpenGL] post-process pass kind %zu is not implemented yet\n",index);
            }
            continue;
        }
        if(!draw.target)continue;

        unsigned int fbo{};std::uint32_t targetWidth{},targetHeight{};
        BindSceneOrTarget(s,draw,fbo,targetWidth,targetHeight);
        if(!fbo || !targetWidth || !targetHeight)continue;

        const auto prep=EcstasyPrepareNativeDraw(frame,draw,targetWidth,targetHeight,
            s.logicalWidth,s.logicalHeight);
        if(!prep.valid)continue;

        if(draw.target->id>=7 &&
           std::find(clearedTargets.begin(),clearedTargets.end(),draw.target->id)==clearedTargets.end()) {
            clearedTargets.push_back(draw.target->id);
            ClearTarget(s,fbo);
        }
        gl.BindFramebuffer(GL_FRAMEBUFFER,fbo);

        const bool clamp=(draw.nativeRenderEggState&EcstasyRenderEggClampTopLeft)!=0 &&
            !draw.sampledTarget && draw.kind!=EcstasyDrawKind::ScreenFilterPolygon &&
            draw.kind!=EcstasyDrawKind::RenderTargetStrip;
        bool textured=false;
        if(!BindDrawImage(s,draw,clamp,textured))continue;

        // Raster state. Viewport and scissor keep the top-left origin used by
        // the shared transform; see the file header.
        const int vx=static_cast<int>(prep.viewport[0]),vy=static_cast<int>(prep.viewport[1]);
        const int vw=static_cast<int>(prep.viewport[2]),vh=static_cast<int>(prep.viewport[3]);
        if(vw<=0 || vh<=0)continue;
        gl.Viewport(vx,vy,vw,vh);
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

        if(prep.depth)gl.Enable(GL_DEPTH_TEST);else gl.Disable(GL_DEPTH_TEST);
        gl.DepthMask(prep.depthWrite ? 1:0);

        const bool solid=draw.kind==EcstasyDrawKind::SolidStrip ||
            draw.kind==EcstasyDrawKind::SolidReflectionStrip || draw.kind==EcstasyDrawKind::SolidSpecularStrip;
        const bool untextured=solid && (draw.nativeRenderEggState&EcstasyRenderEggTexturing)==0;
        int minification=static_cast<int>(prep.minification);
        if(!draw.sampledTarget && draw.kind!=EcstasyDrawKind::FlailerPolygon &&
           s.textureFilter!=EcstasyTextureFilter::Authored)minification=-2;
        auto& p=s.program;
        gl.Uniform1i(p.textureFunction,prep.textureFunction);
        gl.Uniform1i(p.alphaTest,prep.alphaTest);
        gl.Uniform1i(p.minification,minification);
        gl.Uniform1i(p.texturing,untextured ? 0:1);
        gl.Uniform1i(p.clampTopLeft,clamp ? 1:0);
        gl.Uniform1f(p.lodScale,prep.lodScale);
        gl.Uniform1f(p.lodK,prep.lodK);
        gl.Uniform1f(p.qScale,draw.kind==EcstasyDrawKind::FlailerPolygon ? 0.0f:prep.textureQScale);

        gl.BindBuffer(GL_ARRAY_BUFFER,s.vbo);
        gl.BufferData(GL_ARRAY_BUFFER,static_cast<long long>(prep.vertices.size()*sizeof(EcstasyNativeVertex)),
            prep.vertices.data(),GL_STREAM_DRAW);
        gl.BufferData(GL_ELEMENT_ARRAY_BUFFER,static_cast<long long>(prep.indices.size()*sizeof(std::uint32_t)),
            prep.indices.data(),GL_STREAM_DRAW);
        gl.DrawElements(GL_TRIANGLES,static_cast<int>(prep.indices.size()),GL_UNSIGNED_INT,nullptr);
        ++s.statistics.drawBatches;
        if(draw.kind==EcstasyDrawKind::ParticleGroup && draw.particleGroup)
            s.statistics.particles+=draw.particleGroup->size();
    }
    CheckError(s,"scene draws");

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
    gl.BindFramebuffer(GL_READ_FRAMEBUFFER,s.scene.resolved.fbo);
    gl.BindFramebuffer(GL_DRAW_FRAMEBUFFER,0);
    gl.ColorMask(1,1,1,1);
    gl.ClearColor(0.0f,0.0f,0.0f,1.0f);
    gl.Clear(GL_COLOR_BUFFER_BIT);
    gl.BlitFramebuffer(0,0,w,h,0,h,w,0,GL_COLOR_BUFFER_BIT,s.sharpScaling ? GL_NEAREST:GL_LINEAR);
    gl.BindFramebuffer(GL_FRAMEBUFFER,0);
    CheckError(s,"present");

    if(s.swapBuffers)s.swapBuffers(s.nativeWindow);
    if((s.frameNumber&255u)==0)SweepTextures(s);

    s.statistics.submittedFrame=s.frameNumber;
    s.statistics.completedGpuFrame=s.frameNumber;
    s.statistics.presentationTarget=true;
    s.statistics.presentAccepted=true;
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
    // The scene is rebuilt lazily on the next Render.
    storage_->width=width;
    storage_->height=height;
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
