// OpenGL backend for Ecstasy: 3.3 core, or desktop 3.1 with fallbacks.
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
#include "ecstasogl_smaa.hpp"
#include "third_party/smaa/AreaTex.h"
#include "third_party/smaa/SearchTex.h"
#include "ecstasynative.hpp"
#include <GL/glcorearb.h>
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <stdexcept>
#include <map>
#include <string>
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
    void (*TexParameterf)(unsigned int,unsigned int,float){};
    void (*SamplerParameterf)(unsigned int,unsigned int,float){};
    unsigned int (*CreateProgram)(){};
    void (*DeleteProgram)(unsigned int){};
    unsigned int (*CreateShader)(unsigned int){};
    void (*DeleteShader)(unsigned int){};
    void (*ShaderSource)(unsigned int,int,const char*const*,const int*){};
    void (*CompileShader)(unsigned int){};
    void (*AttachShader)(unsigned int,unsigned int){};
    void (*BindAttribLocation)(unsigned int,unsigned int,const char*){};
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
    void (*Uniform2f)(int,float,float){};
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
    void (*DrawElementsBaseVertex)(unsigned int,int,unsigned int,const void*,int){};
    void (*DrawArrays)(unsigned int,int,int){};
    void (*Finish)(){};
    void (*DepthRange)(double,double){};
    void (*ClipControl)(unsigned int,unsigned int){};
    void *(*MapBuffer)(unsigned int,unsigned int){};
    unsigned char (*UnmapBuffer)(unsigned int){};
    void (*GenQueries)(int,unsigned int*){};
    void (*DeleteQueries)(int,const unsigned int*){};
    void (*BeginQuery)(unsigned int,unsigned int){};
    void (*EndQuery)(unsigned int){};
    void (*GetQueryObjectiv)(unsigned int,unsigned int,int*){};
    void (*GetQueryObjectui64v)(unsigned int,unsigned int,unsigned long long*){};
    void (*QueryCounter)(unsigned int,unsigned int){};
    void* (*FenceSync)(unsigned int,unsigned int){};
    unsigned int (*ClientWaitSync)(void*,unsigned int,std::uint64_t){};
    void (*DeleteSync)(void*){};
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
        bind(GenSamplers,"glGenSamplers",false);bind(DeleteSamplers,"glDeleteSamplers",false);bind(BindSampler,"glBindSampler",false);
        bind(SamplerParameteri,"glSamplerParameteri",false);bind(SamplerParameterf,"glSamplerParameterf",false);bind(TexParameterf,"glTexParameterf");
        bind(CreateProgram,"glCreateProgram");bind(DeleteProgram,"glDeleteProgram");
        bind(CreateShader,"glCreateShader");bind(DeleteShader,"glDeleteShader");bind(ShaderSource,"glShaderSource");
        bind(CompileShader,"glCompileShader");bind(AttachShader,"glAttachShader");bind(BindAttribLocation,"glBindAttribLocation");bind(LinkProgram,"glLinkProgram");
        bind(UseProgram,"glUseProgram");bind(GetShaderiv,"glGetShaderiv");bind(GetShaderInfoLog,"glGetShaderInfoLog");
        bind(GetProgramiv,"glGetProgramiv");bind(GetProgramInfoLog,"glGetProgramInfoLog");
        bind(GetUniformLocation,"glGetUniformLocation");bind(Uniform1i,"glUniform1i");bind(Uniform1f,"glUniform1f");
        bind(Uniform4f,"glUniform4f");
        bind(Uniform2f,"glUniform2f");
        bind(GenVertexArrays,"glGenVertexArrays");bind(DeleteVertexArrays,"glDeleteVertexArrays");
        bind(BindVertexArray,"glBindVertexArray");bind(GenBuffers,"glGenBuffers");bind(DeleteBuffers,"glDeleteBuffers");
        bind(BindBuffer,"glBindBuffer");bind(BufferData,"glBufferData");
        bind(VertexAttribPointer,"glVertexAttribPointer");bind(EnableVertexAttribArray,"glEnableVertexAttribArray");
        bind(DrawElements,"glDrawElements");bind(DrawElementsBaseVertex,"glDrawElementsBaseVertex",false); // GL 3.2 / ARB_draw_elements_base_vertex, optional
        bind(DrawArrays,"glDrawArrays");bind(Finish,"glFinish");bind(DepthRange,"glDepthRange");bind(ClipControl,"glClipControl",false);bind(MapBuffer,"glMapBuffer");bind(UnmapBuffer,"glUnmapBuffer");
        bind(GenQueries,"glGenQueries");bind(DeleteQueries,"glDeleteQueries");bind(BeginQuery,"glBeginQuery");
        bind(EndQuery,"glEndQuery");bind(GetQueryObjectiv,"glGetQueryObjectiv");
        bind(GetQueryObjectui64v,"glGetQueryObjectui64v",false);bind(QueryCounter,"glQueryCounter",false);bind(FenceSync,"glFenceSync",false);bind(ClientWaitSync,"glClientWaitSync",false);bind(DeleteSync,"glDeleteSync",false);bind(GetError,"glGetError");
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
    GlColorTarget smaaEdges,smaaWeights,smaaOutput; // SMAA passes (SmaaHigh/SmaaUltra)
    int samples{};
    std::uint32_t width{},height{};
    bool complete{};
};

// Optional half-resolution layer for large translucent particle runs
// (HP2_GL_PARTICLE_SCALE=0.5). The layer holds premultiplied colour and
// coverage, so it composes over the scene with one (ONE, 1-SRC_ALPHA) blend.
struct GlParticleLayer {
    // Half-resolution target; one framebuffer/depth per source (0 scene, 1 rear-view
    // target 7) sharing a single colour texture.
    unsigned int fbo[2]{},colorTexture{},depthRenderbuffer[2]{};
    unsigned int fullDepthTexture{},fullDepthFbo{};        // resolved copy of the scene depth
    unsigned int depthProgram{},compositeProgram{},emptyVao{};
    int depthSampler{-1},layerSampler{-1},inverseSize{-1},uvMax{-1},depthStep{-1};
    std::uint32_t width{},height{};
    bool programsTried{},failed{};
    bool active{};        // a run is being drawn into the layer
    bool depthDirty[2]{true,true};// source depth changed since the layer depth was built
    int source{};         // source of the active run
    unsigned int srcFbo{};// framebuffer the active run composites onto
    std::uint32_t srcWidth{},srcHeight{};
    int divisor{2};       // 2: half resolution, 4: quarter (sub-rectangle of the same texture)
    int depthDivisor[2]{};// divisor the layer depth was last built for
    int bounds[4]{};      // union of the run's scissors (x0,y0,x1,y1), full resolution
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
    bool zeroToOne{};
    // glDrawElementsBaseVertex is missing on plain GL 3.1; indices are rebased on the CPU then.
    bool baseVertex{};
    bool textureSwizzle{}; // GL 3.3 / ARB_texture_swizzle; else alpha of target 14 is kept at 1 by a colour mask
    // GL 3.3 / ARB_sampler_objects. Without them a "sampler" is an index into
    // softSamplers and its state is written into the texture's own parameters.
    bool samplerObjects{};
    struct SoftSampler {unsigned int minFilter{},magFilter{};bool repeatS{},repeatT{};float maxLod{},anisotropy{};};
    std::vector<SoftSampler> softSamplers;
    std::vector<unsigned int> softSamplerFree;
    std::unordered_map<unsigned int,std::pair<unsigned int,unsigned int>> softApplied; // texture -> (min,mag) sampler
    std::uint64_t softEpoch{~0ull};
    bool timerQuery{}; // GL 3.3 / ARB_timer_query
    int glVersion{};   // major*10+minor
    GlParticleLayer particle;
    bool particleHalf{true}; // large particle runs at reduced resolution; HP2_GL_PARTICLE_SCALE=0 disables
    double particleMinArea{3.0}; // screens of particles that justify a layer run
    double particleQuarterArea{120.0}; // HP2_GL_PARTICLE_QUARTER_AREA: runs this large use quarter resolution (0 = off)
    // Rear-view target 7 (HP2_GL_PARTICLE_MIRROR=0 disables): areas are in screens of that
    // small target, whose fixed layer cost is far lower than the scene's.
    bool diagTiny{}; // HP2_GL_DIAG=tiny: scene draws clipped to 32x32 px (removes fill, keeps vertex work)
    bool diagTinySolid{}; // HP2_GL_DIAG=tiny-solid: only solid draws clipped, so world/HUD stay visible
    unsigned mirrorEvery{1}; // HP2_GL_MIRROR_EVERY=N: redraw the rear-view target every Nth frame
    unsigned envEvery{1}; // HP2_GL_ENV_EVERY=N: redraw environment targets 8..14 every Nth frame
    bool diagOrder{}; // HP2_GL_DIAG=order: print the target run sequence of one frame per window
    std::vector<std::pair<int,int>> orderRuns;
    bool diagWhite{}; // HP2_GL_DIAG=white: scene draws sample a 1x1 texture (isolates texture cost)
    bool mergeDraws{true}; // HP2_GL_MERGE=0: one glDraw per prepared draw, as before
    bool particleMirror{true};
    double particleMirrorMinArea{8.0};     // HP2_GL_PARTICLE_MIRROR_MIN_AREA
    double particleMirrorQuarterArea{60.0};// HP2_GL_PARTICLE_MIRROR_QUARTER_AREA (0 = off)
    bool legacy{}; // HP2_GL_LEGACY: pretend only GL 3.1 core features exist
    // GLSL #version line: 330 core on GL >= 3.3, 140 on GL 3.1/3.2.
    const char* glslVersion{"#version 330 core\n"};
    void* nativeWindow{};
    void* context{};
    void (*makeCurrent)(void* window,void* context){};
    void (*swapBuffers)(void* window){};
    void (*setSwapInterval)(void* window,int interval){};
    void (*getDrawableSize)(void* window,int* width,int* height){};
    void* (*getProcAddress)(const char* name){};
    void (*destroyContext)(void* context){};
    GLProcs gl{};
    bool ready{};
    bool debug{};
    bool sceneProfile{}; // HP2_GL_SCENE_PROFILE=1: per-kind/target GPU draw breakdown
    unsigned skipPasses{}; // HP2_GL_SKIP bitmask, bisecting aid
    unsigned int errorsLogged{};
    std::uint64_t frameNumber{};
    bool previousNeeded{};

    GlProgram program{};
    unsigned int linearSampler{};   // post-process and fallback sampling
    unsigned int targetSampler{};   // render-target sampling (nearest when Authored, like Vulkan)
    GlColorTarget environmentHistory; // target 14 before this frame updated it
    bool environmentHistoryValid{};
    GlTexture white{};
    bool sceneHasImage{}; // resolved image holds a completed frame
    struct SmaaState {
        unsigned int program[3]{};
        int rt[3]{},threshold[3]{},steps[3]{},diag[3]{},corner[3]{};
        unsigned int area{},search{},emptyVao{};
        bool failed{};
    } smaa{};
    unsigned int paletteTexture{};  // 256x1 RGBA32F fog/focus palette

    std::unordered_map<GlTextureKey,GlTexture,GlTextureKeyHash> textures{};
    std::unordered_map<int,GlColorTarget> targets{};
    GlScene scene{};

    unsigned int vao{},vbo{};
    // Vertices and indices share one streaming buffer: a single glBufferData
    // per draw costs far less than two on this driver. Indices are uploaded
    // after the vertex block and addressed with a byte offset.
    std::vector<std::uint8_t> geometryScratch;

    // Shadow of the GL state the scene loop owns. Post-process passes and
    // target creation invalidate it, so it is only ever used to skip calls
    // that provably match the current driver state.
    struct GlDrawStateCache {
        bool fboValid{};
        unsigned int framebuffer{};
        bool viewportValid{};
        int viewport[4]{};
        bool depthRangeValid{};
        double depthRange[2]{};
        bool scissorValid{};
        bool scissorEnabled{};
        int scissor[4]{};
        bool blendValid{};
        bool blendEnabled{};
        unsigned int blendEquation{},blendSource{},blendDestination{};
        float blendConstant{};
        bool depthValid{};
        bool depthTest{},depthWrite{};
        bool vaoValid{};
        unsigned int boundVao{};
        std::uint64_t textureEpoch{};
        bool activeUnitValid{};
        unsigned int activeUnit{};
        bool textureValid[3]{};
        unsigned int textures[3]{};
        bool samplerValid[3]{};
        unsigned int samplers[3]{};
    };
    GlDrawStateCache drawState{};
    // Shadow of the scene program's uniform values. Post-process passes set
    // the same locations directly, so this is invalidated with drawState.
    struct GlUniformCache {
        bool valid{};
        int textureFunction{},alphaTest{},minification{},texturing{};
        int showcaseBlend{},linearColor{},clampTopLeft{};
        float lodScale{},lodK{},qScale{};
        float glyphBounds[4]{};
    };
    GlUniformCache uniformCache{};
    // Scene fragment-shader variants (texture/alpha-test/minification class);
    // each has its own locations and uniform shadow. The uber program above
    // keeps serving post-process functions.
    static constexpr int kSceneVariants=16;
    GlProgram sceneProgram[kSceneVariants]{};
    GlUniformCache sceneCache[kSceneVariants]{};
    unsigned int activeProgram{};
    int depthCopyRect[4]{}; // region of scene.depthCopyTexture valid this frame
    // Bumped whenever a texture/sampler is created or destroyed, which also
    // rebinds units underneath the draw loop.
    std::uint64_t textureEpoch{};

    std::array<std::uint32_t,2> sourceExtent{512u,448u}; // PAL display size of the current frame
    // Sun-depth tiles are read back through pixel-pack buffers and published
    // one frame later, like Vulkan's fence-gated readback.
    struct DepthReadback {
        EcstasyDepthTransfer request;
        int left{},top{},width{},height{};
        double scaleX{},scaleY{},translationX{},translationY{};
        unsigned int buffer{};
        void* fence{}; // signalled once the pack-buffer copy finished on the GPU
        std::uint64_t frame{};
        float SampleX(int index) const {
            const float source=static_cast<float>(static_cast<std::int64_t>(request.x)+index)+0.5f;
            return static_cast<float>((static_cast<float>(request.targetLeft)+source*request.nativeSampleScale)*
                scaleX+translationX);
        }
        float SampleY(int index) const {
            const float source=static_cast<float>(static_cast<std::int64_t>(request.y)+index)+0.5f;
            return static_cast<float>((static_cast<float>(request.targetTop)+source*request.nativeSampleScale)*
                scaleY+translationY);
        }
    };
    std::vector<DepthReadback> depthReadbacks;
    std::vector<unsigned int> freeDepthBuffers;
    EcstasyVulkanFrameStatistics statistics{};
    // HP2_GL_DEBUG telemetry. Counts the exact GL work issued by the scene
    // loop so the submit/gather split can be attributed per draw.
    // kind*16 + target (0 = scene, 7..14 = offscreen target); 191 is the
    // frame boundary and is never printed.
    static constexpr unsigned kSceneCategoryCount=200,kSceneCategoryEnd=191,
        kCategoryParticleSetup=192,kCategoryParticleComposite=193;
    struct GlFrameProfile {
        unsigned draws{}, fboBinds{}, textureBinds{}, samplerBinds{};
        unsigned uniformCalls{}, stateCalls{}, bufferUploads{};
        std::uint64_t uploadBytes{};
        std::uint64_t categoryDraws[kSceneCategoryCount]{};
        double drawSubmitMs{};
        // Section breakdown of the draw loop (HP2_GL_DEBUG only).
        double textureMs{}, stateMs{}, uploadMs{}, drawCallMs{};
        // Particle quad area (each quad clamped to the screen) in screen areas;
        // 1.0 means the particles alone cover the whole screen once.
        double particleOverdraw{};
        unsigned particleQuads{};
        // Draws whose blend reads destination alpha.
        unsigned dstAlphaBlends{};
        unsigned particleRuns{},particleHalfDraws{},particleDepthPasses{};
        unsigned long long triangles{}; // triangles submitted (all targets)
        unsigned mergedDraws{}; // draws folded into the previous one (same GL state)
        double particleHalfArea{},particleQuarterArea{};
        double particleSkipArea[7]{}; // 1 target, 2 depth write, 3 texture fn, 4 blend, 5 rect, 6 small run
    };
    struct GlProfileWindow {
        std::uint64_t frames{};
        GlFrameProfile total{};
    };
    GlFrameProfile profile{};
    std::map<std::uint32_t,double> particleSkipBlend; // blend word -> overdraw kept at full resolution (window)
    GlProfileWindow profileWindow{};
    // Offscreen target usage per profile window (index = target id, 7..15).
    struct TargetUsage {
        std::uint64_t frames{},draws{};
        int width{},height{};
        unsigned sizeChanges{};
    } targetUsage[16]{};
    // GPU stage timestamps (HP2_GL_DEBUG only): marks[slot][i] is the GPU time
    // at which the stage named labels[slot][i] finished.
    struct GpuMarks {
        static constexpr unsigned kSlots=3,kMax=32;
        unsigned int queries[kSlots][kMax]{};
        const char* labels[kSlots][kMax]{};
        unsigned count[kSlots]{};
        std::uint64_t frame[kSlots]{};
        bool pending[kSlots]{};
        bool created{};
        std::uint64_t windowFrames{};
        std::map<std::string,double> window;
    } marks;
    // GPU timestamps at draw-category changes (HP2_GL_SCENE_PROFILE only).
    // Consecutive draws of the same kind/target share one mark.
    struct GpuCategoryMarks {
        static constexpr unsigned kSlots=3,kMax=8192;
        unsigned int queries[kSlots][kMax]{};
        unsigned short categories[kSlots][kMax]{};
        unsigned count[kSlots]{};
        std::uint64_t frame[kSlots]{};
        bool pending[kSlots]{};
        bool created{};
        int last[kSlots]{-1,-1,-1};
        double window[kSceneCategoryCount]{};
        std::uint64_t windowFrames{};
    } categoryMarks;
    // GL_TIME_ELAPSED queries, double buffered so reading never stalls.
    unsigned int timerQueries[2]{};
    std::uint64_t timerFrames[2]{};
    bool timerPending[2]{};
    bool warnedUnsupported[17]{};
};

