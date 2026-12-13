#include "OpenGlRenderer.h"
#include "DisplayGeometry.h"
#include "TextureRowCache.h"
#include "Machine.h"
#include "DisplayBitmap.h"
#include <SDL.h>
#include <algorithm>
#include <array>
#include <cstdint>
#include <stdexcept>
#include <string>

namespace {
using GLenum=unsigned int;
using GLuint=unsigned int;
using GLint=int;
using GLsizei=int;
using GLchar=char;
using GLboolean=unsigned char;
using GLbitfield=unsigned int;
constexpr GLenum VERTEX_SHADER=0x8B31,FRAGMENT_SHADER=0x8B30;
constexpr GLenum COMPILE_STATUS=0x8B81,LINK_STATUS=0x8B82;
constexpr GLenum TEXTURE_2D=0x0DE1, TEXTURE0=0x84C0;
constexpr GLenum TEXTURE_MIN_FILTER=0x2801,TEXTURE_MAG_FILTER=0x2800;
constexpr GLenum TEXTURE_WRAP_S=0x2802,TEXTURE_WRAP_T=0x2803;
constexpr GLenum NEAREST=0x2600,CLAMP_TO_EDGE=0x812F;
constexpr GLenum R8UI=0x8232,RED_INTEGER=0x8D94,UNSIGNED_BYTE=0x1401;
constexpr GLenum UNPACK_ALIGNMENT=0x0CF5;
constexpr GLenum COLOR_BUFFER_BIT=0x00004000,SCISSOR_TEST=0x0C11;
constexpr GLenum TRIANGLES=0x0004;

struct Api {
#define GL_FN(ret,name,...) using name##Proc=ret(*)(__VA_ARGS__); name##Proc name=nullptr;
    GL_FN(GLuint,CreateShader,GLenum)
    GL_FN(void,ShaderSource,GLuint,GLsizei,const GLchar* const*,const GLint*)
    GL_FN(void,CompileShader,GLuint)
    GL_FN(void,GetShaderiv,GLuint,GLenum,GLint*)
    GL_FN(void,GetShaderInfoLog,GLuint,GLsizei,GLsizei*,GLchar*)
    GL_FN(void,DeleteShader,GLuint)
    GL_FN(GLuint,CreateProgram)
    GL_FN(void,AttachShader,GLuint,GLuint)
    GL_FN(void,LinkProgram,GLuint)
    GL_FN(void,GetProgramiv,GLuint,GLenum,GLint*)
    GL_FN(void,GetProgramInfoLog,GLuint,GLsizei,GLsizei*,GLchar*)
    GL_FN(void,DeleteProgram,GLuint)
    GL_FN(void,UseProgram,GLuint)
    GL_FN(void,GenVertexArrays,GLsizei,GLuint*)
    GL_FN(void,BindVertexArray,GLuint)
    GL_FN(void,DeleteVertexArrays,GLsizei,const GLuint*)
    GL_FN(void,GenTextures,GLsizei,GLuint*)
    GL_FN(void,BindTexture,GLenum,GLuint)
    GL_FN(void,TexParameteri,GLenum,GLenum,GLint)
    GL_FN(void,TexImage2D,GLenum,GLint,GLint,GLsizei,GLsizei,GLint,GLenum,GLenum,const void*)
    GL_FN(void,TexSubImage2D,GLenum,GLint,GLint,GLint,GLsizei,GLsizei,GLenum,GLenum,const void*)
    GL_FN(void,DeleteTextures,GLsizei,const GLuint*)
    GL_FN(void,ActiveTexture,GLenum)
    GL_FN(GLint,GetUniformLocation,GLuint,const GLchar*)
    GL_FN(void,Uniform1i,GLint,GLint)
    GL_FN(void,Uniform1ui,GLint,GLuint)
    GL_FN(void,Uniform4uiv,GLint,GLsizei,const GLuint*)
    GL_FN(void,Uniform2i,GLint,GLint,GLint)
    GL_FN(void,Viewport,GLint,GLint,GLsizei,GLsizei)
    GL_FN(void,ClearColor,float,float,float,float)
    GL_FN(void,Clear,GLbitfield)
    GL_FN(void,Enable,GLenum)
    GL_FN(void,Disable,GLenum)
    GL_FN(void,Scissor,GLint,GLint,GLsizei,GLsizei)
    GL_FN(void,DrawArrays,GLenum,GLint,GLsizei)
    GL_FN(void,PixelStorei,GLenum,GLint)
#undef GL_FN
    Api() {
#define LOAD(name) do { name=reinterpret_cast<name##Proc>(SDL_GL_GetProcAddress("gl" #name)); if(!name)throw std::runtime_error("OpenGL 3.3 function missing: gl" #name); } while(false)
        LOAD(CreateShader);LOAD(ShaderSource);LOAD(CompileShader);
        LOAD(GetShaderiv);LOAD(GetShaderInfoLog);LOAD(DeleteShader);
        LOAD(CreateProgram);LOAD(AttachShader);LOAD(LinkProgram);
        LOAD(GetProgramiv);LOAD(GetProgramInfoLog);LOAD(DeleteProgram);
        LOAD(UseProgram);LOAD(GenVertexArrays);LOAD(BindVertexArray);
        LOAD(DeleteVertexArrays);LOAD(GenTextures);LOAD(BindTexture);
        LOAD(TexParameteri);LOAD(TexImage2D);LOAD(TexSubImage2D);
        LOAD(DeleteTextures);LOAD(ActiveTexture);LOAD(GetUniformLocation);
        LOAD(Uniform1i);LOAD(Uniform1ui);LOAD(Uniform4uiv);LOAD(Uniform2i);
        LOAD(Viewport);LOAD(ClearColor);LOAD(Clear);LOAD(Enable);
        LOAD(Disable);LOAD(Scissor);LOAD(DrawArrays);LOAD(PixelStorei);
#undef LOAD
    }
};

constexpr const char* vertexSource=R"GLSL(#version 330 core
void main() {
    vec2 xy = vec2((gl_VertexID==1)?3.0:-1.0,
                   (gl_VertexID==2)?3.0:-1.0);
    gl_Position=vec4(xy,0.0,1.0);
}
)GLSL";

