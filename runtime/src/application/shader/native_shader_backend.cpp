#include "application/shader/native_shader_backend.hpp"
#include "application/shader/native_clear_probe.hpp"
#include "application/shader/shader_screen_hook.hpp"
#include "application/shader/native_shader_guards.hpp"
#include "infrastructure/memory/engine_field_access.hpp"
#include "infrastructure/call/engine_call_access.hpp"
#include "relay/smart_pointer_shim.hpp"
#include "lua_runtime.hpp"
#if defined(ISAAC_PRESENT_TRIAL)
#include "application/shader/frame_cadence.hpp"
#include "interfaces/lua/isaac_api.hpp"
#include "game_observer.hpp"
#include "raw_engine_input.hpp"
#include "lua_runtime_state.hpp"
#include "interfaces/lua/remaining_api.hpp"
#endif
#include "runtime_constants.hpp"
#include "interfaces/lua/runtime_perf.hpp"
#include <cstdlib>
#include <cstring>
namespace isaac::runtime {
// 只在游戏线程累加，供不暂停的内存采样读取。顺序：FrameInfo/Target/Clear/Standard/Draw/Flush/Drain。
__attribute__((visibility("hidden"))) std::uint64_t g_NativeShaderPerf[7][3]{};
namespace {
struct PerfScope {
 unsigned index;std::uint64_t start;
 explicit PerfScope(unsigned i):index(i),start(RuntimePerfTick()){}
 ~PerfScope(){const auto spent=RuntimePerfTick()-start;auto* row=g_NativeShaderPerf[index];++row[0];row[1]+=spent;if(spent>row[2])row[2]=spent;}
};
using namespace shader_native;
std::uintptr_t g_VerifiedBase{};
struct NativeProgram {void* shader;};
struct NativeBlend {std::uint64_t fields[2];};
// KAGE Color的复制构造为非平凡：CreateProceduralImage的颜色实参通过指针寄存器传递，不能按HFA传s0..s3。
struct NativeColor {
 float fields[4];
 NativeColor() noexcept:fields{0,0,0,0}{}
 NativeColor(const NativeColor& other) noexcept {std::memcpy(fields,other.fields,sizeof(fields));}
};
static_assert(sizeof(NativeBlend)==16&&sizeof(NativeColor)==16);
bool Read(std::uintptr_t address,void* out,std::size_t bytes) {
 if(!engine_memory::EngineMemoryReadable(address,bytes))return false;
 std::memcpy(out,engine_memory::AsObject(address),bytes);return true;
}
template<class T> bool At(std::uintptr_t address,T* out){return Read(address,out,sizeof(T));}
bool Verified() {
 const auto base=LuaRuntime::EngineModuleBase();if(!base)return false;if(base==g_VerifiedBase)return true;
 for(const auto* entry : {&kCtor,&kDtor,&kInitialize,&kTarget,&kGetTarget,&kClear,&kBeginScene,&kCreateImage,&kReleaseImage,
     &kRender,&kBlend,&kWidth,&kHeight,&kPaddedWidth,&kPaddedHeight,&kFlush,&kSync,
     &kBufferVerify,&kBufferSwap,&kFlushPending,&kPresentWithoutSwap,&kClearDepthStencil,&kSetRenderTargets,&kViewportScissor}) {
  if(base>UINTPTR_MAX-entry->offset||!engine_call::VerifyEntryBytes(base+entry->offset,entry->bytes.data(),entry->bytes.size(),engine_memory::EngineMemoryReadable))return false;
 }
 g_VerifiedBase=base;return true;
}
template<class Fn>Fn Method(const Entry& entry){return engine_call::AsFunction<Fn>(g_VerifiedBase+entry.offset);}
void* Graphics(){std::uintptr_t pointer{};return At(g_VerifiedBase+0xAAC6E8,&pointer)?engine_memory::AsObject(pointer):nullptr;}
void* Images(){std::uintptr_t pointer{};return At(g_VerifiedBase+0xAAC758,&pointer)?engine_memory::AsObject(pointer):nullptr;}
void Drain() {
 PerfScope perf(6);
 if(!Verified()){return;}
 auto* graphics=Graphics();if(!graphics){return;}
 // 4F2D28..3C（Shutdown）及4F3B94..A0（end_scene）使用同一内嵌Queue，装载/释放时才等待，帧上不加Sync。
 auto* queue=engine_memory::AsObject(engine_memory::AddressOf(graphics)+0x3A38);
 Method<void(*)(void*)>(kFlush)(queue);Method<void(*)(void*)>(kSync)(queue);
}
bool Compile(const ShaderProgramView& view,void** out) {
 if(!out||!Verified()||!InstallShaderScreenHook(g_VerifiedBase)){return false;}
 *out=nullptr;
 auto* block=static_cast<unsigned char*>(std::malloc(sizeof(NativeProgram)+0x260+15));if(!block)return false;
 auto* program=reinterpret_cast<NativeProgram*>(block);
 program->shader=engine_memory::AsObject((engine_memory::AddressOf(block+sizeof(NativeProgram))+15)&~std::uintptr_t(15));
 Method<void(*)(void*)>(kCtor)(program->shader);
 struct InitData {const char* vertex;const char* fragment;};const InitData data{view.vertex,view.fragment};
 const bool success=Method<bool(*)(void*,const ShaderAttribute*,const InitData*)>(kInitialize)(program->shader,view.attributes,&data);
 if(!success){Method<void(*)(void*)>(kDtor)(program->shader);std::free(block);return false;}
 *out=program;return true;
}
void Destroy(void* raw){if(!raw)return;auto* program=static_cast<NativeProgram*>(raw);if(Verified())Method<void(*)(void*)>(kDtor)(program->shader);std::free(raw);}
bool GlobalUnsigned(std::uintptr_t slot,std::uint32_t* value){std::uintptr_t p{};return At(g_VerifiedBase+slot,&p)&&p&&At(p,value);}
bool GlobalFloat(std::uintptr_t slot,float* value){std::uintptr_t p{};return At(g_VerifiedBase+slot,&p)&&p&&At(p,value);}
bool FrameInfo(ShaderFrameInfo* out) {
 PerfScope perf(0);
 if(!out||!Verified()){return false;}
 static_cast<void>(InstallNativeClearProbe(g_VerifiedBase));
 auto* graphics=Graphics();if(!graphics){return false;}
 out->previous={};Method<void(*)(void*,void**,bool*)>(kGetTarget)(graphics,&out->previous.image,&out->previousFlag);
 if(out->previous.image){
  std::uintptr_t table{},width{},height{};if(!At(engine_memory::AddressOf(out->previous.image),&table)||!At(table+0x50,&width)||!At(table+0x58,&height))return false;
  out->width=engine_call::AsFunction<unsigned(*)(void*)>(width)(out->previous.image);
  out->height=engine_call::AsFunction<unsigned(*)(void*)>(height)(out->previous.image);
 }else if(!GlobalUnsigned(0xAAC7D0,&out->width)||!GlobalUnsigned(0xAAC7D8,&out->height))return false;
 // 与Shader::bind的正交投影读取同源，每帧一次，所有pass共用快照。
 return out->width&&out->height&&GlobalFloat(kIsaacPointScaleSlotOffset,&out->scale)&&out->scale>0&&
  GlobalFloat(0xAAC7C0,&out->projectionWidth)&&out->projectionWidth>0&&
  GlobalFloat(0xAAC7C8,&out->projectionHeight)&&out->projectionHeight>0;
}
bool Create(unsigned width,unsigned height,const char* name,ShaderTarget* out) {
 if(!out||!Verified()||!Images())return false;
 using CreateFn=relay::SmartPointerShim(*)(void*,unsigned,unsigned,const char*,unsigned,unsigned,NativeColor);
 // 与Game::CreateSurfaces@34C0BC..C4一致：flags0、RGBA格式2、透明色，非平凡返回使用x8 sret。
 const auto image=Method<CreateFn>(kCreateImage)(Images(),width,height,name,0,2,NativeColor{});
 *out={image.pointer,image.control};return out->image&&out->control;
}
void Release(ShaderTarget* target) {
 if(!target)return;
 if(target->control&&Verified())Method<bool(*)(void*)>(kReleaseImage)(target->control);
 *target={};
}
void Target(const ShaderTarget& target,bool flag){PerfScope perf(1);Method<void(*)(void*,void*,bool)>(kTarget)(Graphics(),target.image,flag);}
void Clear(){
 PerfScope perf(2);auto* graphics=Graphics();void* target{};
 // graphics是原Clear同一对象；只读当前目标，不改变参数或渲染顺序。
 if(graphics)std::memcpy(&target,static_cast<unsigned char*>(graphics)+0x20,sizeof(target));
 NativeClearProbeScope detail(target!=nullptr);Method<void(*)(void*)>(kClear)(graphics);
}
bool Standard(const ShaderTarget& source,const ShaderFrameInfo& frame,float* data,std::size_t stride) {
 PerfScope perf(3);
 if(!source.image||!data||stride<14||!(frame.scale>0)||
    !(frame.projectionWidth>0)||!(frame.projectionHeight>0))return false;
 const unsigned w=Method<unsigned(*)(void*)>(kWidth)(source.image),h=Method<unsigned(*)(void*)>(kHeight)(source.image);
 const unsigned pw=Method<unsigned(*)(void*)>(kPaddedWidth)(source.image),ph=Method<unsigned(*)(void*)>(kPaddedHeight)(source.image);
 if(!w||!h||!pw||!ph)return false;
 // PC871FF0..8720BD填入四种尺寸和POINTSCALE，XML参数从float14起；UV按图像实际/填充尺寸。
 const float u=static_cast<float>(w)/pw,v=static_cast<float>(h)/ph;
 // 目标以逻辑点投影；像素尺寸仍留在RenderData。原生反向深度清零后用GREATER，z=0会整屏被拒绝。
 const float width=frame.projectionWidth,height=frame.projectionHeight;
 const float xs[4]={0,width,width,0};
 const float ys[4]={0,0,height,height};
 const float us[4]={0,u,u,0},vs[4]={0,0,v,v};
 for(unsigned i=0;i<4;++i){auto* vertex=data+i*stride;vertex[0]=xs[i];vertex[1]=ys[i];vertex[2]=-1;
  for(unsigned j=3;j<7;++j){vertex[j]=1;}
  vertex[7]=us[i];vertex[8]=vs[i];
  vertex[9]=static_cast<float>(w);vertex[10]=static_cast<float>(h);vertex[11]=static_cast<float>(pw);vertex[12]=static_cast<float>(ph);vertex[13]=frame.scale;}
 return true;
}
void Draw(const ShaderTarget& source,void* raw,const float* vertices,unsigned count,unsigned stride) {
 PerfScope perf(4);
 // Clear已在原生begin_scene中同步前一次目标。两个私有图像的上传缓冲复用容量，不累计帧offset。
 const auto image=engine_memory::AddressOf(source.image);
 for(const auto offset : {0x438u,0x4A8u})Method<void(*)(void*)>(kBufferSwap)(engine_memory::AsObject(image+offset));
 Method<void(*)(void*,std::size_t)>(kBufferVerify)(engine_memory::AsObject(image+0x438),std::size_t(count)*stride);
 Method<void(*)(void*,std::size_t)>(kBufferVerify)(engine_memory::AsObject(image+0x4A8),6*sizeof(unsigned short));
 NativeBlend blend{};Method<void(*)(NativeBlend*,int)>(kBlend)(&blend,0); // 原生Opaque=ONE/ZERO，完整16B经x1/x2传递。
 // 原生开启背面剔除；屏幕坐标下的正面面积为负，必须与ImageBase原生四边形同向。
 const unsigned short indices[]={0,2,1,2,0,3};auto* program=static_cast<NativeProgram*>(raw);
 using DrawFn=void(*)(void*,NativeBlend,void*,const void*,int,unsigned,const unsigned short*,int);
 Method<DrawFn>(kRender)(source.image,blend,program->shader,vertices,static_cast<int>(count),stride,indices,6);
}
void FlushPending(){PerfScope perf(5);Method<void(*)(void*)>(kFlushPending)(Graphics());}
void PrepareCallbackDraw(){
 const auto graphics=engine_memory::AddressOf(Graphics());std::uintptr_t image{},command{};
 if(!graphics||!At(graphics+0x20,&image)||!image)return;
 FlushPending();
 std::uintptr_t recordedTarget{};
 if(!At(graphics+0x3A30,&command)||!command||!At(command+0xF0,&recordedTarget))return;
 if(recordedTarget!=image+0x530){
  // End clears the recording target and advances the command-buffer slot.
  // Begin without a color clear binds the source and initializes its depth.
  Method<void(*)(void*,bool)>(kBeginScene)(engine_memory::AsObject(graphics),false);
  return;
 }
 auto* cmd=engine_memory::AsObject(command);
 const auto* depthView=engine_memory::AsObject(graphics+0x37F8);
 const void* colorView=engine_memory::AsObject(image+0x530);
 // begin_scene@4F39AC/4F3A10: depth=0, stencil=0, mode=1, range=null.
 // main NSO@854AC..854D4 confirms mode 1 enables depth and uses stencil mask 0.
 using ClearDepthFn=void(*)(void*,const void*,float,int,unsigned,const void*);
 Method<ClearDepthFn>(kClearDepthStencil)(cmd,depthView,0.f,0,1,nullptr);
 // The SDK clear temporarily binds only depth and expands scissor. Restore
 // the source color target and its viewport, as begin_scene@4F3A2C/4F3978 do.
 using TargetsFn=void(*)(void*,int,const void* const*,const void*);
 Method<TargetsFn>(kSetRenderTargets)(cmd,1,&colorView,depthView);
 Method<void(*)(void*,const void*)>(kViewportScissor)(cmd,engine_memory::AsObject(image+0x578));
}
bool HasExpandedControlMemory() {
 const auto module = LuaRuntime::EngineModuleBase();
 std::uint32_t allocate{}, begin{};
 return module && At(module+0x4F4038,&allocate) && At(module+0x4F4134,&begin) &&
        allocate==0x52880001 && begin==0x52880002;
}
constexpr ShaderBackend kBackend{Compile,Destroy,FrameInfo,Create,Release,Target,Clear,Standard,Draw,Drain,
                                 FlushPending,PrepareCallbackDraw,HasExpandedControlMemory};
}
#if defined(ISAAC_PRESENT_TRIAL)
// Observe the engine's existing movement/shooting samples. Querying actions
// through Lua here would reenter the mod input hooks.
bool GenerationDirections(unsigned& mask) noexcept {
 if(!Verified())return false;
 std::uintptr_t manager{},begin{},end{};
 if(!At(g_VerifiedBase+kKageInputManagerSlotOffset,&manager)||!manager ||
    !At(manager+kKageInputDeviceVectorBeginOffset,&begin) ||
    !At(manager+kKageInputDeviceVectorEndOffset,&end) || !begin || end<=begin)return false;
 const auto address=LuaRuntime::InputIsActionPressedThunk();
 if(!address)return false;
 const auto pressed=engine_call::AsFunction<bool(*)(void*,unsigned,unsigned,void*)>(address);
 const LuaRuntime::RawEngineInputQueryScope raw;
 mask=0;
 bool found=false;
 const auto count=(end-begin)/sizeof(std::uintptr_t);
 for(unsigned i=0;i<count && i<8;++i) {
  std::uintptr_t device{};
  unsigned actions{},id{};
  if(!At(begin+i*sizeof(device),&device)||!device ||
     !At(device+kKageInputDeviceIdOffset,&id)||!id ||
     !At(device+kKageInputDeviceActionCountOffset,&actions)||actions<8)continue;
  for(unsigned j=0;j<8;++j)if(pressed(nullptr,j,id,nullptr))mask|=1u<<j;
  found=true;
 }
 return found;
}
PredictionFocus GenerationFocus(const ShaderFrameInfo& frame) noexcept {
 const auto players=ResolveEnginePlayerArray();
 if(!players.readable || players.count!=1)return {};
 const auto player=ResolveEnginePlayerAt(0);
 float world[2]{},screen[2]{};
 if(!player || !Read(player+kEntityPositionOffset,world,sizeof(world)) ||
    !TransformWorldPosition(world,screen,WorldTransformTarget::kScreen))return {};
 return PredictionFocus::FromScreen(screen[0],screen[1],frame.projectionWidth,frame.projectionHeight);
}
bool GenerationInCombat(unsigned& live) noexcept {
 void* room{};
 if(ReadCurrentGameRoom(LuaRuntime::GameOwnerSlot(),&room)!=GameRoomObservation::Success || !room)return false;
 const auto address=engine_memory::AddressOf(room);
 unsigned count{};
 if(At(address+kRoomEntityListOffset+kEntityListLiveCountOffset,&count) && count<=kEntityListLiveCapacity)live=count;
 return ReadRoomAliveCount(address,kRoomAliveEnemiesCountOffset)>0;
}
// Preserve the color attachment while initializing depth for the new half.
void BeginGenerationLoad() noexcept {
 Method<void(*)(void*,bool)>(kBeginScene)(Graphics(),false);
}
bool NativeGenerationPresent(bool submit) noexcept {
 if(!Verified()||!LuaRuntime::IsOnGameThread())return false;
 const auto address=g_VerifiedBase+kManagerPresentTargetOffset;
 auto* graphics=Graphics();
 if(!graphics||!engine_call::VerifyEntryBytes(address,kManagerPresentTargetExpectedBytes.data(),
       kManagerPresentTargetExpectedBytes.size(),engine_memory::EngineMemoryReadable))return false;
 if(submit)engine_call::AsFunction<void(*)(void*)>(address)(graphics);
 return true;
}
#endif
const ShaderBackend& NativeShaderBackend() noexcept{return kBackend;}
void* NativeShaderObject(void* compiled) noexcept {
 return compiled ? static_cast<NativeProgram*>(compiled)->shader : nullptr;
}
bool BeginImageSurface(void* image,ImageSurfaceState& state) noexcept {
 if (!image || !Verified() || !Graphics()) return false;
 auto* graphics=static_cast<unsigned char*>(Graphics());
 Method<void(*)(void*,void**,bool*)>(kGetTarget)(graphics,&state.previous.image,&state.flag);
 if (state.previous.image==image) return false;
 std::memcpy(state.blend,graphics+8,sizeof(state.blend));
 std::memcpy(&state.shader,graphics+0x18,sizeof(state.shader));
 // ManagerBase::Present only queues batches. The NVN manager must also
 // finish the command buffer before another surface can read the texture.
 Method<void(*)(void*)>(kPresentWithoutSwap)(graphics);
 Target({image,nullptr},false);
 return true;
}
void EndImageSurface(const ImageSurfaceState& state) noexcept {
 auto* graphics=static_cast<unsigned char*>(Graphics());
 Method<void(*)(void*)>(kPresentWithoutSwap)(graphics);
 Target(state.previous,state.flag);
 std::memcpy(graphics+8,state.blend,sizeof(state.blend));
 std::memcpy(graphics+0x18,&state.shader,sizeof(state.shader));
}
bool DrawImageQuad(const ShaderTarget& image,bool procedural,const void* src,const void* dst,
                   const void* tint,const void* mod) noexcept {
 if (!image.image || !Verified() || !Graphics()) return false;
 static constexpr Entry render{0x4d0cc8,{0x08,0x00,0x40,0xf9,0xe4,0x03,0x03,0xaa,0xe5,0x03,0x03,0xaa,0x07,0x25,0x40,0xf9}};
 static constexpr Entry fill{0x378f4,{0xff,0x43,0x01,0xd1,0xe8,0x0b,0x00,0xfd,0xf7,0x17,0x00,0xf9,0xfd,0xfb,0x01,0xa9}};
 static constexpr Entry load{0x36cd0,{0xe8,0x4f,0x00,0xd0,0x08,0x01,0x0e,0x91,0x01,0x59,0x60,0xf8,0xa0,0x53,0x00,0xd0}};
 static std::uintptr_t checked{};
 if (checked!=g_VerifiedBase) {
  for (const auto* entry:{&render,&fill,&load})
   if (!engine_call::VerifyEntryBytes(g_VerifiedBase+entry->offset,entry->bytes.data(),
       entry->bytes.size(),engine_memory::EngineMemoryReadable)) return false;
  checked=g_VerifiedBase;
 }
 auto* graphics=static_cast<unsigned char*>(Graphics());
 void* previous{};void* target{};
 std::memcpy(&target,graphics+0x20,sizeof(target));
 if (image.image==target) return false;
 std::memcpy(&previous,graphics+0x18,sizeof(previous));
 Method<void(*)(unsigned)>(load)(1);
 // Procedural surfaces default to the 9-float texture batch. Filling that
 // batch as ColorOffset (22 floats) would overwrite adjacent vertices.
 if (procedural) {
  void* shader{};
  std::memcpy(&shader,graphics+0x18,sizeof(shader));
  const auto width=Method<unsigned(*)(void*)>(kPaddedWidth)(image.image);
  const auto height=Method<unsigned(*)(void*)>(kPaddedHeight)(image.image);
  if (!width || !height || !shader) {
   std::memcpy(graphics+0x18,&previous,sizeof(previous));return false;
  }
  float uv[8],xy[8],rgba[4],vertices[4][22]{};
  unsigned space{};
  std::memcpy(uv,src,sizeof(uv));
  std::memcpy(&space,static_cast<const unsigned char*>(src)+sizeof(uv),sizeof(space));
  std::memcpy(xy,dst,sizeof(xy));
  std::memcpy(rgba,tint,sizeof(rgba));
  for (unsigned i=0;i<4;++i) {
   auto* v=vertices[i];
   v[0]=xy[2*i];v[1]=xy[2*i+1];v[2]=-1.f;
   for (unsigned j=0;j<3;++j) v[3+j]=rgba[j]*rgba[3];
   v[6]=rgba[3];
   v[7]=space ? uv[2*i] : uv[2*i]/width;
   v[8]=space ? uv[2*i+1] : uv[2*i+1]/height;
  }
  Method<void(*)(const void*,void*,const ShaderTarget*)>(fill)(mod,vertices,&image);
  PrepareCallbackDraw();
  const auto address=engine_memory::AddressOf(image.image);
  for (const auto offset:{0x438u,0x4a8u})
   Method<void(*)(void*)>(kBufferSwap)(engine_memory::AsObject(address+offset));
  Method<void(*)(void*,std::size_t)>(kBufferVerify)(engine_memory::AsObject(address+0x438),sizeof(vertices));
  const unsigned short indices[]={0,2,1,1,2,3};
  Method<void(*)(void*,std::size_t)>(kBufferVerify)(engine_memory::AsObject(address+0x4a8),sizeof(indices));
  NativeBlend blend{};
  Method<void(*)(NativeBlend*,int)>(kBlend)(&blend,1);
  using DrawFn=void(*)(void*,NativeBlend,void*,const void*,int,unsigned,const unsigned short*,int);
  Method<DrawFn>(kRender)(image.image,blend,shader,vertices,4,sizeof(vertices[0]),indices,6);
  std::memcpy(graphics+0x18,&previous,sizeof(previous));
  return true;
 }
 using Render=void*(*)(void*,const void*,const void*,const void*);
 auto* vertices=Method<Render>(render)(image.image,src,dst,tint);
 // Same borrowed image/control pair as AnimationLayer::RenderFrame, held by Lua.
 if (vertices) Method<void(*)(const void*,void*,const ShaderTarget*)>(fill)(mod,vertices,&image);
 std::memcpy(graphics+0x18,&previous,sizeof(previous));
 return true;
}
}