namespace {

using Storage=EcstasyOpenGLDevice::Storage;

// Forget everything after any code path that touches GL state directly
// (post-process passes, target creation, clear, present). The next draw
// reissues the calls instead of trusting a stale shadow.
void InvalidateDrawState(Storage& s)
{
    const auto epoch=s.textureEpoch;
    s.drawState=Storage::GlDrawStateCache{};
    s.drawState.textureEpoch=epoch;
    // Post-process passes and target creation write the shared program's
    // uniforms directly, so their values are no longer known either.
    s.uniformCache=Storage::GlUniformCache{};
    for(auto& cache:s.sceneCache)cache=Storage::GlUniformCache{};
    s.activeProgram=0;
}

void ApplyCachedFramebuffer(Storage& s,unsigned int fbo)
{
    auto& cache=s.drawState;
    if(!cache.fboValid || cache.framebuffer!=fbo) {
        s.gl.BindFramebuffer(GL_FRAMEBUFFER,fbo);
        cache.fboValid=true;cache.framebuffer=fbo;
        ++s.profile.fboBinds;
    }
}

void ApplyCachedViewport(Storage& s,int x,int y,int width,int height)
{
    auto& cache=s.drawState;
    if(!cache.viewportValid || cache.viewport[0]!=x || cache.viewport[1]!=y ||
       cache.viewport[2]!=width || cache.viewport[3]!=height) {
        s.gl.Viewport(x,y,width,height);
        cache.viewportValid=true;
        cache.viewport[0]=x;cache.viewport[1]=y;
        cache.viewport[2]=width;cache.viewport[3]=height;
        ++s.profile.stateCalls;
    }
}

void ApplyCachedDepthRange(Storage& s,double nearPlane,double farPlane)
{
    auto& cache=s.drawState;
    if(!cache.depthRangeValid || cache.depthRange[0]!=nearPlane ||
       cache.depthRange[1]!=farPlane) {
        s.gl.DepthRange(nearPlane,farPlane);
        cache.depthRangeValid=true;
        cache.depthRange[0]=nearPlane;cache.depthRange[1]=farPlane;
        ++s.profile.stateCalls;
    }
}

void ApplyCachedScissor(Storage& s,const int* rectangle)
{
    auto& cache=s.drawState;
    if(cache.scissorValid && cache.scissorEnabled &&
       cache.scissor[0]==rectangle[0] && cache.scissor[1]==rectangle[1] &&
       cache.scissor[2]==rectangle[2] && cache.scissor[3]==rectangle[3]) return;
    if(!cache.scissorValid || !cache.scissorEnabled) {
        s.gl.Enable(GL_SCISSOR_TEST);
        cache.scissorEnabled=true;
        ++s.profile.stateCalls;
    }
    s.gl.Scissor(rectangle[0],rectangle[1],rectangle[2],rectangle[3]);
    cache.scissorValid=true;
    cache.scissor[0]=rectangle[0];cache.scissor[1]=rectangle[1];
    cache.scissor[2]=rectangle[2];cache.scissor[3]=rectangle[3];
    ++s.profile.stateCalls;
}

void ApplyCachedBlend(Storage& s,const GlBlendState& blend,float constant)
{
    auto& cache=s.drawState;
    const bool same=cache.blendValid && cache.blendEnabled==blend.enable &&
        (!blend.enable || (cache.blendEquation==blend.equation &&
         cache.blendSource==blend.source && cache.blendDestination==blend.destination &&
         cache.blendConstant==constant));
    if(same) return;
    if(blend.enable) {
        s.gl.Enable(GL_BLEND);
        s.gl.BlendEquationSeparate(blend.equation,GL_FUNC_ADD);
        s.gl.BlendFuncSeparate(blend.source,blend.destination,GL_ONE,GL_ZERO);
        s.gl.BlendColor(constant,constant,constant,constant);
        s.profile.stateCalls+=4;
    } else {
        s.gl.Disable(GL_BLEND);
        ++s.profile.stateCalls;
    }
    cache.blendValid=true;cache.blendEnabled=blend.enable;
    cache.blendEquation=blend.equation;cache.blendSource=blend.source;
    cache.blendDestination=blend.destination;cache.blendConstant=constant;
}

void ApplyCachedDepth(Storage& s,bool test,bool write)
{
    auto& cache=s.drawState;
    if(cache.depthValid && cache.depthTest==test && cache.depthWrite==write)return;
    if(!cache.depthValid || cache.depthTest!=test) {
        if(test)s.gl.Enable(GL_DEPTH_TEST);else s.gl.Disable(GL_DEPTH_TEST);
        cache.depthTest=test;
        ++s.profile.stateCalls;
    }
    if(!cache.depthValid || cache.depthWrite!=write) {
        s.gl.DepthMask(write ? 1:0);
        cache.depthWrite=write;
        ++s.profile.stateCalls;
    }
    cache.depthValid=true;
}

void ApplyCachedVao(Storage& s,unsigned int vao)
{
    auto& cache=s.drawState;
    if(!cache.vaoValid || cache.boundVao!=vao) {
        s.gl.BindVertexArray(vao);
        cache.vaoValid=true;cache.boundVao=vao;
        ++s.profile.stateCalls;
    }
}

void ApplyCachedTexture(Storage& s,unsigned int unit,unsigned int texture,unsigned int sampler)
{
    auto& cache=s.drawState;
    if(!cache.textureValid[unit] || cache.textures[unit]!=texture) {
        if(!cache.activeUnitValid || cache.activeUnit!=unit) {
            s.gl.ActiveTexture(GL_TEXTURE0+unit);
            cache.activeUnitValid=true;cache.activeUnit=unit;
            ++s.profile.stateCalls;
        }
        s.gl.BindTexture(GL_TEXTURE_2D,texture);
        cache.textureValid[unit]=true;cache.textures[unit]=texture;
        ++s.profile.textureBinds;
    }
    if(s.samplerObjects && (!cache.samplerValid[unit] || cache.samplers[unit]!=sampler)) {
        s.gl.BindSampler(unit,sampler);
        cache.samplerValid[unit]=true;cache.samplers[unit]=sampler;
        ++s.profile.samplerBinds;
    }
}

// Skip uniform uploads whose value already matches what the driver has. The
// cache is only trusted once a full set was issued after the last invalidation.
void ApplyCachedUniform1i(Storage& s,const Storage::GlUniformCache& cache,int location,int& cached,int value)
{
    if(location<0)return;
    if(cache.valid && cached==value)return;
    s.gl.Uniform1i(location,value);
    cached=value;
    ++s.profile.uniformCalls;
}

void ApplyCachedUniform1f(Storage& s,const Storage::GlUniformCache& cache,int location,float& cached,float value)
{
    if(location<0)return;
    if(cache.valid && cached==value)return;
    s.gl.Uniform1f(location,value);
    cached=value;
    ++s.profile.uniformCalls;
}

void ApplyCachedUniform4f(Storage& s,const Storage::GlUniformCache& cache,int location,float (&cached)[4],const float value[4])
{
    if(location<0)return;
    if(cache.valid && cached[0]==value[0] && cached[1]==value[1] &&
       cached[2]==value[2] && cached[3]==value[3])return;
    s.gl.Uniform4f(location,value[0],value[1],value[2],value[3]);
    for(int i=0;i<4;++i)cached[i]=value[i];
    ++s.profile.uniformCalls;
}

void CheckError(Storage& s,const char* where)
{
    if(!s.debug)return;
    for(unsigned int error=s.gl.GetError();error;error=s.gl.GetError()) {
        if(s.errorsLogged++<64)std::fprintf(stderr,"[OpenGL] error 0x%04x after %s\n",error,where);
    }
}

unsigned int CompileStage(GLProcs& gl,unsigned int type,const char* const* sources,int count)
{
    const auto shader=gl.CreateShader(type);
    gl.ShaderSource(shader,count,sources,nullptr);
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

// Builds one program from the shared vertex shader and the fragment shader
// with the given #define block. Returns false (and logs) on failure.
bool BuildProgram(Storage& s,const char* defines,GlProgram& p)
{
    GLProcs& gl=s.gl;
    const char* vertexSource[]={s.glslVersion,opengl::glVertexShader};
    const char* fragmentSource[]={s.glslVersion,defines,opengl::glFragmentShader};
    const auto vertex=CompileStage(gl,GL_VERTEX_SHADER,vertexSource,2);
    const auto fragment=CompileStage(gl,GL_FRAGMENT_SHADER,fragmentSource,3);
    if(!vertex || !fragment) {
        if(vertex)gl.DeleteShader(vertex);
        if(fragment)gl.DeleteShader(fragment);
        return false;
    }
    const auto id=gl.CreateProgram();
    gl.AttachShader(id,vertex);gl.AttachShader(id,fragment);
    gl.BindAttribLocation(id,0,"vertexPosition");
    gl.BindAttribLocation(id,1,"vertexTexture");
    gl.BindAttribLocation(id,2,"vertexColor");
    gl.LinkProgram(id);
    gl.DeleteShader(vertex);gl.DeleteShader(fragment);
    int ok=0;gl.GetProgramiv(id,GL_LINK_STATUS,&ok);
    if(!ok) {
        char log[2048]{};int length=0;
        gl.GetProgramInfoLog(id,sizeof(log)-1,&length,log);
        std::fprintf(stderr,"[OpenGL] program link error: %.*s\n",length,log);
        gl.DeleteProgram(id);
        return false;
    }
    p=GlProgram{};
    p.id=id;
    // Vulkan clip depth is [0,1]; with ARB_clip_control the shader passes z
    // through untouched, otherwise z is remapped to GL's [-w,w] (loses float
    // precision near 0, which matters for the near-projection shadow strips).
    gl.UseProgram(id);
    s.activeProgram=0;
    gl.Uniform1f(gl.GetUniformLocation(id,"u_zRemap"),s.zeroToOne ? 0.0f:1.0f);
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
    // Unused samplers are optimised out of the variants (location -1 is ignored).
    gl.Uniform1i(p.image,0);gl.Uniform1i(p.magnified,1);gl.Uniform1i(p.ui,2);
    gl.Uniform1i(p.depthTexture,3);gl.Uniform1i(p.palette,4);
    return true;
}

// Overdraw estimate for a particle draw: shoelace area of every quad in clip
// space (the full viewport is 4 units^2), each capped at one screen.
template<class Vertices>
double ParticleQuadScreens(const Vertices& v,unsigned& quads)
{
    double total=0.0;
    quads=0;
    for(std::size_t q=0;q+3<v.size();q+=4) {
        const auto& a=v[q].position;const auto& b=v[q+1].position;
        const auto& c=v[q+2].position;const auto& d=v[q+3].position;
        // Vertex order is 0,1,2,3 with triangles (0,1,2) and (1,3,2).
        const double area=0.5*(std::fabs((b[0]-a[0])*(c[1]-a[1])-(c[0]-a[0])*(b[1]-a[1]))+
            std::fabs((d[0]-b[0])*(c[1]-b[1])-(c[0]-b[0])*(d[1]-b[1])));
        total+=std::min(area/4.0,1.0);
        ++quads;
    }
    return total;
}

// Variant index: textured? * alpha test? * minification class (0 authored
// LOD, 1 PC UI, 2 hardware LOD). Untextured draws ignore the class.
// `special` selects the general shader (linear colour, Q-scale, glyph bounds,
// top-left clamp, showcase blend); plain draws use the lean one.
int SceneVariantIndex(bool textured,bool alphaTest,int minification,bool special)
{
    int base;
    if(!textured)base=alphaTest ? 1:0;
    else {
        const int klass=minification==-1 ? 1:minification==-2 ? 2:0;
        base=2+(alphaTest ? 3:0)+klass;
    }
    return base+(special ? 8:0);
}

void EnsureProgram(Storage& s)
{
    if(s.program.valid)return;
    if(!BuildProgram(s,"\n",s.program))
        throw std::runtime_error("OpenGL backend: shader compilation failed");
    // Scene variants are an optimisation: any failure falls back to the uber
    // program for that draw.
    for(int i=0;i<Storage::kSceneVariants;++i) {
        const int base=i%8;
        const bool special=i>=8;
        const bool textured=base>=2;
        const bool alpha=textured ? (base-2)>=3 : (base&1)!=0;
        const int klass=textured ? (base-2)%3 : 0;
        std::string defines="#define SCENE_ONLY 1\n";
        if(!special)defines+="#define SCENE_PLAIN 1\n";
        if(!textured)defines+="#define NO_TEXTURE 1\n";
        else defines+=klass==1 ? "#define MIN_UI 1\n":klass==2 ? "#define MIN_GRAD 1\n":"#define MIN_LOD 1\n";
        if(alpha)defines+="#define ALPHA_TEST 1\n";
        BuildProgram(s,defines.c_str(),s.sceneProgram[i]);
    }
    s.gl.UseProgram(s.program.id);
    s.activeProgram=s.program.id;
}

void UseProgramCached(Storage& s,unsigned int id)
{
    if(s.activeProgram==id)return;
    s.gl.UseProgram(id);
    s.activeProgram=id;
}

unsigned int MakeSampler(Storage& s,bool linearTexel,int mipmap /*-1 none,0 nearest,1 linear*/,
    bool repeatS,bool repeatT,float maxLod,float anisotropy)
{
    GLProcs& gl=s.gl;
    unsigned int minFilter=linearTexel ? GL_LINEAR:GL_NEAREST;
    if(mipmap==0)minFilter=linearTexel ? GL_LINEAR_MIPMAP_NEAREST:GL_NEAREST_MIPMAP_NEAREST;
    else if(mipmap==1)minFilter=linearTexel ? GL_LINEAR_MIPMAP_LINEAR:GL_NEAREST_MIPMAP_LINEAR;
    if(!s.samplerObjects) {
        const Storage::SoftSampler soft{static_cast<unsigned int>(minFilter),static_cast<unsigned int>(linearTexel ? GL_LINEAR:GL_NEAREST),repeatS,repeatT,maxLod,anisotropy};
        if(!s.softSamplerFree.empty()) {
            const auto handle=s.softSamplerFree.back();s.softSamplerFree.pop_back();
            s.softSamplers[handle-1]=soft;
            return handle;
        }
        s.softSamplers.push_back(soft);
        return static_cast<unsigned int>(s.softSamplers.size());
    }
    unsigned int sampler{};
    gl.GenSamplers(1,&sampler);
    gl.SamplerParameteri(sampler,GL_TEXTURE_MIN_FILTER,static_cast<int>(minFilter));
    gl.SamplerParameteri(sampler,GL_TEXTURE_MAG_FILTER,linearTexel ? GL_LINEAR:GL_NEAREST);
    gl.SamplerParameteri(sampler,GL_TEXTURE_WRAP_S,repeatS ? GL_REPEAT:GL_CLAMP_TO_EDGE);
    gl.SamplerParameteri(sampler,GL_TEXTURE_WRAP_T,repeatT ? GL_REPEAT:GL_CLAMP_TO_EDGE);
    gl.SamplerParameterf(sampler,GL_TEXTURE_MIN_LOD,0.0f);
    gl.SamplerParameterf(sampler,GL_TEXTURE_MAX_LOD,maxLod);
    if(anisotropy>1.0f)gl.SamplerParameterf(sampler,kTextureMaxAnisotropy,anisotropy);
    return sampler;
}

void FreeSampler(Storage& s,unsigned int sampler)
{
    if(!sampler)return;
    if(s.samplerObjects)s.gl.DeleteSamplers(1,&sampler);
    else s.softSamplerFree.push_back(sampler);
}

// Without sampler objects: writes the sampler state into the texture bound to
// GL_TEXTURE_2D on the active unit. The minification side (filter, wrap, LOD,
// anisotropy) comes from `minSampler`, the magnification filter from
// `magSampler`. Repeated binds of the same pair are skipped; the cache is
// dropped whenever texture ids may have been recycled.
void ApplySoftSampler(Storage& s,unsigned int texture,unsigned int minSampler,unsigned int magSampler)
{
    if(s.samplerObjects || !minSampler || !magSampler)return;
    if(s.softEpoch!=s.textureEpoch) {s.softApplied.clear();s.softEpoch=s.textureEpoch;}
    auto& applied=s.softApplied[texture];
    if(applied.first==minSampler && applied.second==magSampler)return;
    applied={minSampler,magSampler};
    GLProcs& gl=s.gl;
    const auto& low=s.softSamplers[minSampler-1];
    const auto& high=s.softSamplers[magSampler-1];
    gl.TexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MIN_FILTER,static_cast<int>(low.minFilter));
    gl.TexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MAG_FILTER,static_cast<int>(high.magFilter));
    gl.TexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_S,low.repeatS ? GL_REPEAT:GL_CLAMP_TO_EDGE);
    gl.TexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_T,low.repeatT ? GL_REPEAT:GL_CLAMP_TO_EDGE);
    gl.TexParameterf(GL_TEXTURE_2D,GL_TEXTURE_MIN_LOD,0.0f);
    gl.TexParameterf(GL_TEXTURE_2D,GL_TEXTURE_MAX_LOD,low.maxLod);
    if(low.anisotropy>1.0f && s.maxAnisotropy>1.0f)gl.TexParameterf(GL_TEXTURE_2D,kTextureMaxAnisotropy,low.anisotropy);
}