constexpr const char* fragmentSource=R"GLSL(#version 330 core
uniform usampler2D uVram;
uniform usampler2D uText;
uniform usampler2D uAnk;
uniform uvec4 uPalette0;
uniform uvec4 uPalette1;
uniform ivec2 uOrigin;
uniform ivec2 uViewportSize;
uniform int uScanlines;
uniform int uHeight;
uniform int uGraphics;
uniform int uGraphicsOptions;
uniform int uTextEnabled;
uniform int uPage;
uniform int uDisplayAddress;
uniform int uTextStart;
uniform int uColumns;
uniform int uRows;
uniform int uCursorOffset;
uniform int uCursorFirst;
uniform int uCursorLast;
uniform int uCursorRasterCount;
uniform int uCursorVisible;
out vec4 outputColor;

uint vramByte(int address) {
    return texelFetch(uVram,ivec2(address%1024,address/1024),0).r;
}
uint textByte(int address) {
    int offset=address&4095;
    return texelFetch(uText,ivec2(offset%256,offset/256),0).r;
}
uint ankByte(int character,int row) {
    int offset=character*16+row;
    return texelFetch(uAnk,ivec2(offset%256,offset/256),0).r;
}
uint palette(uint index) {
    if(index<4u)return uPalette0[int(index)];
    return uPalette1[int(index-4u)];
}
vec4 rgba(uint c) {
    return vec4(float((c>>16u)&255u),float((c>>8u)&255u),
                float(c&255u),255.0)/255.0;
}
// The texture contains three 64 KiB bitplanes. Decode the selected
// logical raster and apply the programmed palette index mask.
uint graphicsPixel(ivec2 pixel) {
    if(uGraphics==0)return 0u;
    int height=uGraphicsOptions<0?uHeight:((uGraphicsOptions&64)!=0?400:200);
    int pageSize=height==400?32768:16384;
    int page=height==400?uPage/2:uPage;
    int scan=(pixel.y*height/uHeight)*80+pixel.x/8;
    int address=(page*pageSize+((uDisplayAddress+scan)&32767))&65535;
    uint mask=128u>>uint(pixel.x%8);
    uint index=0u;
    for(int plane=0;plane<3;++plane) {
        if((vramByte(address+plane*65536)&mask)!=0u)
            index|=1u<<uint(plane);
    }
    if(uGraphicsOptions>=0)index&=uint(uGraphicsOptions&7);
    return palette(index);
}
uint textColor(uint index) {
    uint rgb=index&7u;
    uint level=(index&8u)!=0u?255u:192u;
    if(rgb==0u)return (index&8u)!=0u?0x606060u:0u;
    return ((rgb&2u)!=0u?level<<16u:0u) |
           ((rgb&4u)!=0u?level<<8u:0u) |
           ((rgb&1u)!=0u?level:0u);
}
uint fontMask(uint ch,int raster,int cellHeight) {
    if(ch==0u || ch==32u || raster>=16)return 0u;
    uint mask=ankByte(int(ch),raster);
    if(uHeight==200 && raster+1<16 && raster+1<cellHeight) {
        mask|=ankByte(int(ch),raster+1);
        if(raster==14) {
            uint overlap=mask&(ankByte(int(ch),12)|ankByte(int(ch),13));
            if((overlap&(overlap>>1u)&(overlap>>2u))!=0u)mask&=~overlap;
        }
    }
    return mask;
}
uint textPixel(ivec2 pixel,uint background) {
    if(uTextEnabled==0 || uColumns<=0 || uColumns>160 ||
       uRows<=0 || uRows>100)return background;
    ivec2 cellSize=ivec2(640/uColumns,400/uRows);
    ivec2 raster=ivec2(pixel.x,pixel.y*400/uHeight);
    ivec2 cell=raster/cellSize;
    if(cell.x>=uColumns || cell.y>=uRows)return background;
    ivec2 within=raster-cell*cellSize;
    int number=cell.y*uColumns+cell.x;
    int address=uTextStart+number*2;
    uint ch=textByte(address),attr=textByte(address+1);
    int bit=within.x/(cellSize.x>8?2:1);
    bool ink=false;
    if(bit<8)ink=(fontMask(ch,within.y,cellSize.y)&(1u<<uint(bit)))!=0u;
    bool reverse=(attr&8u)!=0u;
    uint color=ink!=reverse?textColor((attr&7u)|((attr&32u)!=0u?8u:0u)):background;
    if(uCursorVisible!=0) {
        int delta=(uCursorOffset-uTextStart)&4095;
        if((delta&1)==0 && delta/2==number) {
            int first=within.y*uCursorRasterCount/cellSize.y;
            int last=min(cellSize.y-1,within.y+(uHeight==200?1:0))
                     *uCursorRasterCount/cellSize.y;
            if(last>=uCursorFirst && first<=uCursorLast)color^=0x00ffffffu;
        }
    }
    return color;
}
void main() {
    ivec2 p=ivec2(gl_FragCoord.xy)-uOrigin;
    // Sample the guest directly at physical pixel centers.
    int x=int((float(p.x)+0.5)*640.0/float(uViewportSize.x));
    int y=int((float(uViewportSize.y-1-p.y)+0.5)*400.0/float(uViewportSize.y));
    ivec2 pixel=ivec2(clamp(x,0,639),clamp(y,0,399)*uHeight/400);
    outputColor=rgba(textPixel(pixel,graphicsPixel(pixel)));
    if(uScanlines!=0 && (y&1)==1)outputColor.rgb*=0.5;
}
)GLSL";

