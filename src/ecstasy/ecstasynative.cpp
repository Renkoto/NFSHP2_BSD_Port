// Shared native draw preprocessing implementation.
// The math here is copied verbatim from the Vulkan Gather path in
// ecstasye.cpp (resolveViewport + position lambda + per-kind vertex build +
// raster-state capture) so the OpenGL backend produces identical geometry.

#include "ecstasynative.hpp"

#include "indep/inc/NativeRenderSettings.hpp"
#include "indep/inc/Texture.hpp"
#include "indep/inc/FlailerChunks.hpp"
#include "bware/inc/bMath.hpp" // convertFloatToInt32

#include <exception>
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>

namespace hp2 {

namespace {

// Column-major 4x4 * (x,y,z,1) — matches eMulVector3(result, m, input).
std::array<float,4> mulPoint(const std::array<float,16>& m,const float in[3])
{
    return {m[0]*in[0]+m[4]*in[1]+m[8]*in[2]+m[12],
            m[1]*in[0]+m[5]*in[1]+m[9]*in[2]+m[13],
            m[2]*in[0]+m[6]*in[1]+m[10]*in[2]+m[14],
            m[3]*in[0]+m[7]*in[1]+m[11]*in[2]+m[15]};
}

// 128-unit shader color (uint32 = 0xAABBGGRR).
std::array<float,4> nativeColor(std::uint32_t color,float alphaScale)
{
    return {static_cast<float>(color&255u)/128.0f,
            static_cast<float>((color>>8)&255u)/128.0f,
            static_cast<float>((color>>16)&255u)/128.0f,
            static_cast<float>(color>>24)*alphaScale/128.0f};
}

struct Viewport {
    std::array<float,4> viewport{};        // x,y,w,h
    std::array<std::int32_t,4> scissor{};  // x,y,w,h
    std::array<float,4> unclipped{};       // viewport before display-translation clipping
    std::array<double,2> clipScale{{1.0,1.0}},clipOffset{};
};

Viewport resolveViewport(const EcstasyRenderTarget& target,std::int32_t destination,
    EcstasyUiPlacement placement,std::uint32_t outputWidth,std::uint32_t outputHeight,
    const std::array<double,2>& translation,
    std::uint32_t logicalWidth,std::uint32_t logicalHeight)
{
    Viewport r;
    const float width=static_cast<float>(target.width),height=static_cast<float>(target.height);
    const float sx=destination ? static_cast<float>(outputWidth)/width :
        static_cast<float>(outputWidth)/static_cast<float>(logicalWidth);
    const float sy=destination ? static_cast<float>(outputHeight)/height :
        static_cast<float>(outputHeight)/static_cast<float>(logicalHeight);
    const auto fitted=ecstasyNativeUiViewport(placement,
        {static_cast<float>(target.left),static_cast<float>(target.top),width,height});
    r.viewport={fitted[0]*sx,fitted[1]*sy,fitted[2]*sx,fitted[3]*sy};
    r.unclipped=r.viewport;
    if(translation[0]!=0.0 || translation[1]!=0.0) {
        const double x=static_cast<double>(r.viewport[0])+translation[0]*outputWidth;
        const double y=static_cast<double>(r.viewport[1])+translation[1]*outputHeight;
        const double w=r.viewport[2],h=r.viewport[3];
        const double left=std::clamp(x,0.0,static_cast<double>(outputWidth));
        const double top=std::clamp(y,0.0,static_cast<double>(outputHeight));
        const double right=std::clamp(x+w,0.0,static_cast<double>(outputWidth));
        const double bottom=std::clamp(y+h,0.0,static_cast<double>(outputHeight));
        if(right<=left || bottom<=top)return r;
        const double cw=right-left,ch=bottom-top;
        r.clipScale={{w/cw,h/ch}};
        r.clipOffset={{(2.0*(x-left)+w-cw)/cw,(2.0*(y-top)+h-ch)/ch}};
        r.viewport={static_cast<float>(left),static_cast<float>(top),
            static_cast<float>(cw),static_cast<float>(ch)};
        const auto l=static_cast<std::int32_t>(std::floor(left));
        const auto t=static_cast<std::int32_t>(std::floor(top));
        const auto rr=static_cast<std::int32_t>(std::ceil(right));
        const auto b=static_cast<std::int32_t>(std::ceil(bottom));
        r.scissor={{l,t,rr-l,b-t}};
    } else {
        const auto& vp=r.viewport;
        const auto left=std::clamp(static_cast<std::int32_t>(vp[0]),0,static_cast<std::int32_t>(outputWidth));
        const auto top=std::clamp(static_cast<std::int32_t>(vp[1]),0,static_cast<std::int32_t>(outputHeight));
        const auto right=std::clamp(static_cast<std::int32_t>(vp[0]+vp[2]),left,static_cast<std::int32_t>(outputWidth));
        const auto bottom=std::clamp(static_cast<std::int32_t>(vp[1]+vp[3]),top,static_cast<std::int32_t>(outputHeight));
        r.scissor={{left,top,right-left,bottom-top}};
    }
    return r;
}

std::uint16_t readU16(const std::uint8_t* p)
{
    return static_cast<std::uint16_t>(p[0]|(p[1]<<8));
}

float readFloat(const std::uint8_t* p)
{
    float value;
    std::memcpy(&value,p,sizeof(value));
    return value;
}

// 5-bit authored GS channel to the 128-unit shader range. The Vulkan raw
// solid vertex stores packed/16; the fragment shader decides the final
// modulation, so the exact same scale is used here.
std::array<float,4> solidColor(std::uint16_t packed,float alphaScale)
{
    return {static_cast<float>(packed&31u)/16.0f,
            static_cast<float>((packed>>5)&31u)/16.0f,
            static_cast<float>((packed>>10)&31u)/16.0f,alphaScale};
}

} // namespace

EcstasyNativeDraw EcstasyPrepareNativeDraw(const EcstasyFrame& frame,
    const EcstasyDrawCommand& draw,
    std::uint32_t outputWidth,std::uint32_t outputHeight,
    std::uint32_t logicalWidth,std::uint32_t logicalHeight)
{
    EcstasyNativeDraw out;
    if(!draw.target || draw.target->width<=0 || draw.target->height<=0)return out;

    const bool targetSample=draw.sampledTarget!=nullptr;
    const bool rearSample=draw.kind==EcstasyDrawKind::RenderTargetPolygon;
    const bool remap=draw.kind==EcstasyDrawKind::RenderTargetStrip;
    const bool reflection=draw.kind==EcstasyDrawKind::SolidReflectionStrip;
    const bool specular=draw.kind==EcstasyDrawKind::SolidSpecularStrip;
    const bool filter=draw.kind==EcstasyDrawKind::ScreenFilterPolygon;
    const bool screenPolygon=draw.kind==EcstasyDrawKind::ScreenPolygon;
    const bool particle=draw.kind==EcstasyDrawKind::ParticleGroup;
    const bool mirrorOverlay=draw.kind==EcstasyDrawKind::MirrorOverlayPolygon;
    const bool ui=draw.kind==EcstasyDrawKind::FlailerPolygon || rearSample ||
        mirrorOverlay || filter || remap || screenPolygon;
    const bool layeredUi=ui && (draw.rasterState[2]&255u)!=0;
    const std::int32_t destination=draw.target->id>=7 ? draw.target->id:0;

    const float displayWidth=static_cast<float>(draw.target->width);
    const float displayHeight=static_cast<float>(draw.target->height);

    auto placement=EcstasyUiPlacement::OriginalCanvas;
    if (rearSample) placement=EcstasyUiPlacement::CenteredCanvas;
    else if (draw.kind==EcstasyDrawKind::FlailerPolygon && (draw.rasterState[1]&0x01000000u))
        placement=draw.uiPlacement;
    if (placement==EcstasyUiPlacement::HudLeftDuringRace)
        placement=frame.ApplicationState()==6 ? EcstasyUiPlacement::HudLeft : EcstasyUiPlacement::OriginalCanvas;
    if (draw.kind==EcstasyDrawKind::FlailerPolygon && placement==EcstasyUiPlacement::OriginalCanvas &&
        !frame.InGamePresentation())
        placement=EcstasyUiPlacement::CenteredCanvas;

    const auto translation=destination ? std::array<double,2>{}:frame.DisplayTranslation();
    const auto raster=resolveViewport(*draw.target,destination,placement,
        outputWidth,outputHeight,translation,logicalWidth,logicalHeight);
    const auto& clipScale=raster.clipScale;
    const auto& clipOffset=raster.clipOffset;
    out.viewport=raster.viewport;
    out.scissor=raster.scissor;
    if(rearSample) {
        // Constrain the camera image to the authored PAL 160..352 x 20..84
        // quadrilateral so no rear-camera strip shows beyond the mirror.
        const auto& extent=frame.SourceDisplayExtent();
        const auto mirror=ecstasyNativeMirrorScissor(raster.unclipped[0],raster.unclipped[1],
            raster.unclipped[2],raster.unclipped[3],extent[0],extent[1],outputWidth,outputHeight,
            translation[0]*outputWidth,translation[1]*outputHeight);
        const auto x0=std::max(out.scissor[0],mirror.left);
        const auto y0=std::max(out.scissor[1],mirror.top);
        const auto x1=std::min(out.scissor[0]+out.scissor[2],mirror.right);
        const auto y1=std::min(out.scissor[1]+out.scissor[3],mirror.bottom);
        out.scissor={{x0,y0,std::max(x0,x1)-x0,std::max(y0,y1)-y0}};
    }

    float canvasWidth=640.0f,canvasHeight=480.0f;
    std::array<float,2> imageScale{{1.0f,1.0f}};
    if(placement==EcstasyUiPlacement::FitImage) {
        if(!draw.polygon || draw.polygon->vertices.size()<3)return out;
        const auto& corner=draw.polygon->vertices[2];
        canvasWidth=corner.position[0];canvasHeight=corner.position[1];
        if(canvasWidth<=0.0f || canvasHeight<=0.0f)return out;
        const float aspect=displayWidth*canvasHeight/(displayHeight*canvasWidth);
        imageScale={{std::min(1.0f,1.0f/aspect),std::min(1.0f,aspect)}};
    } else if(placement==EcstasyUiPlacement::CoverCanvas) {
        const float aspect=displayWidth*canvasHeight/(displayHeight*canvasWidth);
        imageScale={{std::max(1.0f,1.0f/aspect),std::max(1.0f,aspect)}};
    }

    const float maximumDepth=draw.target->format==0x31 ? 16777215.0f:65535.0f;

    // Raster-state capture (Vulkan lines 11116-11159), wire-guarded.
    const std::uint8_t* wire=(!targetSample && draw.texture && draw.texture->descriptor) ?
        draw.texture->descriptor->authoredRecord:nullptr;
    const bool hasWire=wire && draw.texture->descriptor->authoredRecordSize>0x77;
    out.blend=draw.rasterState[0];
    out.blendConstant=static_cast<float>(draw.rasterState[1]&255u)/128.0f;
    out.depth=(!ui || layeredUi || rearSample || mirrorOverlay || filter || screenPolygon);
    out.depthWrite=targetSample || filter ? draw.zWriteEnabled :
        layeredUi ? draw.zWriteEnabled && hasWire && wire[0x50]!=0 :
        !ui && draw.zWriteEnabled && !draw.depthSorted;
    if(reflection || specular || remap)out.depthWrite=false;
    out.textureFunction=targetSample || reflection ? 0:(hasWire ? wire[0x4e]:0);
    out.alphaTest=rearSample ? ecstasyNativeMirrorCompositeAlphaTest() :
        targetSample || reflection || specular || filter ? 0:
        (draw.texture && draw.texture->requiresDepthSort ? 1:0);
    out.minification=targetSample ? 2:(hasWire ? wire[0x70]:0);
    if(draw.kind==EcstasyDrawKind::FlailerPolygon)out.minification=-1;

    // Texture LOD (Vulkan lines 11145-11159).
    out.textureQScale=draw.textureQScale;
    out.lodScale=hasWire && !targetSample ? static_cast<float>(1u<<(wire[0x71]&3u)):1.0f;
    // Vulkan maps each world projection's depth into its own viewport
    // interval; without it shadows and near-projection geometry mis-sort.
    if(!ui && !particle) {
        try {out.depthRange=ecstasyNativeDepthRange(draw.clipToScreen.data(),draw.target->format);}
        catch(const std::exception&) {out.depthRange={{0.0f,1.0f}};}
    }
    out.screenLinearColor=(draw.kind==EcstasyDrawKind::SolidStrip || reflection || specular) &&
        frame.ApplicationState()==3;
    std::int32_t mipK=0;
    if(hasWire) {
        mipK=static_cast<std::int32_t>(readU16(wire+0x72)&0xfff);
        if(mipK&0x800)mipK-=0x1000;
    }
    if(draw.kind==EcstasyDrawKind::SolidStrip && draw.strip)
        mipK=static_cast<std::uint8_t>(draw.strip->autoK);
    else if(draw.kind==EcstasyDrawKind::WorldPolygon || draw.kind==EcstasyDrawKind::WorldStrip)
        mipK=0;
    out.lodK=static_cast<float>(mipK)*0.0625f;

    // Authored glyph atlas bounds (Vulkan lines 11077-11086). Clamping the
    // sampled UV to this cell stops filtered fonts from bleeding into the
    // neighbouring glyph at higher output resolutions.
    if(draw.kind==EcstasyDrawKind::FlailerPolygon && draw.polygon) {
        const auto& bounds=draw.polygon->glyphSamplingBounds;
        if(bounds[2]>0.0f && bounds[3]>0.0f && bounds[0]>0.0f && bounds[1]>0.0f &&
           bounds[2]>=bounds[0] && bounds[3]>=bounds[1] &&
           bounds[2]<=1.0f && bounds[3]<=1.0f) {
            out.glyphBounds=bounds;out.hasGlyphBounds=true;
        }
    }

    // Blend override (Vulkan lines 11160-11173).
    if((draw.kind==EcstasyDrawKind::SolidStrip || draw.kind==EcstasyDrawKind::WorldStrip ||
        draw.kind==EcstasyDrawKind::WorldPolygon || particle || mirrorOverlay || screenPolygon) &&
        hasWire && (!screenPolygon || !(draw.rasterState[1]&0x00ff0000u))) {
        const auto alpha=wire[0x76];
        out.blend=(alpha&3u)|(((alpha>>2)&3u)<<8)|(((alpha>>4)&3u)<<16)|(((alpha>>6)&3u)<<24);
        out.blendConstant=static_cast<float>(wire[0x77])/128.0f;
    }
    if(hasWire && (draw.kind==EcstasyDrawKind::SolidStrip || draw.kind==EcstasyDrawKind::WorldStrip ||
        draw.kind==EcstasyDrawKind::WorldPolygon || particle || mirrorOverlay || screenPolygon)) {
        // Vulkan lines 11179-11180: textured geometry alpha-tests unless the
        // authored full-alpha flag (or target 14) disables it.
        const bool fullAlpha=(wire[0x4f]!=0) || draw.texture->drawFlag4Enabled;
        out.alphaTest=fullAlpha || draw.target->id==14 ? 0:2;
        // Source context bit1 is descriptor50 gated by the captured Z-write
        // state, not by depth sorting (Vulkan line 11183). Without it shadow
        // and overlay strips write depth and hide later geometry.
        out.depthWrite=draw.zWriteEnabled && wire[0x50]!=0;
    }

    // Vertex transform (Vulkan position lambda, lines 11260-11307).
    const bool scaled=(draw.rasterState[1]&0x01000000u)!=0;
    const auto& sourceExtent=frame.SourceDisplayExtent();
    const float uiWidth=rearSample ? static_cast<float>(sourceExtent[0]):
        scaled ? canvasWidth:displayWidth;
    const float uiHeight=rearSample ? static_cast<float>(sourceExtent[1]):
        scaled ? canvasHeight:displayHeight;
    static constexpr float layerDepths[29]={10,11,12,13,14,15,16,17,18,19,20,21,22,23,24,25,
        5,6,7,8,5,4,3,2,1,1,2,3,4};

    auto position=[&](const float input[3]) -> std::array<float,4> {
        std::array<float,4> result{};
        if(ui) {
            float projectedDepth=0.0f;
            if(layeredUi || rearSample || mirrorOverlay || filter || screenPolygon) {
                float sourceDepth=input[2];
                if(layeredUi) {
                    const auto layer=convertFloatToInt32(input[2]);
                    const float maximum=draw.target->format==0x31 ? 16777215.0f:65535.0f;
                    sourceDepth=layer>=0 && layer<29 ?
                        (layer>=20 && layer<=24 ? layerDepths[layer]:maximum-layerDepths[layer]):sourceDepth;
                }
                projectedDepth=static_cast<float>(1.0-static_cast<double>(sourceDepth)/maximumDepth);
            }
            result={(input[0]*2.0f/uiWidth-1.0f)*imageScale[0],
                    (input[1]*2.0f/uiHeight-1.0f)*imageScale[1],projectedDepth,1.0f};
        } else {
            result=mulPoint(draw.localToClip,input);
            result[2]=(result[2]+result[3])*0.5f;
        }
        if(translation[0]!=0.0 || translation[1]!=0.0) {
            result[0]=static_cast<float>(result[0]*clipScale[0]+result[3]*clipOffset[0]);
            result[1]=static_cast<float>(result[1]*clipScale[1]+result[3]*clipOffset[1]);
        }
        return result;
    };

    auto push=[&](const std::array<float,4>& p,const std::array<float,3>& uv,
                  const std::array<float,4>& color) -> std::uint32_t {
        EcstasyNativeVertex v;
        v.position=p;v.uvq=uv;v.color=color;
        const auto index=static_cast<std::uint32_t>(out.vertices.size());
        out.vertices.push_back(v);
        return index;
    };

    if(particle) {
        if(!draw.particleGroup)return out;
        for(const auto& quad:*draw.particleGroup) {
            const auto color=nativeColor(quad.color,draw.alphaScale);
            const std::uint32_t base=static_cast<std::uint32_t>(out.vertices.size());
            for(std::size_t c=0;c<4;++c) {
                float point[3]={quad.clipXY[c][0],quad.clipXY[c][1],quad.depth};
                std::array<float,4> p{{point[0],point[1],point[2],1.0f}};
                if(translation[0]!=0.0 || translation[1]!=0.0) {
                    p[0]=static_cast<float>(p[0]*clipScale[0]+clipOffset[0]);
                    p[1]=static_cast<float>(p[1]*clipScale[1]+clipOffset[1]);
                }
                push(p,{{quad.uv[c][0],quad.uv[c][1],1.0f}},color);
            }
            for(const auto corner:{0u,1u,2u,1u,3u,2u})
                out.indices.push_back(base+corner);
        }
    } else if(draw.kind==EcstasyDrawKind::WorldStrip || remap) {
        if(!draw.worldStrip)return out;
        const auto& strip=*draw.worldStrip;
        const std::uint32_t first=static_cast<std::uint32_t>(out.vertices.size());
        for(const auto& source:strip) {
            auto color=nativeColor(source.color,draw.alphaScale);
            if(targetSample)color[3]*=128.0f/255.0f;
            push(position(source.position.data()),
                {{source.textureCoordinate[0],source.textureCoordinate[1],1.0f}},color);
        }
        for(std::size_t t=2;t<strip.size();++t) {
            const std::size_t idx[]={t-2+(t&1u),t-1-(t&1u),t};
            for(auto i:idx)out.indices.push_back(first+static_cast<std::uint32_t>(i));
        }
    } else if(draw.kind==EcstasyDrawKind::SolidStrip || reflection || specular) {
        if(!draw.strip || draw.strip->positions.empty())return out;
        const auto& strip=*draw.strip;
        // Texture animation scroll (Vulkan lines 11325-11342). It is added to
        // the authored ST before perspective division by the shading path.
        std::array<float,2> scroll{{0.0f,0.0f}};
        if(!reflection) {
            const auto* textureRecord=draw.orderingTexture ?
                (draw.orderingTexture->descriptor ? draw.orderingTexture->descriptor->authoredRecord:nullptr):
                (draw.texture && draw.texture->descriptor ? draw.texture->descriptor->authoredRecord:nullptr);
            const auto scrollMode=textureRecord ? static_cast<std::int8_t>(textureRecord[0x79]):0;
            if(scrollMode) {
                const bool override=textureAnimationScrollSpeed[0]!=0.0f ||
                    textureAnimationScrollSpeed[1]!=0.0f;
                for(std::size_t axis=0;axis<2;++axis) {
                    const auto rate=override ? textureAnimationScrollSpeed[axis]/
                        static_cast<float>(static_cast<std::int16_t>(readU16(textureRecord+0x24+axis*2))):
                        readFloat(textureRecord+0x7c+axis*4);
                    scroll[axis]=TextureInfo::GetScroll(frame.TextureTime(),rate,
                        override ? textureAnimationScrollMode:scrollMode,
                        override ? textureAnimationScrollInterval:readFloat(textureRecord+0x84));
                }
            }
        }
        const bool lit=(draw.drawFlags&0xc0u)!=0;
        const bool shade=reflection || lit || draw.alphaScale!=1.0f ||
            scroll[0]!=0.0f || scroll[1]!=0.0f;
        const bool canShade=draw.lightContext && draw.lightMaterial;
        const bool wireframe=(draw.nativeRenderEggState&EcstasyRenderEggWireframe)!=0;
        out.lineTopology=wireframe;
        std::vector<std::uint32_t> remap(static_cast<std::size_t>(strip.positions.size()),
            UINT32_MAX);
        const auto emit=[&](std::size_t vi) {
            if(vi>=strip.positions.size())return;
            std::uint32_t index=remap[vi];
            if(index==UINT32_MAX) {
                const auto& p=strip.positions[vi];
                float in[3]={p[0],p[1],p[2]};
                const std::uint16_t packed=vi<strip.colors.size() ? strip.colors[vi]:0u;
                std::array<float,3> normal{{0.0f,0.0f,0.0f}};
                if(vi<strip.normals.size())normal=strip.normals[vi];
                std::array<float,3> uv{{0.0f,0.0f,1.0f}};
                if(vi<strip.textureCoordinates.size())
                    uv={{strip.textureCoordinates[vi][0],strip.textureCoordinates[vi][1],1.0f}};
                std::array<float,4> color=solidColor(packed,draw.alphaScale);
                if(shade && canShade) {
                    if(reflection) {
                        const auto reflected=EcstasyReflectVertex(*draw.lightContext,*draw.lightMaterial,
                            in,normal.data(),packed,draw.drawFlags);
                        uv={{reflected.uv[0],reflected.uv[1],1.0f}};
                        color=reflected.color;
                        // Vulkan mode&2 folds a current-target sample's
                        // alpha into the 128-unit range.
                        if(targetSample)color[3]*=128.0f/255.0f;
                    } else {
                        uv[0]+=scroll[0];uv[1]+=scroll[1];
                        if(lit) {
                            color=EcstasyLitVertexColor(*draw.lightContext,*draw.lightMaterial,
                                in,normal.data(),packed,draw.drawFlags);
                            color[3]*=draw.alphaScale;
                        }
                    }
                } else if(shade) {
                    // No lighting context: still honour the scroll/alpha
                    // pass-through that the native shader would apply.
                    uv[0]+=scroll[0];uv[1]+=scroll[1];
                }
                index=push(position(in),uv,color);
                remap[vi]=index;
            }
            out.indices.push_back(index);
        };
        if(wireframe) {
            // Original AttachMicroCode wireframe is GS LINE_STRIP over the
            // source FIFO, not triangle outlines. ADC1 still suppresses the
            // segment for a disabled vertex.
            for(std::size_t current=1;current<strip.positions.size();++current) {
                if(current<64 && (strip.drawDisableMask&(std::uint64_t(1)<<current)))continue;
                emit(current-1);emit(current);
            }
        } else {
            const auto& triOrder=strip.nativeTriangleOrder;
            const std::size_t triCount=triOrder.size()/3;
            for(std::size_t t=0;t<triCount;++t)
                for(int i=0;i<3;++i)emit(triOrder[t*3+i]);
        }
    } else {
        if(!draw.polygon || draw.polygon->vertices.size()<4)return out;
        const std::size_t polygonIndices[]={0,1,3,1,2,3};
        std::array<std::uint32_t,4> decoded{};
        unsigned decodedMask{};
        for(auto index:polygonIndices) {
            if(decodedMask&(1u<<index)) {out.indices.push_back(decoded[index]);continue;}
            const auto& source=draw.polygon->vertices[index];
            auto color=nativeColor(source.color,draw.alphaScale);
            if(targetSample)color[3]*=128.0f/255.0f;
            const auto projected=position(source.position.data());
            std::array<float,3> uv{{source.textureCoordinate[0],source.textureCoordinate[1],
                source.textureCoordinate[2]}};
            // Rear-view composite skips the camera-only column and bilinear bleed.
            if(rearSample)uv[0]=ecstasyNativeMirrorMaskedSampleU(uv[0]);
            if(filter && draw.sampledPreviousFrame && destination==0) {
                // The previous image already contains the translated display;
                // sample it at the current fragment pixel centres.
                uv[0]=(out.viewport[0]+(projected[0]+1.0f)*0.5f*out.viewport[2])/static_cast<float>(outputWidth);
                uv[1]=(out.viewport[1]+(projected[1]+1.0f)*0.5f*out.viewport[3])/static_cast<float>(outputHeight);
            }
            decoded[index]=push(projected,uv,color);
            decodedMask|=1u<<index;
            out.indices.push_back(decoded[index]);
        }
    }

    out.valid=!out.vertices.empty() && !out.indices.empty();
    return out;
}

} // namespace hp2