// Sampler for a texture just bound on the active unit (see ApplySoftSampler).
void BindSamplerUnit(Storage& s,unsigned int unit,unsigned int texture,unsigned int sampler)
{
    if(s.samplerObjects)s.gl.BindSampler(unit,sampler);
    else ApplySoftSampler(s,texture,sampler,sampler);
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
        if(texture.valid && sampler)FreeSampler(s,sampler);
    texture=GlTexture{};
    ++s.textureEpoch; // ids may be reused; the draw-state shadow is stale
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
    ++s.textureEpoch; // a fresh upload rebinds unit 0 underneath the loop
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
        static int reported=0;
        if(reported++<8)std::fprintf(stderr,"[OpenGL] texture upload failed; drawing it as plain white\n");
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
    ++s.textureEpoch; // creates/binds a texture and an FBO mid-frame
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

// The mapped environment target samples with opaque alpha (PAL1086E8;
// Vulkan's reflectionSampleView swizzles A to ONE).
void SetOpaqueAlphaSwizzle(Storage& s,const GlColorTarget& target)
{
    if(!s.textureSwizzle)return; // renderPending keeps alpha at its cleared 1.0 instead
    s.gl.BindTexture(GL_TEXTURE_2D,target.colorTexture);
    s.gl.TexParameteri(GL_TEXTURE_2D,0x8E45,1); // GL_TEXTURE_SWIZZLE_A = GL_ONE
    s.gl.BindTexture(GL_TEXTURE_2D,0);
}

GlColorTarget& OffscreenTarget(Storage& s,int id,std::uint32_t width,std::uint32_t height)
{
    auto& target=s.targets[id];
    // Rear-view target 7 grows to native pixel density like Vulkan's mirror
    // presentation; its logical 256x64 camera and PAL polygon stay unchanged.
    if(id==7 && s.width && s.height) {
        int maximum=0;s.gl.GetIntegerv(GL_MAX_TEXTURE_SIZE,&maximum);
        const auto mirror=ecstasyNativeMirrorPresentation(s.width,s.height,
            s.sourceExtent[0],s.sourceExtent[1],s.width,s.height,
            static_cast<std::uint32_t>(std::max(maximum,256)));
        width=mirror.rasterWidth;height=mirror.rasterHeight;
    }
    if(!target.fbo || target.width!=width || target.height!=height) {
        CreateColorTarget(s,target,width,height,true);
        if(id==14)SetOpaqueAlphaSwizzle(s,target);
    }
    return target;
}

void DestroyParticleLayerTargets(Storage& s)
{
    GLProcs& gl=s.gl;
    auto& layer=s.particle;
    for(int i=0;i<2;++i) {
        if(layer.fbo[i])gl.DeleteFramebuffers(1,&layer.fbo[i]);
        if(layer.depthRenderbuffer[i])gl.DeleteRenderbuffers(1,&layer.depthRenderbuffer[i]);
        layer.fbo[i]=layer.depthRenderbuffer[i]=0;layer.depthDirty[i]=true;
    }
    if(layer.colorTexture)gl.DeleteTextures(1,&layer.colorTexture);
    if(layer.fullDepthFbo)gl.DeleteFramebuffers(1,&layer.fullDepthFbo);
    if(layer.fullDepthTexture)gl.DeleteTextures(1,&layer.fullDepthTexture);
    layer.colorTexture=layer.fullDepthFbo=layer.fullDepthTexture=0;
    layer.width=layer.height=0;layer.active=false;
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
    DestroyParticleLayerTargets(s);
    DestroyColorTarget(gl,scene.feedback);
    DestroyColorTarget(gl,scene.focusBlur);
    DestroyColorTarget(gl,scene.smaaEdges);
    DestroyColorTarget(gl,scene.smaaWeights);
    DestroyColorTarget(gl,scene.smaaOutput);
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

// Exact reduction of the GS ALPHA equation (A-B)*C+D, mirroring the Vulkan
// pipeline builder. Lanes: 0=source colour, 1=destination colour, 2=zero.
// Equations that need destination feedback fall back to plain blending.
GlBlendState DecodeBlend(std::uint32_t packed)
{
    const int a=static_cast<int>(packed&255u),b=static_cast<int>((packed>>8)&255u),
        c=static_cast<int>((packed>>16)&255u),d=static_cast<int>(packed>>24);
    GlBlendState fallback{true,GL_SRC_ALPHA,GL_ONE_MINUS_SRC_ALPHA,GL_FUNC_ADD};
    static int reported=0;
    const auto warn=[&] {
        if(reported++<8)std::fprintf(stderr,"[OpenGL] unsupported blend equation 0x%08x; using alpha blending\n",packed);
    };
    if(a>2 || b>2 || c>2 || d>2) {warn();return fallback;}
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
    if(unsupported || (sourceNegative && destinationNegative)) {warn();return fallback;}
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
    gl.BindVertexArray(s.vao);
    gl.BindBuffer(GL_ARRAY_BUFFER,s.vbo);
    gl.BindBuffer(GL_ELEMENT_ARRAY_BUFFER,s.vbo); // part of the VAO state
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
    unsigned int texture=s.white.id;
    unsigned int samplers[3]={s.linearSampler,s.linearSampler,s.linearSampler};
    textured=false;
    if(draw.sampledTarget) {
        for(auto& sampler:samplers)sampler=s.targetSampler;
        const int id=draw.sampledTarget->id>=7 ? draw.sampledTarget->id:0;
        if(id>=7) {
            const auto found=s.targets.find(id);
            if(found==s.targets.end() || !found->second.complete)return false;
            texture=found->second.colorTexture;
            // Reflections sample the environment as it was before this
            // frame's partial update (Vulkan's previousDescriptor).
            if(id==14 && draw.sampledPreviousFrame && s.environmentHistoryValid)
                texture=s.environmentHistory.colorTexture;
        } else {
            if(!s.scene.previous.colorTexture)return false;
            texture=s.scene.previous.colorTexture;
            s.previousNeeded=true;
        }
        textured=true;
    } else if(s.diagWhite && draw.texture) {
        textured=true;
    } else if(draw.texture) {
        auto& resolved=ResolveTexture(s,*draw.texture,!(clamp && RepeatsNonPowerOfTwo(*draw.texture)));
        texture=resolved.id;
        for(int i=0;i<3;++i)samplers[i]=resolved.samplers[i];
        textured=resolved.valid;
    }
    // Resolving a texture may upload and rebind unit 0, and newly created
    // targets score a fresh epoch too (they also rebind the FBO). Only trust
    // the shadow when none of that happened since the last bind.
    if(s.textureEpoch!=s.drawState.textureEpoch)InvalidateDrawState(s);
    for(unsigned int unit=0;unit<3;++unit)
        ApplyCachedTexture(s,unit,texture,samplers[unit]);
    if(!s.samplerObjects) {
        // All three shader samplers read the same texture object here; min from
        // the authored sampler, mag from the magnification one.
        auto& cache=s.drawState;
        if(!cache.activeUnitValid || cache.activeUnit!=0) {
            s.gl.ActiveTexture(GL_TEXTURE0);
            cache.activeUnitValid=true;cache.activeUnit=0;
        }
        ApplySoftSampler(s,texture,samplers[0],samplers[1]);
    }
    return true;
}

bool IsPostProcessKind(EcstasyDrawKind kind)
{
    return kind==EcstasyDrawKind::FogPass || kind==EcstasyDrawKind::FocusMaskPass ||
        kind==EcstasyDrawKind::DepthOfFieldPass || kind==EcstasyDrawKind::BlackAndWhitePass ||
        kind==EcstasyDrawKind::DestinationFilterPass;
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

    // The palette lookup only reads depth inside this pass's rectangle, so
    // copy just that region. A later pass outside the copied region falls
    // back to a full-image copy.
    const int cx0=static_cast<int>(std::floor(left)),cy0=static_cast<int>(std::floor(top));
    const int cx1=static_cast<int>(std::ceil(right)),cy1=static_cast<int>(std::ceil(bottom));
    auto& copied=s.depthCopyRect;
    const bool covered=copiedDepth && cx0>=copied[0] && cy0>=copied[1] && cx1<=copied[2] && cy1<=copied[3];
    if(!covered) {
        const bool full=copiedDepth; // second, uncovered rectangle: copy everything
        const int bx0=full ? 0:cx0,by0=full ? 0:cy0;
        const int bx1=full ? static_cast<int>(s.width):cx1,by1=full ? static_cast<int>(s.height):cy1;
        gl.BindFramebuffer(GL_READ_FRAMEBUFFER,s.scene.fbo);
        gl.BindFramebuffer(GL_DRAW_FRAMEBUFFER,s.scene.depthCopyFbo);
        gl.Disable(GL_SCISSOR_TEST); // blits honour the scissor test
        gl.BlitFramebuffer(bx0,by0,bx1,by1,bx0,by0,bx1,by1,GL_DEPTH_BUFFER_BIT,GL_NEAREST);
        copied[0]=bx0;copied[1]=by0;copied[2]=bx1;copied[3]=by1;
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
    BindSamplerUnit(s,4,s.paletteTexture,s.linearSampler);
    gl.PixelStorei(GL_UNPACK_ALIGNMENT,1);
    gl.TexImage2D(GL_TEXTURE_2D,0,GL_RGBA32F,256,1,0,GL_RGBA,GL_FLOAT,values.data());
    gl.ActiveTexture(GL_TEXTURE3);
    gl.BindTexture(GL_TEXTURE_2D,s.scene.depthCopyTexture);
    BindSamplerUnit(s,3,s.scene.depthCopyTexture,s.linearSampler);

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
    UseProgramCached(s,p.id);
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
            if(s.samplerObjects)gl.BindSampler(unit,resolved.samplers[unit]);
            else if(unit==0)ApplySoftSampler(s,resolved.id,resolved.samplers[0],resolved.samplers[1]);
        }
    } else {
        for(unsigned int unit=0;unit<2;++unit) {
            gl.ActiveTexture(GL_TEXTURE0+unit);
            gl.BindTexture(GL_TEXTURE_2D,s.scene.feedback.colorTexture);
            BindSamplerUnit(s,unit,s.scene.feedback.colorTexture,s.linearSampler);
        }
    }
    gl.ActiveTexture(GL_TEXTURE2);
    gl.BindTexture(GL_TEXTURE_2D,s.scene.feedback.colorTexture);
    BindSamplerUnit(s,2,s.scene.feedback.colorTexture,s.linearSampler);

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
    UseProgramCached(s,p.id);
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
    // GS ALPHA equation 0x01020200 is (Cs-0)*Ac + Cd: the taps accumulate
    // additively (Vulkan decodes the same word; a lerp here darkens the blur).
    const float tapBlend=static_cast<float>(focus.jitterBlend)/128.0f;
    ApplyBlend(gl,DecodeBlend(0x01020200u),tapBlend);
    for(unsigned int unit=0;unit<3;++unit) {
        gl.ActiveTexture(GL_TEXTURE0+unit);
        gl.BindTexture(GL_TEXTURE_2D,s.scene.feedback.colorTexture);
        BindSamplerUnit(s,unit,s.scene.feedback.colorTexture,s.linearSampler);
    }
    UseProgramCached(s,p.id);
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
        BindSamplerUnit(s,unit,s.scene.focusBlur.colorTexture,s.linearSampler);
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

// SMAA (SmaaHigh/SmaaUltra): luma edges, blending weights, neighbourhood blend
// over the resolved scene into scene.smaaOutput. The scene is stored in Vulkan
// orientation (row 0 = top), the same data order the shared SMAA tables and
// texture coordinates assume, so the Vulkan shader math applies unchanged.
bool BuildSmaa(Storage& s)
{
    auto& m=s.smaa;
    if(m.program[0])return true;
    if(m.failed)return false;
    GLProcs& gl=s.gl;
    const char* const vertex[3]{opengl::smaaEdgeVsMain,opengl::smaaWeightVsMain,opengl::smaaBlendVsMain};
    const char* const fragment[3]{opengl::smaaEdgeFsMain,opengl::smaaWeightFsMain,opengl::smaaBlendFsMain};
    const bool needsVs[3]{true,true,true};
    (void)needsVs;
    for(int i=0;i<3;++i) {
        // The library exposes only the stage's half of its functions.
        const std::string vs=std::string(s.glslVersion)+opengl::smaaPreamble+"#define SMAA_INCLUDE_PS 0\n"+opengl::smaaLibrary+vertex[i];
        const std::string fs=std::string(s.glslVersion)+opengl::smaaPreamble+"#define SMAA_INCLUDE_VS 0\n"+opengl::smaaLibrary+fragment[i];
        const char* vsSource=vs.c_str();
        const char* fsSource=fs.c_str();
        const auto v=CompileStage(gl,GL_VERTEX_SHADER,&vsSource,1);
        const auto f=CompileStage(gl,GL_FRAGMENT_SHADER,&fsSource,1);
        bool ok=v && f;
        unsigned int id=0;
        if(ok) {
            id=gl.CreateProgram();
            gl.AttachShader(id,v);gl.AttachShader(id,f);gl.LinkProgram(id);
            int linked=0;gl.GetProgramiv(id,GL_LINK_STATUS,&linked);
            if(!linked) {
                char log[2048]{};int length=0;
                gl.GetProgramInfoLog(id,sizeof(log)-1,&length,log);
                std::fprintf(stderr,"[OpenGL] SMAA link error: %.*s\n",length,log);
                gl.DeleteProgram(id);id=0;ok=false;
            }
        }
        if(v)gl.DeleteShader(v);
        if(f)gl.DeleteShader(f);
        if(!ok) {
            for(auto& program:m.program) {if(program)gl.DeleteProgram(program);program=0;}
            m.failed=true;
            std::fprintf(stderr,"[OpenGL] SMAA unavailable, antialiasing disabled\n");
            return false;
        }
        m.program[i]=id;
        m.rt[i]=gl.GetUniformLocation(id,"u_rt");m.threshold[i]=gl.GetUniformLocation(id,"u_threshold");
        m.steps[i]=gl.GetUniformLocation(id,"u_steps");m.diag[i]=gl.GetUniformLocation(id,"u_diag");
        m.corner[i]=gl.GetUniformLocation(id,"u_corner");
        gl.UseProgram(id);
        s.activeProgram=0;
        const char* const names[]{"u_scene","u_edges","u_area","u_search","u_weights"};
        for(const char* name:names) {
            const int location=gl.GetUniformLocation(id,name);
            if(location<0)continue;
            const std::string label=name;
            gl.Uniform1i(location,label=="u_area" ? 1:label=="u_search" ? 2:label=="u_weights" ? 1:0);
        }
    }
    const auto upload=[&](unsigned int& texture,int width,int height,unsigned int internal,unsigned int format,const void* data) {
        gl.GenTextures(1,&texture);
        gl.BindTexture(GL_TEXTURE_2D,texture);
        gl.PixelStorei(GL_UNPACK_ALIGNMENT,1);
        gl.TexImage2D(GL_TEXTURE_2D,0,internal,width,height,0,format,GL_UNSIGNED_BYTE,data);
        gl.TexParameteri(GL_TEXTURE_2D,GL_TEXTURE_BASE_LEVEL,0);
        gl.TexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MAX_LEVEL,0);
        gl.TexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MIN_FILTER,GL_LINEAR);
        gl.TexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MAG_FILTER,GL_LINEAR);
        gl.TexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_S,GL_CLAMP_TO_EDGE);
        gl.TexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_T,GL_CLAMP_TO_EDGE);
    };
    static_assert(sizeof(areaTexBytes)==AREATEX_SIZE && sizeof(searchTexBytes)==SEARCHTEX_SIZE,"SMAA lookup sizes");
    upload(m.area,AREATEX_WIDTH,AREATEX_HEIGHT,GL_RG8,GL_RG,areaTexBytes);
    upload(m.search,SEARCHTEX_WIDTH,SEARCHTEX_HEIGHT,GL_R8,GL_RED,searchTexBytes);
    gl.BindTexture(GL_TEXTURE_2D,0);
    gl.GenVertexArrays(1,&m.emptyVao);
    return true;
}