GLuint compileShader(const Api& gl,GLenum kind,const char* source) {
    const GLuint shader=gl.CreateShader(kind);
    gl.ShaderSource(shader,1,&source,nullptr);
    gl.CompileShader(shader);
    GLint ok=0;
    gl.GetShaderiv(shader,COMPILE_STATUS,&ok);
    if(!ok) {
        std::array<char,4096> msg{};
        gl.GetShaderInfoLog(shader,static_cast<GLsizei>(msg.size()),nullptr,msg.data());
        gl.DeleteShader(shader);
        throw std::runtime_error(std::string("GLSL compile failed: ")+msg.data());
    }
    return shader;
}
} // namespace

struct OpenGlRenderer::Impl {
    Api gl;
    GLuint program=0,vao=0;
    std::array<GLuint,3> textures{};
    TextureRowCache<1024,192> vramCache;
    TextureRowCache<256,16> textCache,ankCache;
    Impl() {
        const GLuint vertex=compileShader(gl,VERTEX_SHADER,vertexSource);
        const GLuint fragment=compileShader(gl,FRAGMENT_SHADER,fragmentSource);
        program=gl.CreateProgram();
        gl.AttachShader(program,vertex);
        gl.AttachShader(program,fragment);
        gl.LinkProgram(program);
        gl.DeleteShader(vertex);
        gl.DeleteShader(fragment);
        GLint ok=0;
        gl.GetProgramiv(program,LINK_STATUS,&ok);
        if(!ok) {
            std::array<char,4096> msg{};
            gl.GetProgramInfoLog(program,static_cast<GLsizei>(msg.size()),nullptr,msg.data());
            throw std::runtime_error(std::string("GLSL link failed: ")+msg.data());
        }
        gl.GenVertexArrays(1,&vao);
        gl.BindVertexArray(vao);
        gl.GenTextures(3,textures.data());
        gl.PixelStorei(UNPACK_ALIGNMENT,1);
        constexpr int widths[3]={1024,256,256};
        constexpr int heights[3]={192,16,16};
        for(int i=0;i<3;++i) {
            gl.ActiveTexture(TEXTURE0+static_cast<GLenum>(i));
            gl.BindTexture(TEXTURE_2D,textures[i]);
            gl.TexParameteri(TEXTURE_2D,TEXTURE_MIN_FILTER,NEAREST);
            gl.TexParameteri(TEXTURE_2D,TEXTURE_MAG_FILTER,NEAREST);
            gl.TexParameteri(TEXTURE_2D,TEXTURE_WRAP_S,CLAMP_TO_EDGE);
            gl.TexParameteri(TEXTURE_2D,TEXTURE_WRAP_T,CLAMP_TO_EDGE);
            gl.TexImage2D(TEXTURE_2D,0,R8UI,widths[i],heights[i],
                          0,RED_INTEGER,UNSIGNED_BYTE,nullptr);
        }
        gl.UseProgram(program);
        setInt("uVram",0);setInt("uText",1);setInt("uAnk",2);
    }
    ~Impl() {
        if(textures[0])gl.DeleteTextures(3,textures.data());
        if(vao)gl.DeleteVertexArrays(1,&vao);
        if(program)gl.DeleteProgram(program);
    }
    void setInt(const char* key,int val) const {
        gl.Uniform1i(gl.GetUniformLocation(program,key),val);
    }
    void render(const OpenGlRenderer::Snapshot& snapshot,bool high,
                bool hasAnk,int outputWidth,int outputHeight,unsigned frameTick,bool scanlines,int topInset,double aspect) {
        gl.UseProgram(program);
        gl.BindVertexArray(vao);
        // ImGui uses the same context; restore our bindings and unpack
        // alignment even on uniform-only frames. Upload only changed rows.
        gl.PixelStorei(UNPACK_ALIGNMENT,1);
        auto update=[&](unsigned i,auto& cache,const auto& bytes) {
            gl.ActiveTexture(TEXTURE0+static_cast<GLenum>(i));
            gl.BindTexture(TEXTURE_2D,textures[i]);
            cache.update(bytes,[&](std::size_t first,std::size_t count,
                                   std::size_t width,const std::uint8_t* data) {
                gl.TexSubImage2D(TEXTURE_2D,0,0,static_cast<GLint>(first),
                                 static_cast<GLsizei>(width),static_cast<GLsizei>(count),
                                 RED_INTEGER,UNSIGNED_BYTE,data);
            });
        };
        update(0,vramCache,snapshot.vram);
        update(1,textCache,snapshot.text);
        update(2,ankCache,snapshot.ank);
        const auto palette0=gl.GetUniformLocation(program,"uPalette0");
        const auto palette1=gl.GetUniformLocation(program,"uPalette1");
        gl.Uniform4uiv(palette0,1,snapshot.palette.data());
        gl.Uniform4uiv(palette1,1,snapshot.palette.data()+4);
        setInt("uHeight",high?400:200);
        setInt("uScanlines",(!high && scanlines)?1:0);
        setInt("uGraphics",(!snapshot.hasMainBoard || (snapshot.control&0x0c))?1:0);
        setInt("uTextEnabled",hasAnk && (!snapshot.hasMainBoard || (snapshot.control&3))?1:0);
        setInt("uPage",snapshot.page);
        setInt("uGraphicsOptions",snapshot.graphicsOptions);
        setInt("uDisplayAddress",snapshot.displayAddress);
        setInt("uTextStart",snapshot.textStart);
        setInt("uColumns",snapshot.columns);
        setInt("uRows",snapshot.rows);
        setInt("uCursorOffset",snapshot.cursorOffset);
        setInt("uCursorFirst",snapshot.cursorFirst);
        setInt("uCursorLast",snapshot.cursorLast);
        setInt("uCursorRasterCount",snapshot.cursorRasterCount);
        bool cursorVisible=false;
        if(snapshot.cursorMode==0 && snapshot.cursorFirst<=snapshot.cursorLast)
            cursorVisible=true;
        else if(snapshot.cursorMode==2 && snapshot.cursorFirst<=snapshot.cursorLast)
            cursorVisible=((frameTick/16u)&1u)==0;
        else if(snapshot.cursorMode==3 && snapshot.cursorFirst<=snapshot.cursorLast)
            cursorVisible=((frameTick/32u)&1u)==0;
        setInt("uCursorVisible",cursorVisible?1:0);

        const int availableHeight=std::max(0,outputHeight-topInset);
        const auto geometry=displayGeometry(outputWidth,availableHeight,aspect);
        const int w=geometry.w,h=geometry.h;
        const int x=geometry.x,y=availableHeight-geometry.y-h;
        gl.Disable(SCISSOR_TEST);
        gl.Viewport(0,0,outputWidth,outputHeight);
        gl.ClearColor(48/255.0f,52/255.0f,56/255.0f,1);
        gl.Clear(COLOR_BUFFER_BIT);
        // Draw the same 1-pixel outline as the software renderer.
        gl.Enable(SCISSOR_TEST);
        const int left=std::max(0,x-1),bottom=std::max(0,y-1);
        const int right=std::min(outputWidth,x+w+1);
        const int top=std::min(availableHeight,y+h+1);
        gl.Scissor(left,bottom,std::max(0,right-left),std::max(0,top-bottom));
        gl.ClearColor(144/255.0f,148/255.0f,152/255.0f,1);
        gl.Clear(COLOR_BUFFER_BIT);
        gl.Disable(SCISSOR_TEST);
        gl.Viewport(x,y,w,h);
        gl.Uniform2i(gl.GetUniformLocation(program,"uOrigin"),x,y);
        gl.Uniform2i(gl.GetUniformLocation(program,"uViewportSize"),w,h);
        gl.DrawArrays(TRIANGLES,0,3);
    }
};
OpenGlRenderer::OpenGlRenderer():impl_(std::make_unique<Impl>()){}
OpenGlRenderer::~OpenGlRenderer()=default;
OpenGlRenderer::Snapshot OpenGlRenderer::capture(const Machine& machine,bool hasAnk) {
    Snapshot snapshot;
    // Take one coherent guest memory and register snapshot; do not issue
    // GPU commands while the main/sub-CPU display bus is locked.
    auto guard=machine.lockDisplay();
    const auto& display=machine.displaySubsystem();
    snapshot.vram=display.physicalVram();
    for(std::size_t i=0;i<snapshot.text.size();++i)
        snapshot.text[i]=display.textByte(i);
    if(hasAnk)
        for(unsigned ch=0;ch<256;++ch)
            for(unsigned row=0;row<16;++row)
                snapshot.ank[ch*16+row]=display.ankGlyphRow(static_cast<BYTE>(ch),row);
    for(unsigned i=0;i<8;++i)
        snapshot.palette[i]=DisplayBitmap::referenceColor(machine.mainDisplayPalette(i));
    snapshot.hasMainBoard=machine.boardCount()!=0;
    snapshot.control=machine.mainDisplayControl();
    snapshot.page=static_cast<int>(display.graphicsDisplayPage());
    if(snapshot.hasMainBoard && display.graphicsDisplayConfigured())
        snapshot.graphicsOptions=display.graphicsDisplayOptions();
    snapshot.displayAddress=display.graphicsDisplayAddress();
    snapshot.textStart=static_cast<int>(display.textStartAddress());
    snapshot.columns=unsigned(display.crtcRegister(1))*2;
    snapshot.rows=display.crtcRegister(6);
    const auto cursor=display.textCursor();
    snapshot.cursorOffset=static_cast<int>(cursor.offset);
    snapshot.cursorFirst=static_cast<int>(cursor.first);
    snapshot.cursorLast=static_cast<int>(cursor.last);
    snapshot.cursorRasterCount=int(display.crtcRegister(9)&0x1f)+1;
    snapshot.cursorMode=static_cast<int>(cursor.mode);
    return snapshot;
}
void OpenGlRenderer::render(const Snapshot& snapshot,bool high,
                            bool hasAnk,int width,int height,unsigned frameTick,bool scanlines,int topInset,double aspect) {
    impl_->render(snapshot,high,hasAnk,width,height,frameTick,scanlines,topInset,aspect);
}