// ---- Half-resolution particle layer -------------------------------------

bool BuildParticleLayerPrograms(Storage& s)
{
    auto& layer=s.particle;
    if(layer.programsTried)return !layer.failed;
    layer.programsTried=true;
    GLProcs& gl=s.gl;
    static const char* const vertex=
        "in vec4 vertexPosition;\n"
        "void main(){\n"
        "    vec2 at=vec2(float((gl_VertexID<<1)&2),float(gl_VertexID&2));\n"
        "    gl_Position=vec4(at*2.0-1.0,0.0,1.0);\n"
        "}\n";
    static const char* const depthFragment=
        "uniform sampler2D u_depth;\n"
        "uniform int u_step;\n"
        "out vec4 o_color;\n"
        "void main(){\n"
        "    ivec2 p=ivec2(gl_FragCoord.xy)*u_step;\n"
        "    float d=1.0;\n"
        "    for(int y=0;y<u_step;++y)\n"
        "        for(int x=0;x<u_step;++x)d=min(d,texelFetch(u_depth,p+ivec2(x,y),0).r);\n"
        "    gl_FragDepth=d;\n"
        "    o_color=vec4(0.0);\n"
        "}\n";
    static const char* const compositeFragment=
        "uniform sampler2D u_layer;\n"
        "uniform vec2 u_inverseSize;\n"
        "uniform vec2 u_uvMax;\n"
        "out vec4 o_color;\n"
        "void main(){ o_color=texture(u_layer,min(gl_FragCoord.xy*u_inverseSize,u_uvMax)); }\n";
    const auto link=[&](const char* fragment) -> unsigned int {
        const char* vs[]={s.glslVersion,vertex};
        const char* fs[]={s.glslVersion,fragment};
        const auto v=CompileStage(gl,GL_VERTEX_SHADER,vs,2);
        const auto f=CompileStage(gl,GL_FRAGMENT_SHADER,fs,2);
        unsigned int id=0;
        if(v && f) {
            id=gl.CreateProgram();
            gl.AttachShader(id,v);gl.AttachShader(id,f);gl.LinkProgram(id);
            int linked=0;gl.GetProgramiv(id,GL_LINK_STATUS,&linked);
            if(!linked) {
                char log[2048]{};int length=0;
                gl.GetProgramInfoLog(id,sizeof(log)-1,&length,log);
                std::fprintf(stderr,"[OpenGL] particle layer link error: %.*s\n",length,log);
                gl.DeleteProgram(id);id=0;
            }
        }
        if(v)gl.DeleteShader(v);
        if(f)gl.DeleteShader(f);
        return id;
    };
    layer.depthProgram=link(depthFragment);
    layer.compositeProgram=link(compositeFragment);
    if(!layer.depthProgram || !layer.compositeProgram) {
        if(layer.depthProgram)gl.DeleteProgram(layer.depthProgram);
        if(layer.compositeProgram)gl.DeleteProgram(layer.compositeProgram);
        layer.depthProgram=layer.compositeProgram=0;
        layer.failed=true;
        std::fprintf(stderr,"[OpenGL] half-resolution particles unavailable\n");
        return false;
    }
    layer.depthSampler=gl.GetUniformLocation(layer.depthProgram,"u_depth");
    layer.layerSampler=gl.GetUniformLocation(layer.compositeProgram,"u_layer");
    layer.inverseSize=gl.GetUniformLocation(layer.compositeProgram,"u_inverseSize");
    layer.uvMax=gl.GetUniformLocation(layer.compositeProgram,"u_uvMax");
    layer.depthStep=gl.GetUniformLocation(layer.depthProgram,"u_step");
    gl.UseProgram(layer.depthProgram);gl.Uniform1i(layer.depthSampler,6);
    gl.UseProgram(layer.compositeProgram);gl.Uniform1i(layer.layerSampler,5);
    s.activeProgram=0;
    gl.GenVertexArrays(1,&layer.emptyVao);
    return true;
}

bool EnsureParticleLayer(Storage& s)
{
    auto& layer=s.particle;
    if(layer.failed || !s.scene.complete)return false;
    if((s.width&1u) || (s.height&1u))return false; // half-pixel mapping needs even sizes
    if(!BuildParticleLayerPrograms(s))return false;
    if(layer.fbo[0] && layer.width==s.width/2 && layer.height==s.height/2)return true;
    GLProcs& gl=s.gl;
    // Resizing happens through DestroyScene; a mismatch here only means the
    // layer was never built.
    layer.width=s.width/2;layer.height=s.height/2;
    ++s.textureEpoch;
    gl.ActiveTexture(GL_TEXTURE5);
    gl.GenTextures(1,&layer.colorTexture);
    gl.BindTexture(GL_TEXTURE_2D,layer.colorTexture);
    gl.TexImage2D(GL_TEXTURE_2D,0,GL_RGBA8,static_cast<int>(layer.width),static_cast<int>(layer.height),0,
        GL_RGBA,GL_UNSIGNED_BYTE,nullptr);
    gl.TexParameteri(GL_TEXTURE_2D,GL_TEXTURE_BASE_LEVEL,0);
    gl.TexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MAX_LEVEL,0);
    gl.TexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MIN_FILTER,GL_LINEAR);
    gl.TexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MAG_FILTER,GL_LINEAR);
    gl.TexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_S,GL_CLAMP_TO_EDGE);
    gl.TexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_T,GL_CLAMP_TO_EDGE);
    bool ok=true;
    for(int i=0;i<2;++i) {
        gl.GenRenderbuffers(1,&layer.depthRenderbuffer[i]);
        gl.BindRenderbuffer(GL_RENDERBUFFER,layer.depthRenderbuffer[i]);
        gl.RenderbufferStorage(GL_RENDERBUFFER,GL_DEPTH_COMPONENT32F,static_cast<int>(layer.width),
            static_cast<int>(layer.height));
        gl.GenFramebuffers(1,&layer.fbo[i]);
        gl.BindFramebuffer(GL_FRAMEBUFFER,layer.fbo[i]);
        gl.FramebufferTexture2D(GL_FRAMEBUFFER,GL_COLOR_ATTACHMENT0,GL_TEXTURE_2D,layer.colorTexture,0);
        gl.FramebufferRenderbuffer(GL_FRAMEBUFFER,GL_DEPTH_ATTACHMENT,GL_RENDERBUFFER,layer.depthRenderbuffer[i]);
        ok=ok && gl.CheckFramebufferStatus(GL_FRAMEBUFFER)==GL_FRAMEBUFFER_COMPLETE;
        layer.depthDirty[i]=true;
    }

    gl.ActiveTexture(GL_TEXTURE6);
    gl.GenTextures(1,&layer.fullDepthTexture);
    gl.BindTexture(GL_TEXTURE_2D,layer.fullDepthTexture);
    gl.TexImage2D(GL_TEXTURE_2D,0,GL_DEPTH_COMPONENT32F,static_cast<int>(s.width),static_cast<int>(s.height),0,
        GL_DEPTH_COMPONENT,GL_FLOAT,nullptr);
    gl.TexParameteri(GL_TEXTURE_2D,GL_TEXTURE_BASE_LEVEL,0);
    gl.TexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MAX_LEVEL,0);
    gl.TexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MIN_FILTER,GL_NEAREST);
    gl.TexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MAG_FILTER,GL_NEAREST);
    gl.TexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_S,GL_CLAMP_TO_EDGE);
    gl.TexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_T,GL_CLAMP_TO_EDGE);
    gl.GenFramebuffers(1,&layer.fullDepthFbo);
    gl.BindFramebuffer(GL_FRAMEBUFFER,layer.fullDepthFbo);
    gl.FramebufferTexture2D(GL_FRAMEBUFFER,GL_DEPTH_ATTACHMENT,GL_TEXTURE_2D,layer.fullDepthTexture,0);
    gl.DrawBuffer(GL_NONE);
    gl.ReadBuffer(GL_NONE);
    ok=ok && gl.CheckFramebufferStatus(GL_FRAMEBUFFER)==GL_FRAMEBUFFER_COMPLETE;
    gl.BindFramebuffer(GL_FRAMEBUFFER,0);
    gl.BindRenderbuffer(GL_RENDERBUFFER,0);
    gl.BindTexture(GL_TEXTURE_2D,0);
    gl.ActiveTexture(GL_TEXTURE5);
    gl.BindTexture(GL_TEXTURE_2D,0);
    gl.ActiveTexture(GL_TEXTURE0);
    if(!ok) {
        std::fprintf(stderr,"[OpenGL] half-resolution particle framebuffer is incomplete; disabled\n");
        layer.failed=true;
        DestroyParticleLayerTargets(s);
        layer.failed=true;
        InvalidateDrawState(s);
        return false;
    }
    InvalidateDrawState(s);
    return true;
}

void GpuMarkCategory(Storage& s,unsigned category);

// Starts a layer run: refreshes the half-resolution depth if the scene depth
// changed, then clears the layer. Returns false if the layer cannot be used.
bool BeginParticleRun(Storage& s,int divisor,int source,unsigned int sourceFbo,std::uint32_t sourceWidth,std::uint32_t sourceHeight)
{
    if(!EnsureParticleLayer(s))return false;
    GLProcs& gl=s.gl;
    auto& layer=s.particle;
    if(s.sceneProfile)GpuMarkCategory(s,Storage::kCategoryParticleSetup);
    layer.divisor=divisor;
    layer.source=source;layer.srcFbo=sourceFbo;layer.srcWidth=sourceWidth;layer.srcHeight=sourceHeight;
    if(layer.depthDirty[source] || layer.depthDivisor[source]!=divisor) {
        gl.Disable(GL_SCISSOR_TEST);
        gl.BindFramebuffer(GL_READ_FRAMEBUFFER,sourceFbo);
        gl.BindFramebuffer(GL_DRAW_FRAMEBUFFER,layer.fullDepthFbo);
        gl.BlitFramebuffer(0,0,static_cast<int>(sourceWidth),static_cast<int>(sourceHeight),
            0,0,static_cast<int>(sourceWidth),static_cast<int>(sourceHeight),GL_DEPTH_BUFFER_BIT,GL_NEAREST);
        gl.BindFramebuffer(GL_FRAMEBUFFER,layer.fbo[source]);
        gl.Viewport(0,0,static_cast<int>(sourceWidth)/divisor,static_cast<int>(sourceHeight)/divisor);
        gl.DepthRange(0.0,1.0);
        gl.Disable(GL_BLEND);
        gl.Enable(GL_DEPTH_TEST);
        gl.DepthFunc(GL_ALWAYS);
        gl.DepthMask(1);
        gl.ColorMask(0,0,0,0);
        gl.ActiveTexture(GL_TEXTURE6);
        gl.BindTexture(GL_TEXTURE_2D,layer.fullDepthTexture);
        BindSamplerUnit(s,6,layer.fullDepthTexture,s.linearSampler);
        gl.UseProgram(layer.depthProgram);
        gl.Uniform1i(layer.depthStep,divisor);
        gl.BindVertexArray(layer.emptyVao);
        gl.DrawArrays(GL_TRIANGLES,0,3);
        gl.ColorMask(1,1,1,1);
        gl.DepthFunc(GL_LEQUAL);
        gl.ActiveTexture(GL_TEXTURE0);
        layer.depthDirty[source]=false;
        layer.depthDivisor[source]=divisor;
        ++s.profile.particleDepthPasses;
    }
    gl.BindFramebuffer(GL_FRAMEBUFFER,layer.fbo[source]);
    gl.Disable(GL_SCISSOR_TEST);
    gl.ColorMask(1,1,1,1);
    gl.ClearColor(0.0f,0.0f,0.0f,0.0f);
    gl.Clear(GL_COLOR_BUFFER_BIT);
    layer.active=true;
    layer.bounds[0]=static_cast<int>(sourceWidth);layer.bounds[1]=static_cast<int>(sourceHeight);
    layer.bounds[2]=layer.bounds[3]=0;
    ++s.profile.particleRuns;
    InvalidateDrawState(s);
    if(s.sceneProfile)GpuMarkCategory(s,static_cast<unsigned>(EcstasyDrawKind::ParticleGroup)*16u);
    return true;
}

// Composites the layer over the scene colour. The layer is premultiplied, so
// the result is C + (1-a)*scene for every blend mix drawn into it.
void EndParticleRun(Storage& s)
{
    auto& layer=s.particle;
    if(!layer.active)return;
    layer.active=false;
    GLProcs& gl=s.gl;
    const int x0=std::max(layer.bounds[0],0),y0=std::max(layer.bounds[1],0);
    const int x1=std::min(layer.bounds[2],static_cast<int>(layer.srcWidth));
    const int y1=std::min(layer.bounds[3],static_cast<int>(layer.srcHeight));
    if(s.sceneProfile)GpuMarkCategory(s,Storage::kCategoryParticleComposite);
    if(x1>x0 && y1>y0) {
        gl.BindFramebuffer(GL_FRAMEBUFFER,layer.srcFbo);
        gl.Viewport(0,0,static_cast<int>(layer.srcWidth),static_cast<int>(layer.srcHeight));
        gl.Enable(GL_SCISSOR_TEST);
        gl.Scissor(x0,y0,x1-x0,y1-y0);
        gl.Disable(GL_DEPTH_TEST);
        gl.DepthMask(0);
        gl.ColorMask(1,1,1,1);
        gl.Enable(GL_BLEND);
        gl.BlendEquationSeparate(GL_FUNC_ADD,GL_FUNC_ADD);
        gl.BlendFuncSeparate(GL_ONE,GL_ONE_MINUS_SRC_ALPHA,GL_ONE,GL_ONE_MINUS_SRC_ALPHA);
        gl.ActiveTexture(GL_TEXTURE5);
        gl.BindTexture(GL_TEXTURE_2D,layer.colorTexture);
        BindSamplerUnit(s,5,layer.colorTexture,s.linearSampler);
        gl.UseProgram(layer.compositeProgram);
        // A run occupies the lower-left (source size / divisor) corner of the layer texture.
        const float div=static_cast<float>(layer.divisor);
        gl.Uniform2f(layer.inverseSize,1.0f/(div*static_cast<float>(layer.width)),1.0f/(div*static_cast<float>(layer.height)));
        gl.Uniform2f(layer.uvMax,(static_cast<float>(layer.srcWidth/layer.divisor)-0.5f)/static_cast<float>(layer.width),
            (static_cast<float>(layer.srcHeight/layer.divisor)-0.5f)/static_cast<float>(layer.height));
        gl.BindVertexArray(layer.emptyVao);
        gl.DrawArrays(GL_TRIANGLES,0,3);
        gl.ActiveTexture(GL_TEXTURE0);
    }
    InvalidateDrawState(s);
}

bool RenderSmaa(Storage& s)
{
    if(s.antialiasing!=EcstasyAntialiasing::SmaaHigh && s.antialiasing!=EcstasyAntialiasing::SmaaUltra)return false;
    if(!s.scene.complete || !s.scene.resolved.complete || !BuildSmaa(s))return false;
    GLProcs& gl=s.gl;
    auto& scene=s.scene;
    for(auto* target:{&scene.smaaEdges,&scene.smaaWeights,&scene.smaaOutput}) {
        if(!target->fbo)CreateColorTarget(s,*target,s.width,s.height,false);
        if(!target->complete)return false;
    }
    auto& m=s.smaa;
    const bool ultra=s.antialiasing==EcstasyAntialiasing::SmaaUltra;
    gl.Viewport(0,0,static_cast<int>(s.width),static_cast<int>(s.height));
    gl.Disable(GL_SCISSOR_TEST);gl.Disable(GL_DEPTH_TEST);gl.Disable(GL_BLEND);
    gl.DepthMask(0);gl.ColorMask(1,1,1,1);
    gl.BindVertexArray(m.emptyVao);
    const auto bind=[&](unsigned int unit,unsigned int texture) {
        gl.ActiveTexture(GL_TEXTURE0+unit);
        gl.BindTexture(GL_TEXTURE_2D,texture);
        BindSamplerUnit(s,unit,texture,s.linearSampler);
    };
    const unsigned int outputs[3]{scene.smaaEdges.fbo,scene.smaaWeights.fbo,scene.smaaOutput.fbo};
    for(int i=0;i<3;++i) {
        gl.BindFramebuffer(GL_FRAMEBUFFER,outputs[i]);
        if(i<2) {gl.ClearColor(0.0f,0.0f,0.0f,0.0f);gl.Clear(GL_COLOR_BUFFER_BIT);}
        gl.UseProgram(m.program[i]);
        s.activeProgram=0;
        gl.Uniform4f(m.rt[i],1.0f/static_cast<float>(s.width),1.0f/static_cast<float>(s.height),
            static_cast<float>(s.width),static_cast<float>(s.height));
        gl.Uniform1f(m.threshold[i],ultra ? 0.05f:0.1f);
        gl.Uniform1i(m.steps[i],ultra ? 32:16);
        gl.Uniform1i(m.diag[i],ultra ? 16:8);
        gl.Uniform1i(m.corner[i],25);
        if(i==0)bind(0,scene.resolved.colorTexture);
        else if(i==1) {bind(0,scene.smaaEdges.colorTexture);bind(1,m.area);bind(2,m.search);}
        else {bind(0,scene.resolved.colorTexture);bind(1,scene.smaaWeights.colorTexture);}
        gl.DrawArrays(GL_TRIANGLES,0,3);
        ++s.statistics.drawBatches;
    }
    gl.DepthMask(1);
    gl.BindVertexArray(s.vao);
    UseProgramCached(s,s.program.id);
    if(s.samplerObjects)
        for(unsigned int unit=1;unit<3;++unit) {gl.ActiveTexture(GL_TEXTURE0+unit);gl.BindSampler(unit,0);}
    gl.ActiveTexture(GL_TEXTURE0);
    return true;
}

// PC final-image pass: FXAA and brightness/contrast/gamma (texture functions
// 4 and 11). Reads the resolved scene and writes the feedback target so the
// previous-frame history and readback keep the uncorrected image.
bool RenderFinalImagePass(Storage& s,unsigned int sourceTexture)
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
        gl.BindTexture(GL_TEXTURE_2D,sourceTexture);
        BindSamplerUnit(s,unit,sourceTexture,s.linearSampler);
    }
    UseProgramCached(s,p.id);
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

// Publishes tiles whose pack-buffer copy was queued by an earlier frame.
void CollectDepthReadbacks(Storage& s)
{
    if(s.depthReadbacks.empty())return;
    GLProcs& gl=s.gl;
    std::vector<Storage::DepthReadback> waiting;
    for(auto& copy:s.depthReadbacks) {
        if(copy.frame>=s.frameNumber) {waiting.push_back(std::move(copy));continue;}
        // Mapping a pack buffer the GPU is still writing stalls the CPU until
        // the previous frame finishes, which serialises CPU and GPU. Wait for
        // the fence instead and only force the map after a few frames.
        constexpr std::uint64_t kMaxReadbackAge=4;
        const std::uint64_t age=s.frameNumber-copy.frame;
        if(copy.fence && gl.ClientWaitSync) {
            if(age<kMaxReadbackAge && gl.ClientWaitSync(copy.fence,0,0)==0x911Bu) { // GL_TIMEOUT_EXPIRED
                waiting.push_back(std::move(copy));continue;
            }
            gl.DeleteSync(copy.fence);copy.fence=nullptr;
        } else if(age<2) {waiting.push_back(std::move(copy));continue;}
        const auto& request=copy.request;
        const float* source=nullptr;
        if(copy.buffer && copy.width>0 && copy.height>0) {
            gl.BindBuffer(GL_PIXEL_PACK_BUFFER,copy.buffer);
            source=static_cast<const float*>(gl.MapBuffer(GL_PIXEL_PACK_BUFFER,GL_READ_ONLY));
        }
        auto completed=*request.destination;
        bool valid=true;
        for(int y=0;y<request.height;++y) {
            for(int x=0;x<request.width;++x) {
                const int pixelX=static_cast<int>(std::floor(copy.SampleX(x)))-copy.left;
                const int pixelY=static_cast<int>(std::floor(copy.SampleY(y)))-copy.top;
                // Pixels outside the attachment are clear sky, never a
                // clamped border sample.
                std::uint32_t value=request.maximumDepth;
                if(source && pixelX>=0 && pixelY>=0 && pixelX<copy.width && pixelY<copy.height) {
                    const float depth=source[static_cast<std::size_t>(pixelY)*
                        static_cast<std::size_t>(copy.width)+static_cast<std::size_t>(pixelX)];
                    if(!std::isfinite(depth) || depth<0.0f || depth>1.0f) valid=false;
                    else value=static_cast<std::uint32_t>(std::llround(
                        (1.0-static_cast<double>(depth))*request.maximumDepth));
                }
                completed.values[static_cast<std::size_t>(y)*static_cast<std::size_t>(request.width)+
                    static_cast<std::size_t>(x)]=value;
            }
        }
        if(source)gl.UnmapBuffer(GL_PIXEL_PACK_BUFFER);
        if(copy.buffer)s.freeDepthBuffers.push_back(copy.buffer);
        if(!valid)std::fprintf(stderr,"[OpenGL] sun depth tile contains an invalid sample\n");
        completed.bounds=request.sampleBounds;
        *request.destination=completed;
    }
    gl.BindBuffer(GL_PIXEL_PACK_BUFFER,0);
    s.depthReadbacks=std::move(waiting);
}

// Native sun-depth tiles. Only the rectangles the tiles sample are resolved
// out of the scene depth and copied into pixel-pack buffers without stalling
// the pipeline; CollectDepthReadbacks publishes them one frame later, as
// Vulkan does behind its fence. Sample positions keep the native target grid
// and display calibration translation.
void PublishDepthTransfers(Storage& s,const EcstasyFrame& frame)
{
    const auto& requests=frame.DepthTransfers();
    if(requests.empty())return;
    if(!s.scene.complete || !s.scene.depthCopyFbo || !s.scene.depthCopyTexture)return;
    GLProcs& gl=s.gl;
    const auto translation=frame.DisplayTranslation();
    std::vector<Storage::DepthReadback> queued;
    int unionLeft=static_cast<int>(s.width),unionTop=static_cast<int>(s.height),unionRight=0,unionBottom=0;
    const auto clipCoordinate=[](double coordinate,std::uint32_t extent) {
        return static_cast<int>(std::clamp(coordinate,0.0,static_cast<double>(extent)));
    };
    for(const auto& request:requests) {
        if(!request.destination || request.width<=0 || request.height<=0)continue;
        Storage::DepthReadback copy;
        copy.request=request;
        copy.scaleX=static_cast<double>(s.width)/s.logicalWidth;
        copy.scaleY=static_cast<double>(s.height)/s.logicalHeight;
        copy.translationX=translation[0]*s.width;
        copy.translationY=translation[1]*s.height;
        copy.left=clipCoordinate(std::floor(copy.SampleX(0)),s.width);
        copy.top=clipCoordinate(std::floor(copy.SampleY(0)),s.height);
        const int right=clipCoordinate(std::floor(copy.SampleX(request.width-1))+1.0,s.width);
        const int bottom=clipCoordinate(std::floor(copy.SampleY(request.height-1))+1.0,s.height);
        copy.width=right-copy.left;copy.height=bottom-copy.top;
        copy.frame=s.frameNumber;
        if(copy.width>0 && copy.height>0) {
            unionLeft=std::min(unionLeft,copy.left);unionTop=std::min(unionTop,copy.top);
            unionRight=std::max(unionRight,right);unionBottom=std::max(unionBottom,bottom);
        }
        queued.push_back(std::move(copy));
    }
    if(queued.empty())return;
    if(unionRight>unionLeft && unionBottom>unionTop) {
        gl.BindFramebuffer(GL_READ_FRAMEBUFFER,s.scene.fbo);
        gl.BindFramebuffer(GL_DRAW_FRAMEBUFFER,s.scene.depthCopyFbo);
        gl.Disable(GL_SCISSOR_TEST); // blits honour the scissor test
        gl.BlitFramebuffer(unionLeft,unionTop,unionRight,unionBottom,
            unionLeft,unionTop,unionRight,unionBottom,GL_DEPTH_BUFFER_BIT,GL_NEAREST);
        gl.BindFramebuffer(GL_READ_FRAMEBUFFER,s.scene.depthCopyFbo);
        gl.PixelStorei(GL_PACK_ALIGNMENT,4);
        for(auto& copy:queued) {
            if(copy.width<=0 || copy.height<=0)continue;
            if(!s.freeDepthBuffers.empty()) {copy.buffer=s.freeDepthBuffers.back();s.freeDepthBuffers.pop_back();}
            else gl.GenBuffers(1,&copy.buffer);
            gl.BindBuffer(GL_PIXEL_PACK_BUFFER,copy.buffer);
            gl.BufferData(GL_PIXEL_PACK_BUFFER,static_cast<long long>(copy.width)*copy.height*
                static_cast<long long>(sizeof(float)),nullptr,GL_STREAM_READ);
            gl.ReadPixels(copy.left,copy.top,copy.width,copy.height,GL_DEPTH_COMPONENT,GL_FLOAT,nullptr);
            if(gl.FenceSync)copy.fence=gl.FenceSync(0x9117,0); // GL_SYNC_GPU_COMMANDS_COMPLETE
        }
        gl.BindBuffer(GL_PIXEL_PACK_BUFFER,0);
    }
    if(s.debug) {
        static bool logged=false;
        if(!logged) {logged=true;std::fprintf(stderr,"[OpenGL] sun depth readback active (%zu tiles)\n",queued.size());}
    }
    for(auto& copy:queued)s.depthReadbacks.push_back(std::move(copy));
}

// Records the GPU time at which a stage of the frame finished (debug only).
void GpuMark(Storage& s,const char* label)
{
    if(!s.debug || !s.timerQuery || !s.gl.QueryCounter)return;
    auto& m=s.marks;
    const unsigned slot=static_cast<unsigned>(s.frameNumber%Storage::GpuMarks::kSlots);
    if(!m.created) {
        for(auto& row:m.queries)s.gl.GenQueries(Storage::GpuMarks::kMax,row);
        m.created=true;
    }
    if(m.frame[slot]!=s.frameNumber) {m.count[slot]=0;m.frame[slot]=s.frameNumber;}
    if(m.count[slot]>=Storage::GpuMarks::kMax)return;
    s.gl.QueryCounter(m.queries[slot][m.count[slot]],0x8E28); // GL_TIMESTAMP
    m.labels[slot][m.count[slot]++]=label;
    m.pending[slot]=true;
}

// Folds finished stage timestamps into the profile window without stalling.
void CollectGpuMarks(Storage& s)
{
    if(!s.debug || !s.marks.created)return;
    auto& m=s.marks;
    for(unsigned slot=0;slot<Storage::GpuMarks::kSlots;++slot) {
        if(!m.pending[slot] || m.frame[slot]==s.frameNumber || !m.count[slot])continue;
        int available=0;
        s.gl.GetQueryObjectiv(m.queries[slot][m.count[slot]-1],GL_QUERY_RESULT_AVAILABLE,&available);
        if(!available)continue;
        unsigned long long previous=0;
        for(unsigned i=0;i<m.count[slot];++i) {
            unsigned long long now=0;
            s.gl.GetQueryObjectui64v(m.queries[slot][i],GL_QUERY_RESULT,&now);
            if(i)m.window[m.labels[slot][i]]+=static_cast<double>(now-previous)*1.0e-6;
            previous=now;
        }
        ++m.windowFrames;
        m.pending[slot]=false;
    }
}

const char* SceneCategoryLabel(unsigned category)
{
    static char labels[Storage::kSceneCategoryCount][48]{};
    static bool initialized=false;
    if(!initialized) {
        static constexpr const char* kinds[]={"flailer","solid","worldPoly","rtPoly","particle",
            "mirror","worldStrip","rtStrip","solidRefl","screenFilter","solidSpec","screenPoly"};
        static constexpr const char* targets[]={"scene","scene","scene","scene","scene","scene","scene",
            "t7","t8","t9","t10","t11","t12","t13","t14"};
        for(unsigned kind=0;kind<12;++kind)
            for(unsigned target=0;target<15;++target)
                std::snprintf(labels[kind*16+target],sizeof(labels[0]),"%s@%s",kinds[kind],targets[target]);
        std::snprintf(labels[Storage::kSceneCategoryEnd],sizeof(labels[0]),"frame");
        std::snprintf(labels[Storage::kCategoryParticleSetup],sizeof(labels[0]),"particleSetup");
        std::snprintf(labels[Storage::kCategoryParticleComposite],sizeof(labels[0]),"particleComposite");
        initialized=true;
    }
    return category<Storage::kSceneCategoryCount ? labels[category]:"?";
}

unsigned SceneCategory(const EcstasyDrawCommand& draw)
{
    unsigned kind=static_cast<unsigned>(draw.kind);
    if(kind>=12)kind=11;
    unsigned target=0;
    if(draw.target && draw.target->id>=7 && draw.target->id<=14)
        target=static_cast<unsigned>(draw.target->id);
    return kind*16+target;
}

// Records a GPU timestamp whenever the draw category changes. Intervals are
// attributed to the category of the preceding mark, so a category that is
// interleaved with others still accumulates all of its GPU time.
void GpuMarkCategory(Storage& s,unsigned category)
{
    if(!s.sceneProfile || !s.debug || !s.timerQuery || !s.gl.QueryCounter)return;
    auto& m=s.categoryMarks;
    const unsigned slot=static_cast<unsigned>(s.frameNumber%Storage::GpuCategoryMarks::kSlots);
    if(!m.created) {
        for(auto& row:m.queries)s.gl.GenQueries(Storage::GpuCategoryMarks::kMax,row);
        m.created=true;
    }
    if(m.frame[slot]!=s.frameNumber) {m.count[slot]=0;m.last[slot]=-1;m.frame[slot]=s.frameNumber;}
    if(m.last[slot]==static_cast<int>(category))return;
    if(m.count[slot]>=Storage::GpuCategoryMarks::kMax)return;
    s.gl.QueryCounter(m.queries[slot][m.count[slot]],0x8E28); // GL_TIMESTAMP
    m.categories[slot][m.count[slot]++]=static_cast<unsigned short>(category);
    m.last[slot]=static_cast<int>(category);
    m.pending[slot]=true;
}

// Folds finished category timestamps into the profile window without stalling.
void CollectGpuCategoryMarks(Storage& s)
{
    if(!s.sceneProfile || !s.categoryMarks.created)return;
    auto& m=s.categoryMarks;
    for(unsigned slot=0;slot<Storage::GpuCategoryMarks::kSlots;++slot) {
        if(!m.pending[slot] || m.frame[slot]==s.frameNumber || !m.count[slot])continue;
        int available=0;
        s.gl.GetQueryObjectiv(m.queries[slot][m.count[slot]-1],GL_QUERY_RESULT_AVAILABLE,&available);
        if(!available)continue;
        unsigned long long previous=0;
        for(unsigned i=0;i<m.count[slot];++i) {
            unsigned long long now=0;
            s.gl.GetQueryObjectui64v(m.queries[slot][i],GL_QUERY_RESULT,&now);
            if(i)m.window[m.categories[slot][i-1]]+=static_cast<double>(now-previous)*1.0e-6;
            previous=now;
        }
        ++m.windowFrames;
        m.pending[slot]=false;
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
    s.getDrawableSize=options.getDrawableSize;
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

    {
        // GL_VERSION starts with "major.minor" on desktop GL.
        int major=0,minor=0;
        std::sscanf(text(GL_VERSION),"%d.%d",&major,&minor);
        s.glVersion=major*10+minor;
        if(major*10+minor<31)
            throw std::runtime_error("OpenGL backend: OpenGL 3.1 or newer is required");
        if(major*10+minor<33)s.glslVersion="#version 140\n";
        s.baseVertex=gl.DrawElementsBaseVertex!=nullptr;
        // HP2_GL_LEGACY=1 forces the plain GL 3.1 fallbacks for testing on newer drivers.
        const char* legacy=std::getenv("HP2_GL_LEGACY");
        s.legacy=legacy && *legacy && *legacy!='0';
        if(s.legacy)s.baseVertex=false;
        s.textureSwizzle=s.glVersion>=33 && !s.legacy;
        s.samplerObjects=s.glVersion>=33 && gl.GenSamplers && gl.BindSampler && gl.SamplerParameteri && !s.legacy;
        s.timerQuery=s.glVersion>=33 && gl.GetQueryObjectui64v && !s.legacy;
    }
    // On by default: large translucent particle runs are drawn at half (or,
    // when very large, quarter) resolution. HP2_GL_PARTICLE_SCALE=0 turns it off.
    if(const char* scale=std::getenv("HP2_GL_PARTICLE_SCALE"))
        s.particleHalf=std::atof(scale)>0.0 && std::atof(scale)<=0.5;
    if(const char* area=std::getenv("HP2_GL_PARTICLE_MIN_AREA"))
        s.particleMinArea=std::max(0.0,std::atof(area));
    if(const char* area=std::getenv("HP2_GL_PARTICLE_QUARTER_AREA"))
        s.particleQuarterArea=std::max(0.0,std::atof(area));
    if(const char* diag=std::getenv("HP2_GL_DIAG")){
        s.diagWhite=std::strstr(diag,"white")!=nullptr;
        s.diagTiny=std::strstr(diag,"tiny")!=nullptr;
        s.diagTinySolid=std::strstr(diag,"tiny-solid")!=nullptr;
        s.diagOrder=std::strstr(diag,"order")!=nullptr;
    }
    if(const char* every=std::getenv("HP2_GL_MIRROR_EVERY"))s.mirrorEvery=static_cast<unsigned>(std::clamp(std::atoi(every),1,8));
    if(const char* every=std::getenv("HP2_GL_ENV_EVERY"))s.envEvery=static_cast<unsigned>(std::clamp(std::atoi(every),1,8));
    if(const char* merge=std::getenv("HP2_GL_MERGE"))s.mergeDraws=std::atoi(merge)!=0;
    if(const char* mirror=std::getenv("HP2_GL_PARTICLE_MIRROR"))s.particleMirror=std::atoi(mirror)!=0;
    if(const char* area=std::getenv("HP2_GL_PARTICLE_MIRROR_MIN_AREA"))
        s.particleMirrorMinArea=std::max(0.0,std::atof(area));
    if(const char* area=std::getenv("HP2_GL_PARTICLE_MIRROR_QUARTER_AREA"))
        s.particleMirrorQuarterArea=std::max(0.0,std::atof(area));

    // HP2_GL_SKIP=fog,focus,dof,bw,filter drops those post passes to bisect artefacts.
    if(const char* skip=std::getenv("HP2_GL_SKIP")) {
        static constexpr const char* names[]={"fog","focus","dof","bw","filter"};
        for(unsigned bit=0;bit<5;++bit)
            if(std::strstr(skip,names[bit]))s.skipPasses|=1u<<bit;
    }
    const char* debug=std::getenv("HP2_GL_DEBUG");
    s.debug=debug && *debug && *debug!='0';
    const char* sceneProfile=std::getenv("HP2_GL_SCENE_PROFILE");
    s.sceneProfile=sceneProfile && *sceneProfile && *sceneProfile!='0';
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
            if(name && gl.GenSamplers && gl.BindSampler && gl.SamplerParameteri && !s.legacy &&
                std::strcmp(reinterpret_cast<const char*>(name),"GL_ARB_sampler_objects")==0)
                s.samplerObjects=true;
            if(name && !s.legacy && std::strcmp(reinterpret_cast<const char*>(name),"GL_ARB_texture_swizzle")==0)
                s.textureSwizzle=true;
            if(name && gl.GetQueryObjectui64v && !s.legacy && std::strcmp(reinterpret_cast<const char*>(name),"GL_ARB_timer_query")==0)
                s.timerQuery=true;
            if(name && gl.ClipControl && std::strcmp(reinterpret_cast<const char*>(name),"GL_ARB_clip_control")==0)
                s.zeroToOne=true;
            if(name && (std::strcmp(reinterpret_cast<const char*>(name),"GL_EXT_texture_filter_anisotropic")==0 ||
                std::strcmp(reinterpret_cast<const char*>(name),"GL_ARB_texture_filter_anisotropic")==0)) {
                float maximum=1.0f;
                // GetFloatv is not in our table; the integer query is exact for small values.
                int integer=1;gl.GetIntegerv(kMaxTextureMaxAnisotropy,&integer);
                maximum=static_cast<float>(std::max(integer,1));
                s.maxAnisotropy=maximum;
                continue;
            }
        }
        gl.GetError();
    }

    // Sampler for render-target sampling and the 1x1 white fallback texture.
    s.linearSampler=MakeSampler(s,true,-1,false,false,0.0f,1.0f);
    s.targetSampler=MakeSampler(s,options.textureFilter!=EcstasyTextureFilter::Authored,-1,false,false,0.0f,1.0f);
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
    if(s.timerQuery)gl.GenQueries(2,s.timerQueries);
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
    DestroyColorTarget(gl,s.environmentHistory);
    DestroyScene(s);
    if(s.white.id)gl.DeleteTextures(1,&s.white.id);
    if(s.paletteTexture)gl.DeleteTextures(1,&s.paletteTexture);
    FreeSampler(s,s.linearSampler);
    FreeSampler(s,s.targetSampler);
    if(s.program.id)gl.DeleteProgram(s.program.id);
    for(auto& variant:s.sceneProgram)if(variant.id)gl.DeleteProgram(variant.id);
    for(const auto program:s.smaa.program)if(program)gl.DeleteProgram(program);
    if(s.smaa.area)gl.DeleteTextures(1,&s.smaa.area);
    if(s.smaa.search)gl.DeleteTextures(1,&s.smaa.search);
    if(s.smaa.emptyVao)gl.DeleteVertexArrays(1,&s.smaa.emptyVao);
    if(s.particle.depthProgram)gl.DeleteProgram(s.particle.depthProgram);
    if(s.particle.compositeProgram)gl.DeleteProgram(s.particle.compositeProgram);
    if(s.particle.emptyVao)gl.DeleteVertexArrays(1,&s.particle.emptyVao);
    if(s.vbo)gl.DeleteBuffers(1,&s.vbo);
    if(s.vao)gl.DeleteVertexArrays(1,&s.vao);
    for(const auto& copy:s.depthReadbacks) {
        if(copy.fence&&gl.DeleteSync)gl.DeleteSync(copy.fence);
        if(copy.buffer)gl.DeleteBuffers(1,&copy.buffer);
    }
    for(const auto buffer:s.freeDepthBuffers)gl.DeleteBuffers(1,&buffer);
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
    {
        const auto extent=frame.SourceDisplayExtent();
        if(extent[0]==512 && (extent[1]==448 || extent[1]==512))
            s.sourceExtent={static_cast<std::uint32_t>(extent[0]),static_cast<std::uint32_t>(extent[1])};
    }
    bool gpuTimerRunning=false;
    const auto frameStart=std::chrono::steady_clock::now();
    double gatherMs=0.0;
    if(s.zeroToOne)gl.ClipControl(0x8CA1,0x935F);
    CollectGpuTime(s);
    CollectGpuMarks(s);
    CollectGpuCategoryMarks(s);
    GpuMark(s,"start");
    CollectDepthReadbacks(s);
    {
        auto kept=s.statistics;
        s.statistics=EcstasyVulkanFrameStatistics{};
        s.statistics.gpuMilliseconds=kept.gpuMilliseconds;
        s.statistics.completedGpuFrame=kept.completedGpuFrame;
        s.statistics.gpuTimeAvailable=kept.gpuTimeAvailable;
    }
    s.profile=Storage::GlFrameProfile{};
    const auto timerSlot=static_cast<unsigned int>(s.frameNumber&1u);
    if(s.timerQueries[timerSlot] && !s.timerPending[timerSlot]) {
        s.gl.BeginQuery(GL_TIME_ELAPSED,s.timerQueries[timerSlot]);
        s.timerPending[timerSlot]=true;s.timerFrames[timerSlot]=s.frameNumber;
        gpuTimerRunning=true;
    }
    {
        const auto before=s.scene.fbo;const auto beforeW=s.scene.width,beforeH=s.scene.height;
        EnsureScene(s);
        if(s.scene.fbo!=before || s.scene.width!=beforeW || s.scene.height!=beforeH)s.sceneHasImage=false;
    }

    EnsureProgram(s);
    EnsureBuffers(s);
    UseProgramCached(s,s.program.id);
    gl.BindVertexArray(s.vao);
    gl.Enable(GL_DEPTH_TEST);
    gl.DepthFunc(GL_LEQUAL);

    // Offscreen targets are cleared the first time a frame draws into them,
    // exactly like the Vulkan passes that begin with a clear.
    std::vector<int> clearedTargets;
    bool copiedDepth=false;
    std::uint32_t copiedFeedbackGroup=0;
    // The previous-frame image is only read by motion-blur/filter and
    // reflection draws. Its source, the resolved image of the last frame,
    // survives until the clear below, so copy it only when this frame reads it.
    if(s.sceneHasImage && s.scene.complete && s.scene.previous.fbo) {
        bool readsPrevious=false;
        for(const auto& command:frame.Commands())
            if(command.sampledPreviousFrame) {readsPrevious=true;break;}
        if(readsPrevious) {
            gl.Disable(GL_SCISSOR_TEST);
            gl.BindFramebuffer(GL_READ_FRAMEBUFFER,s.scene.resolved.fbo);
            gl.BindFramebuffer(GL_DRAW_FRAMEBUFFER,s.scene.previous.fbo);
            gl.BlitFramebuffer(0,0,static_cast<int>(s.width),static_cast<int>(s.height),
                0,0,static_cast<int>(s.width),static_cast<int>(s.height),GL_COLOR_BUFFER_BIT,GL_NEAREST);
        }
    }
    // Environment history: target 14 is updated a few faces at a time, so a
    // reader that asks for the previous frame needs the image from before
    // this frame's draws touch it.
    s.environmentHistoryValid=false;
    if(EcstasyFindNativeHistoryReaders(frame.Commands()).environment) {
        const auto found=s.targets.find(14);
        if(found!=s.targets.end() && found->second.complete && found->second.initialized) {
            const auto& source=found->second;
            auto& history=s.environmentHistory;
            if(!history.fbo || history.width!=source.width || history.height!=source.height) {
                CreateColorTarget(s,history,source.width,source.height,false);
                if(history.complete)SetOpaqueAlphaSwizzle(s,history);
            }
            if(history.complete) {
                gl.Disable(GL_SCISSOR_TEST);
                gl.BindFramebuffer(GL_READ_FRAMEBUFFER,source.fbo);
                gl.BindFramebuffer(GL_DRAW_FRAMEBUFFER,history.fbo);
                gl.BlitFramebuffer(0,0,static_cast<int>(source.width),static_cast<int>(source.height),
                    0,0,static_cast<int>(source.width),static_cast<int>(source.height),GL_COLOR_BUFFER_BIT,GL_NEAREST);
                s.environmentHistoryValid=true;
            }
        }
    }
    s.orderRuns.clear();
    if(s.scene.complete)ClearTarget(s,s.scene.fbo);
    s.particle.depthDirty[0]=s.particle.depthDirty[1]=true;
    s.particle.active=false;
    InvalidateDrawState(s);

    // Geometry batching. Each prepared draw is appended to a batch; the whole
    // batch is uploaded with a single glBufferData and then drawn in its
    // original order. The vertex data of the batch occupies the first region
    // of the streaming buffer and the indices the second, so a draw only needs
    // an index byte offset plus a base vertex. The buffer is never mapped nor
    // read while it is being drawn from.
    struct PendingDraw {
        const EcstasyDrawCommand* draw{};
        unsigned int fbo{};
        std::uint32_t width{},height{};
        std::uint32_t vertexStart{},indexStart{},indexCount{};
        bool lineTopology{};
        unsigned char div{}; // 0: normal, 2/4: drawn into the particle layer at 1/div size
        EcstasyNativeDraw prep;
    };
    // Per-draw clocks only run under HP2_GL_DEBUG; a clock read costs about
    // as much as the cached state work it would measure.
    const bool profiling=s.debug;
    const auto profileNow=[profiling]() {
        return profiling ? std::chrono::steady_clock::now():std::chrono::steady_clock::time_point{};
    };
    constexpr std::size_t kBlockDraws=1024;
    std::vector<PendingDraw> pending;
    pending.reserve(kBlockDraws);
    std::size_t pendingVertices=0,pendingIndices=0;

    // Two consecutive opaque/world draws that bind the same image and state
    // draw identically as one call: the triangles keep their order, and every
    // input renderPending reads (command fields, prepared raster/blend/shader
    // state, framebuffer) is compared.
    const auto canMerge=[](const PendingDraw& a,const PendingDraw& b) {
        const auto& da=*a.draw;const auto& db=*b.draw;
        switch(da.kind) {
            case EcstasyDrawKind::SolidStrip: case EcstasyDrawKind::SolidReflectionStrip:
            case EcstasyDrawKind::SolidSpecularStrip: case EcstasyDrawKind::WorldStrip:
            case EcstasyDrawKind::WorldPolygon: break;
            default: return false;
        }
        if(da.kind!=db.kind || a.fbo!=b.fbo || !da.target || !db.target || da.target->id!=db.target->id ||
           da.sampledTarget || db.sampledTarget || da.texture!=db.texture ||
           da.nativeRenderEggState!=db.nativeRenderEggState ||
           da.showcaseEnvironmentBlend!=db.showcaseEnvironmentBlend ||
           a.lineTopology!=b.lineTopology)return false;
        const auto& pa=a.prep;const auto& pb=b.prep;
        return pa.viewport==pb.viewport && pa.scissor==pb.scissor && pa.blend==pb.blend &&
            pa.blendConstant==pb.blendConstant && pa.depth==pb.depth && pa.depthWrite==pb.depthWrite &&
            pa.alphaTest==pb.alphaTest && pa.textureFunction==pb.textureFunction &&
            pa.minification==pb.minification && pa.lodScale==pb.lodScale &&
            pa.textureQScale==pb.textureQScale && pa.depthRange==pb.depthRange &&
            pa.screenLinearColor==pb.screenLinearColor && pa.lodK==pb.lodK &&
            pa.hasGlyphBounds==pb.hasGlyphBounds && pa.glyphBounds==pb.glyphBounds;
    };

    auto renderPending=[&](PendingDraw& entry) {
        const auto& draw=*entry.draw;
        const auto& prep=entry.prep;

        const unsigned category=SceneCategory(draw);
        ++s.profile.categoryDraws[category];
        if(s.sceneProfile)GpuMarkCategory(s,category);

        if(draw.target->id>=7 && draw.target->id<16) {
            auto& usage=s.targetUsage[draw.target->id];
            ++usage.draws;
            if(std::find(clearedTargets.begin(),clearedTargets.end(),draw.target->id)==clearedTargets.end()) {
                ++usage.frames;
                int w=static_cast<int>(draw.target->width),h=static_cast<int>(draw.target->height);
                // Report the physical raster (target 7 grows with the output).
                if(const auto found=s.targets.find(draw.target->id);found!=s.targets.end() && found->second.width) {
                    w=static_cast<int>(found->second.width);h=static_cast<int>(found->second.height);
                }
                if((usage.width!=w || usage.height!=h) && usage.width)++usage.sizeChanges;
                usage.width=w;usage.height=h;
            }
        }
        if(draw.target->id>=7 &&
           std::find(clearedTargets.begin(),clearedTargets.end(),draw.target->id)==clearedTargets.end()) {
            clearedTargets.push_back(draw.target->id);
            const auto found=s.targets.find(draw.target->id);
            if(found!=s.targets.end()) {
                auto& target=found->second;
                if(draw.target->id==14) {
                    // The environment target is updated partially; retain
                    // every untouched face from the previous frame.
                    if(!target.initialized) {ClearTarget(s,entry.fbo);target.initialized=true;}
                    else ClearDepthTarget(s,entry.fbo);
                } else {
                    ClearTarget(s,entry.fbo);target.initialized=true;
                }
                if(draw.target->id==7)s.particle.depthDirty[1]=true;
            }
            InvalidateDrawState(s);
        }
        bool half=entry.div!=0;
        if(half && s.particle.active && s.particle.srcFbo!=entry.fbo)EndParticleRun(s);
        if(half && !s.particle.active) {
            const bool mirror=draw.target->id==7;
            std::uint32_t sw=s.width,sh=s.height;
            if(mirror) {
                const auto found=s.targets.find(7);
                sw=found!=s.targets.end() ? found->second.width:0;
                sh=found!=s.targets.end() ? found->second.height:0;
            }
            half=BeginParticleRun(s,entry.div,mirror ? 1:0,entry.fbo,sw,sh);
        }
        if(!half && s.particle.active)EndParticleRun(s);
        // Any other draw may write depth; the layer depths are rebuilt lazily.
        if(!half && s.particleHalf && prep.depthWrite && draw.target->id<=7)
            s.particle.depthDirty[draw.target->id==7 ? 1:0]=true;
        ApplyCachedFramebuffer(s,half ? s.particle.fbo[s.particle.source]:entry.fbo);
        ApplyCachedVao(s,s.vao);

        const bool clamp=(draw.nativeRenderEggState&EcstasyRenderEggClampTopLeft)!=0 &&
            !draw.sampledTarget && draw.kind!=EcstasyDrawKind::ScreenFilterPolygon &&
            draw.kind!=EcstasyDrawKind::RenderTargetStrip;
        bool textured=false;
        const auto textureStart=profileNow();
        if(!BindDrawImage(s,draw,clamp,textured))return;
        if(profiling)s.profile.textureMs+=std::chrono::duration<double,std::milli>(
            std::chrono::steady_clock::now()-textureStart).count();
        const auto stateStart=profileNow();

        // Raster state. Viewport and scissor keep the top-left origin used by
        // the shared transform; see the file header.
        const int vx=static_cast<int>(prep.viewport[0]),vy=static_cast<int>(prep.viewport[1]);
        const int vw=static_cast<int>(prep.viewport[2]),vh=static_cast<int>(prep.viewport[3]);
        if(vw<=0 || vh<=0)return;
        ApplyCachedDepthRange(s,prep.depthRange[0],prep.depthRange[1]);
        const auto& scissorRect=prep.scissor;
        if(!(scissorRect[2]>0 && scissorRect[3]>0))return; // empty scissor rejects everything, as in Vulkan
        if(half) {
            // Run marking guarantees rectangles divisible by the divisor.
            const int div=s.particle.divisor;
            ApplyCachedViewport(s,vx/div,vy/div,vw/div,vh/div);
            const int halfScissor[4]={scissorRect[0]/div,scissorRect[1]/div,scissorRect[2]/div,scissorRect[3]/div};
            ApplyCachedScissor(s,halfScissor);
            auto& bounds=s.particle.bounds;
            bounds[0]=std::min(bounds[0],static_cast<int>(scissorRect[0]));
            bounds[1]=std::min(bounds[1],static_cast<int>(scissorRect[1]));
            bounds[2]=std::max(bounds[2],static_cast<int>(scissorRect[0]+scissorRect[2]));
            bounds[3]=std::max(bounds[3],static_cast<int>(scissorRect[1]+scissorRect[3]));
        } else {
            ApplyCachedViewport(s,vx,vy,vw,vh);
            if(s.diagTiny && draw.target->id<=6 &&
               (!s.diagTinySolid || draw.kind==EcstasyDrawKind::SolidStrip)) {
                const int tiny[4]={0,0,32,32};
                ApplyCachedScissor(s,tiny);
            } else ApplyCachedScissor(s,scissorRect.data());
        }

        const auto blend=DecodeBlend(prep.blend);
        if(profiling && blend.enable &&
           (blend.source==GL_DST_ALPHA || blend.source==GL_ONE_MINUS_DST_ALPHA ||
            blend.destination==GL_DST_ALPHA || blend.destination==GL_ONE_MINUS_DST_ALPHA))
            ++s.profile.dstAlphaBlends;
        if(half) {
            // Premultiplied accumulation: colour like the authored blend, alpha
            // as coverage (over: a+(1-As)*a, additive: unchanged).
            const bool additive=blend.destination==GL_ONE;
            gl.Enable(GL_BLEND);
            gl.BlendEquationSeparate(GL_FUNC_ADD,GL_FUNC_ADD);
            gl.BlendFuncSeparate(GL_SRC_ALPHA,blend.destination,additive ? GL_ZERO:GL_ONE,
                additive ? GL_ONE:GL_ONE_MINUS_SRC_ALPHA);
            s.drawState.blendValid=false;
            s.profile.stateCalls+=3;
            ++s.profile.particleHalfDraws;
        } else ApplyCachedBlend(s,blend,prep.blendConstant);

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
            // Direct override: the next draw must reapply its own blend word.
            s.drawState.blendValid=false;
            s.profile.stateCalls+=3;
        }

        ApplyCachedDepth(s,prep.depth,prep.depthWrite);

        int minification=static_cast<int>(prep.minification);
        if(!draw.sampledTarget && draw.kind!=EcstasyDrawKind::FlailerPolygon &&
           s.textureFilter!=EcstasyTextureFilter::Authored)minification=-2;
        // Opaque scene draws use a specialised variant (no discard, fewer
        // texture paths); post-process functions stay on the uber program.
        const bool sceneFunction=prep.textureFunction<4;
        const bool texturedDraw=!untextured;
        int variant=-1;
        if(sceneFunction && s.sceneProgram[0].valid) {
            const float qScaleValue=draw.kind==EcstasyDrawKind::FlailerPolygon ? 0.0f:prep.textureQScale;
            const bool special=clamp || prep.hasGlyphBounds || showcase || prep.screenLinearColor || qScaleValue!=0.0f;
            variant=SceneVariantIndex(texturedDraw,prep.alphaTest!=0,minification,special);
            if(!s.sceneProgram[variant].valid)variant=-1;
        }
        auto& p=variant>=0 ? s.sceneProgram[variant]:s.program;
        auto& u=variant>=0 ? s.sceneCache[variant]:s.uniformCache;
        UseProgramCached(s,p.id);
        ApplyCachedUniform1i(s,u,p.textureFunction,u.textureFunction,prep.textureFunction);
        ApplyCachedUniform1i(s,u,p.alphaTest,u.alphaTest,prep.alphaTest);
        ApplyCachedUniform1i(s,u,p.minification,u.minification,minification);
        ApplyCachedUniform1i(s,u,p.texturing,u.texturing,untextured ? 0:1);
        ApplyCachedUniform1i(s,u,p.showcaseBlend,u.showcaseBlend,showcase ? 1:0);
        ApplyCachedUniform1i(s,u,p.linearColor,u.linearColor,prep.screenLinearColor ? 1:0);
        ApplyCachedUniform1i(s,u,p.clampTopLeft,u.clampTopLeft,clamp ? 1:0);
        ApplyCachedUniform1f(s,u,p.lodScale,u.lodScale,prep.lodScale);
        ApplyCachedUniform1f(s,u,p.lodK,u.lodK,prep.lodK);
        ApplyCachedUniform1f(s,u,p.qScale,u.qScale,
            draw.kind==EcstasyDrawKind::FlailerPolygon ? 0.0f:prep.textureQScale);
        const float glyph[4]={
            prep.hasGlyphBounds ? prep.glyphBounds[0]:0.0f,
            prep.hasGlyphBounds ? prep.glyphBounds[1]:0.0f,
            prep.hasGlyphBounds ? prep.glyphBounds[2]:0.0f,
            prep.hasGlyphBounds ? prep.glyphBounds[3]:0.0f};
        ApplyCachedUniform4f(s,u,p.glyphBounds,u.glyphBounds,glyph);
        // Every mirrored location above has now been issued or verified.
        u.valid=true;
        if(profiling)s.profile.stateMs+=std::chrono::duration<double,std::milli>(
            std::chrono::steady_clock::now()-stateStart).count();

        if(s.debug && draw.kind==EcstasyDrawKind::ParticleGroup) {
            unsigned quads=0;
            s.profile.particleOverdraw+=ParticleQuadScreens(prep.vertices,quads);
            s.profile.particleQuads+=quads;
        }
        const auto drawCallStart=profileNow();
        const bool keepOpaqueAlpha=!s.textureSwizzle && draw.target->id==14;
        if(keepOpaqueAlpha)gl.ColorMask(1,1,1,0);
        const auto* indexOffset=reinterpret_cast<const void*>(static_cast<std::uintptr_t>(
            pendingVertices*sizeof(EcstasyNativeVertex)+entry.indexStart*sizeof(std::uint32_t)));
        if(s.baseVertex)
            gl.DrawElementsBaseVertex(entry.lineTopology ? GL_LINES:GL_TRIANGLES,
                static_cast<int>(entry.indexCount),GL_UNSIGNED_INT,indexOffset,
                static_cast<int>(entry.vertexStart));
        else
            gl.DrawElements(entry.lineTopology ? GL_LINES:GL_TRIANGLES,
                static_cast<int>(entry.indexCount),GL_UNSIGNED_INT,indexOffset);
        if(keepOpaqueAlpha)gl.ColorMask(1,1,1,1);
        if(profiling)s.profile.drawCallMs+=std::chrono::duration<double,std::milli>(
            std::chrono::steady_clock::now()-drawCallStart).count();
        if(!entry.lineTopology)s.profile.triangles+=entry.indexCount/3;
        ++s.profile.stateCalls;
        ++s.profile.draws;
        ++s.statistics.drawBatches;
        if(draw.kind==EcstasyDrawKind::ParticleGroup && draw.particleGroup)
            s.statistics.particles+=draw.particleGroup->size();
    };

    auto flushPending=[&]() {
        if(pending.empty())return;
        // Preparing the batch may have created or resized targets, which
        // rebinds GL objects behind the shadow's back.
        InvalidateDrawState(s);

        // The draw preparation is a pure function of the frame and the draw
        // command, so the block is prepared across the worker pool that the
        // Vulkan path already shares. Output order stays the source order.
        const auto prepareStart=std::chrono::steady_clock::now();
        hp2::RunNativeSceneJobs(pending.size(),[&](std::size_t index) {
            auto& entry=pending[index];
            entry.prep=EcstasyPrepareNativeDraw(frame,*entry.draw,entry.width,entry.height,
                s.logicalWidth,s.logicalHeight);
        },64);
        std::size_t kept=0;
        for(auto& entry:pending) {
            if(!entry.prep.valid)continue;
            if(s.mergeDraws && kept>0 && canMerge(pending[kept-1],entry)) {
                // The previous entry is the last one laid out, so the appended
                // vertices and indices stay contiguous with it.
                auto& previous=pending[kept-1];
                const auto base=static_cast<std::uint32_t>(previous.prep.vertices.size());
                previous.prep.vertices.insert(previous.prep.vertices.end(),
                    entry.prep.vertices.begin(),entry.prep.vertices.end());
                previous.prep.indices.reserve(previous.prep.indices.size()+entry.prep.indices.size());
                for(const auto index:entry.prep.indices)previous.prep.indices.push_back(index+base);
                previous.indexCount=static_cast<std::uint32_t>(previous.prep.indices.size());
                pendingVertices+=entry.prep.vertices.size();
                pendingIndices+=entry.prep.indices.size();
                ++s.profile.mergedDraws;
                continue;
            }
            entry.vertexStart=static_cast<std::uint32_t>(pendingVertices);
            entry.indexStart=static_cast<std::uint32_t>(pendingIndices);
            entry.indexCount=static_cast<std::uint32_t>(entry.prep.indices.size());
            entry.lineTopology=entry.prep.lineTopology;
            pendingVertices+=entry.prep.vertices.size();
            pendingIndices+=entry.prep.indices.size();
            if(&pending[kept]!=&entry)pending[kept]=std::move(entry);
            ++kept;
        }
        pending.resize(kept);
        // Why a particle draw cannot use the half-resolution layer (0 = it can).
        const auto skipReason=[&](const PendingDraw& e) {
            const auto& d=*e.draw;const auto& p=e.prep;
            if(d.kind!=EcstasyDrawKind::ParticleGroup)return -1;
            if(e.lineTopology || d.sampledTarget || !d.target)return 1; // other target
            if(d.target->id==7) {
                const auto found=s.targets.find(7);
                if(!s.particleMirror || found==s.targets.end() || !found->second.complete ||
                   found->second.fbo!=e.fbo || found->second.width>s.width || found->second.height>s.height)
                    return 1;
            } else if(d.target->id>=7 || e.fbo!=s.scene.fbo || !s.scene.complete)return 1;
            if(p.depthWrite)return 2;
            if(p.textureFunction>=4)return 3;
            const auto b=DecodeBlend(p.blend);
            if(!b.enable || b.equation!=GL_FUNC_ADD || b.source!=GL_SRC_ALPHA ||
               (b.destination!=GL_ONE_MINUS_SRC_ALPHA && b.destination!=GL_ONE))return 4;
            for(int i=0;i<4;++i)
                if((static_cast<int>(p.viewport[i])&1) || (static_cast<int>(p.scissor[i])&1))return 5;
            return p.scissor[2]>0 && p.scissor[3]>0 ? 0:5;
        };
        if(s.debug && s.particleHalf) {
            // Overdraw that stays at full resolution, by reason; the blend
            // words of reason 4 are what a wider layer would have to handle.
            for(const auto& e:pending) {
                const int reason=skipReason(e);
                if(reason<=0)continue;
                unsigned quads=0;
                const double area=ParticleQuadScreens(e.prep.vertices,quads);
                s.profile.particleSkipArea[reason]+=area;
                if(reason==4)s.particleSkipBlend[e.prep.blend]+=area;
            }
        }
        if(s.particleHalf && !s.particle.failed) {
            // A run is a stretch of consecutive eligible particle draws; it
            // is only worth a layer when its overdraw pays for the composite.
            const auto eligible=[&](const PendingDraw& e) {return skipReason(e)==0;};
            for(std::size_t i=0;i<pending.size();) {
                if(!eligible(pending[i])) {++i;continue;}
                std::size_t j=i;double area=0.0;
                // A run stays on one framebuffer (scene or rear-view target).
                for(;j<pending.size() && eligible(pending[j]) && pending[j].fbo==pending[i].fbo;++j) {
                    unsigned quads=0;
                    area+=ParticleQuadScreens(pending[j].prep.vertices,quads);
                }
                const bool mirror=pending[i].draw->target->id==7;
                std::uint32_t runWidth=s.width,runHeight=s.height;
                if(mirror) {
                    runWidth=s.targets[7].width;runHeight=s.targets[7].height;
                }
                const double minArea=mirror ? s.particleMirrorMinArea:s.particleMinArea;
                const double quarterArea=mirror ? s.particleMirrorQuarterArea:s.particleQuarterArea;
                if(area>=minArea && !(runWidth&1u) && !(runHeight&1u)) {
                    // Very large runs may drop to quarter resolution when every
                    // rectangle (and the target) divides by four.
                    bool quarter=quarterArea>0.0 && area>=quarterArea &&
                        runWidth%4==0 && runHeight%4==0;
                    for(std::size_t k=i;quarter && k<j;++k)
                        for(int c=0;c<4;++c)
                            if((static_cast<int>(pending[k].prep.viewport[c])&3) ||
                               (static_cast<int>(pending[k].prep.scissor[c])&3))quarter=false;
                    for(std::size_t k=i;k<j;++k)pending[k].div=quarter ? 4:2;
                    (quarter ? s.profile.particleQuarterArea:s.profile.particleHalfArea)+=area;
                } else s.profile.particleSkipArea[6]+=area; // run too small for a layer
                i=j;
            }
        }
        gatherMs+=std::chrono::duration<double,std::milli>(std::chrono::steady_clock::now()-prepareStart).count();
        if(pending.empty())return;
        const auto submitStart=profileNow();
        if(pendingVertices || pendingIndices) {
            const std::size_t vertexBytes=pendingVertices*sizeof(EcstasyNativeVertex);
            const std::size_t indexBytes=pendingIndices*sizeof(std::uint32_t);
            auto& scratch=s.geometryScratch;
            scratch.resize(vertexBytes+indexBytes);
            for(const auto& entry:pending) {
                const std::size_t bytes=entry.prep.vertices.size()*sizeof(EcstasyNativeVertex);
                if(bytes)std::memcpy(scratch.data()+entry.vertexStart*sizeof(EcstasyNativeVertex),
                    entry.prep.vertices.data(),bytes);
                const std::size_t indices=entry.prep.indices.size()*sizeof(std::uint32_t);
                if(!indices)continue;
                auto* destination=scratch.data()+vertexBytes+entry.indexStart*sizeof(std::uint32_t);
                if(s.baseVertex || entry.vertexStart==0) {
                    std::memcpy(destination,entry.prep.indices.data(),indices);
                } else {
                    std::uint32_t* out=reinterpret_cast<std::uint32_t*>(destination);
                    for(std::size_t i=0;i<entry.prep.indices.size();++i)
                        out[i]=static_cast<std::uint32_t>(entry.prep.indices[i])+entry.vertexStart;
                }
            }
            const auto uploadStart=profileNow();
            gl.BindBuffer(GL_ARRAY_BUFFER,s.vbo);
            gl.BufferData(GL_ARRAY_BUFFER,static_cast<long long>(scratch.size()),
                scratch.data(),GL_STREAM_COPY);
            if(profiling)s.profile.uploadMs+=std::chrono::duration<double,std::milli>(
                std::chrono::steady_clock::now()-uploadStart).count();
            s.profile.bufferUploads+=1;
            s.profile.uploadBytes+=vertexBytes+indexBytes;
        }
        for(auto& entry:pending)renderPending(entry);
        EndParticleRun(s);
        if(profiling)s.profile.drawSubmitMs+=std::chrono::duration<double,std::milli>(
            std::chrono::steady_clock::now()-submitStart).count();
        pending.clear();
        pendingVertices=0;
        pendingIndices=0;
    };

    if(s.sceneProfile)GpuMarkCategory(s,Storage::kSceneCategoryEnd);
    for(const auto& draw:frame.Commands()) {
        if(IsPostProcessKind(draw.kind)) {
            if(s.skipPasses) {
                const unsigned bit=draw.kind==EcstasyDrawKind::FogPass ? 0u:
                    draw.kind==EcstasyDrawKind::FocusMaskPass ? 1u:
                    draw.kind==EcstasyDrawKind::DepthOfFieldPass ? 2u:
                    draw.kind==EcstasyDrawKind::BlackAndWhitePass ? 3u:
                    draw.kind==EcstasyDrawKind::DestinationFilterPass ? 4u:5u;
                if(s.skipPasses&(1u<<bit))continue;
            }
            // The pass reads the scene as it stands, so everything prepared
            // before it must be drawn first.
            flushPending();
            if(s.sceneProfile)GpuMarkCategory(s,Storage::kSceneCategoryEnd);
            GpuMark(s,"draws");
            const char* const passLabel=draw.kind==EcstasyDrawKind::FogPass ? "fog":
                draw.kind==EcstasyDrawKind::FocusMaskPass ? "focus":
                draw.kind==EcstasyDrawKind::DepthOfFieldPass ? "dof":
                draw.kind==EcstasyDrawKind::BlackAndWhitePass ? "bw":
                draw.kind==EcstasyDrawKind::DestinationFilterPass ? "filter":"other";
            if((draw.kind==EcstasyDrawKind::FogPass || draw.kind==EcstasyDrawKind::FocusMaskPass) &&
               RenderPalettePass(s,frame,draw,copiedDepth)) {
                InvalidateDrawState(s);
                GpuMark(s,passLabel);
                continue;
            }
            if((draw.kind==EcstasyDrawKind::BlackAndWhitePass ||
                draw.kind==EcstasyDrawKind::DestinationFilterPass) &&
               RenderFeedbackPass(s,frame,draw,copiedFeedbackGroup)) {
                InvalidateDrawState(s);
                GpuMark(s,passLabel);
                continue;
            }
            if(draw.kind==EcstasyDrawKind::DepthOfFieldPass &&
               RenderDepthOfFieldPass(s,frame,draw,copiedFeedbackGroup)) {
                InvalidateDrawState(s);
                GpuMark(s,passLabel);
                continue;
            }
            const auto index=static_cast<std::size_t>(draw.kind);
            if(index<std::size(s.warnedUnsupported) && !s.warnedUnsupported[index]) {
                s.warnedUnsupported[index]=true;
                std::fprintf(stderr,"[OpenGL] post-process pass kind %zu is not implemented yet\n",index);
            }
            InvalidateDrawState(s);
            continue;
        }
        if(!draw.target)continue;
        // Optional throttle for the small offscreen targets: a skipped frame
        // keeps the previous image (no clear, no draws) as long as the target
        // already holds one.
        if(draw.target->id>=7 && draw.target->id<=14) {
            const unsigned every=draw.target->id==7 ? s.mirrorEvery:s.envEvery;
            if(every>1 && (s.frameNumber%every)!=0) {
                const auto found=s.targets.find(draw.target->id);
                if(found!=s.targets.end() && found->second.complete && found->second.initialized)continue;
            }
        }

        unsigned int fbo{};std::uint32_t targetWidth{},targetHeight{};
        BindSceneOrTarget(s,draw,fbo,targetWidth,targetHeight);
        if(!fbo || !targetWidth || !targetHeight)continue;

        if(s.diagOrder) {
            const int group=draw.target->id>=7 ? draw.target->id:0;
            if(!s.orderRuns.empty() && s.orderRuns.back().first==group)++s.orderRuns.back().second;
            else s.orderRuns.emplace_back(group,1);
        }
        PendingDraw entry;
        entry.draw=&draw;
        entry.fbo=fbo;
        entry.width=targetWidth;
        entry.height=targetHeight;
        pending.push_back(std::move(entry));
        if(pending.size()>=kBlockDraws)flushPending();
    }
    flushPending();
    if(s.sceneProfile)GpuMarkCategory(s,Storage::kSceneCategoryEnd);
    GpuMark(s,"draws");
    CheckError(s,"scene draws");

    // Publish any native source-depth tiles from the completed scene before
    // the depth attachment is retired for presentation.
    PublishDepthTransfers(s,frame);
    GpuMark(s,"depthPublish");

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
    s.sceneHasImage=true;
    GpuMark(s,"resolve");
    unsigned int presentSource=s.scene.resolved.fbo;
    unsigned int finalSource=s.scene.resolved.colorTexture;
    if(RenderSmaa(s)) {presentSource=s.scene.smaaOutput.fbo;finalSource=s.scene.smaaOutput.colorTexture;}
    GpuMark(s,"smaa");
    if(RenderFinalImagePass(s,finalSource))presentSource=s.scene.feedback.fbo;
    GpuMark(s,"final");
    gl.BindFramebuffer(GL_READ_FRAMEBUFFER,presentSource);
    gl.BindFramebuffer(GL_DRAW_FRAMEBUFFER,0);
    // Fit the logical canvas into the drawable, centred, like the Vulkan
    // present blit; the scene may be larger or smaller than the window.
    int drawableWidth=w,drawableHeight=h;
    if(s.getDrawableSize)s.getDrawableSize(s.nativeWindow,&drawableWidth,&drawableHeight);
    if(drawableWidth<=0 || drawableHeight<=0) {drawableWidth=w;drawableHeight=h;}
    const double fit=std::min(static_cast<double>(drawableWidth)/s.logicalWidth,
        static_cast<double>(drawableHeight)/s.logicalHeight);
    const int presentWidth=std::min(drawableWidth,static_cast<int>(std::lround(s.logicalWidth*fit)));
    const int presentHeight=std::min(drawableHeight,static_cast<int>(std::lround(s.logicalHeight*fit)));
    const int presentLeft=(drawableWidth-presentWidth)/2,presentTop=(drawableHeight-presentHeight)/2;
    // The blit overwrites the whole drawable when the image fills it, so the
    // clear (a full-screen write) is only needed for letterbox borders.
    gl.ColorMask(1,1,1,1);
    if(presentWidth<drawableWidth || presentHeight<drawableHeight) {
        gl.Disable(GL_SCISSOR_TEST);
        gl.ClearColor(0.0f,0.0f,0.0f,1.0f);
        gl.Clear(GL_COLOR_BUFFER_BIT);
    }
    gl.BlitFramebuffer(0,0,w,h,presentLeft,presentTop+presentHeight,presentLeft+presentWidth,presentTop,
        GL_COLOR_BUFFER_BIT,s.sharpScaling || (presentWidth==w && presentHeight==h) ? GL_NEAREST:GL_LINEAR);
    gl.BindFramebuffer(GL_FRAMEBUFFER,0);
    GpuMark(s,"presentBlit");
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

    if(s.debug) {
        auto& window=s.profileWindow;
        ++window.frames;
        window.total.draws+=s.profile.draws;
        window.total.fboBinds+=s.profile.fboBinds;
        window.total.textureBinds+=s.profile.textureBinds;
        window.total.samplerBinds+=s.profile.samplerBinds;
        window.total.uniformCalls+=s.profile.uniformCalls;
        window.total.stateCalls+=s.profile.stateCalls;
        window.total.bufferUploads+=s.profile.bufferUploads;
        window.total.uploadBytes+=s.profile.uploadBytes;
        window.total.drawSubmitMs+=s.profile.drawSubmitMs;
        window.total.textureMs+=s.profile.textureMs;
        window.total.stateMs+=s.profile.stateMs;
        window.total.uploadMs+=s.profile.uploadMs;
        window.total.drawCallMs+=s.profile.drawCallMs;
        window.total.particleOverdraw+=s.profile.particleOverdraw;
        window.total.particleQuads+=s.profile.particleQuads;
        window.total.dstAlphaBlends+=s.profile.dstAlphaBlends;
        window.total.particleRuns+=s.profile.particleRuns;
        window.total.particleHalfArea+=s.profile.particleHalfArea;
        window.total.particleQuarterArea+=s.profile.particleQuarterArea;
        for(int i=0;i<7;++i)window.total.particleSkipArea[i]+=s.profile.particleSkipArea[i];
        window.total.particleHalfDraws+=s.profile.particleHalfDraws;
        window.total.particleDepthPasses+=s.profile.particleDepthPasses;
        window.total.mergedDraws+=s.profile.mergedDraws;
        window.total.triangles+=s.profile.triangles;
        for(unsigned i=0;i<Storage::kSceneCategoryCount;++i)
            window.total.categoryDraws[i]+=s.profile.categoryDraws[i];
        if((s.frameNumber%180u)==0u) {
            const double frames=static_cast<double>(window.frames);
            const double draws=static_cast<double>(window.total.draws);
            std::fprintf(stderr,
                "[OpenGL] profile frames=%.0f draws/frame=%.1f fbo/frame=%.1f tex/frame=%.1f "
                "sampler/frame=%.1f uniform/frame=%.1f state/frame=%.1f uploads/frame=%.1f "
                "bytes/frame=%.0f drawMs/frame=%.2f perDrawUs=%.2f gatherMs=%.2f submitMs=%.2f "
                "texMs=%.2f stateMs=%.2f uploadMs=%.2f drawCallMs=%.2f "
                "particleQuads/frame=%.1f particleOverdraw=%.2f dstAlphaBlends/frame=%.1f "
                "halfRuns/frame=%.2f halfDraws/frame=%.1f halfDepth/frame=%.2f\n",
                frames,draws/frames,static_cast<double>(window.total.fboBinds)/frames,
                static_cast<double>(window.total.textureBinds)/frames,
                static_cast<double>(window.total.samplerBinds)/frames,
                static_cast<double>(window.total.uniformCalls)/frames,
                static_cast<double>(window.total.stateCalls)/frames,
                static_cast<double>(window.total.bufferUploads)/frames,
                static_cast<double>(window.total.uploadBytes)/frames,
                window.total.drawSubmitMs/frames,
                draws>0.0 ? window.total.drawSubmitMs*1000.0/draws : 0.0,
                s.statistics.gatherMilliseconds,s.statistics.recordSubmitMilliseconds,
                window.total.textureMs/frames,window.total.stateMs/frames,
                window.total.uploadMs/frames,window.total.drawCallMs/frames,
                static_cast<double>(window.total.particleQuads)/frames,window.total.particleOverdraw/frames,
                static_cast<double>(window.total.dstAlphaBlends)/frames,
                static_cast<double>(window.total.particleRuns)/frames,
                static_cast<double>(window.total.particleHalfDraws)/frames,
                static_cast<double>(window.total.particleDepthPasses)/frames);
            if(s.diagOrder) {
                std::fprintf(stderr,"[OpenGL] order runs=%zu:",s.orderRuns.size());
                for(std::size_t i=0;i<s.orderRuns.size() && i<120;++i)
                    std::fprintf(stderr," %dx%d",s.orderRuns[i].first,s.orderRuns[i].second);
                std::fprintf(stderr,"\n");
            }
            std::fprintf(stderr,"[OpenGL] merge %s merged/frame=%.1f tris/frame=%.0f\n",s.mergeDraws ? "on":"off",
                static_cast<double>(window.total.mergedDraws)/frames,static_cast<double>(window.total.triangles)/frames);
            if(s.particleHalf) {
                const double f=frames;
                std::fprintf(stderr,"[OpenGL] particles half=%.2f quarter=%.2f kept(target=%.2f depthWrite=%.2f texFn=%.2f blend=%.2f rect=%.2f smallRun=%.2f)",
                    window.total.particleHalfArea/f,window.total.particleQuarterArea/f,window.total.particleSkipArea[1]/f,window.total.particleSkipArea[2]/f,
                    window.total.particleSkipArea[3]/f,window.total.particleSkipArea[4]/f,window.total.particleSkipArea[5]/f,
                    window.total.particleSkipArea[6]/f);
                std::vector<std::pair<double,std::uint32_t>> top;
                for(const auto& [word,area]:s.particleSkipBlend)top.emplace_back(area,word);
                std::sort(top.rbegin(),top.rend());
                for(std::size_t i=0;i<top.size() && i<3;++i)
                    std::fprintf(stderr," blend0x%08x=%.2f",top[i].second,top[i].first/f);
                std::fprintf(stderr,"\n");
                s.particleSkipBlend.clear();
            }
            {
                bool any=false;
                for(unsigned id=7;id<16;++id) {
                    const auto& u=s.targetUsage[id];
                    if(!u.frames)continue;
                    std::fprintf(stderr,any ? " t%u=%dx%d redraw=%.2f draws/redraw=%.1f resize=%u":
                        "[OpenGL] targets t%u=%dx%d redraw=%.2f draws/redraw=%.1f resize=%u",
                        id,u.width,u.height,static_cast<double>(u.frames)/frames,
                        static_cast<double>(u.draws)/static_cast<double>(u.frames),u.sizeChanges);
                    any=true;
                }
                if(any)std::fprintf(stderr,"\n");
                for(auto& u:s.targetUsage)u=Storage::TargetUsage{};
            }
            if(s.sceneProfile) {
                auto& m=s.categoryMarks;
                const double cf=m.windowFrames ? static_cast<double>(m.windowFrames):frames;
                std::vector<std::pair<double,unsigned>> top;
                for(unsigned i=0;i<Storage::kSceneCategoryCount;++i)
                    if(m.window[i]>0.0)top.emplace_back(m.window[i],i);
                std::sort(top.rbegin(),top.rend());
                if(top.empty())std::fprintf(stderr,"[OpenGL] scene unavailable\n");
                else {
                    std::fprintf(stderr,"[OpenGL] scene");
                    double rest=0.0;
                    for(std::size_t i=0;i<top.size();++i) {
                        const unsigned category=top[i].second;
                        if(i<12)std::fprintf(stderr," %s=%.2f/%.0f",SceneCategoryLabel(category),
                            top[i].first/cf,static_cast<double>(window.total.categoryDraws[category])/frames);
                        else rest+=top[i].first;
                    }
                    if(rest>0.0)std::fprintf(stderr," other=%.2f",rest/cf);
                    std::fprintf(stderr,"\n");
                }
                for(auto& value:m.window)value=0.0;
                s.categoryMarks.windowFrames=0;
            }
            if(s.marks.windowFrames) {
                std::fprintf(stderr,"[OpenGL] gpu stages ms/frame:");
                for(const auto& [label,total]:s.marks.window)
                    std::fprintf(stderr," %s=%.2f",label.c_str(),total/static_cast<double>(s.marks.windowFrames));
                std::fprintf(stderr,"\n");
                s.marks.window.clear();s.marks.windowFrames=0;
            }
            s.profileWindow=Storage::GlProfileWindow{};
        }
    }

    s.statistics.submittedFrame=s.frameNumber;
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
    auto& s=*storage_;
    if(!s.ready)return;
    if(s.makeCurrent)s.makeCurrent(s.nativeWindow,s.context);
    CollectDepthReadbacks(s);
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
