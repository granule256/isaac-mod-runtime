#include "application/shader/shader_pipeline.hpp"
#include "application/shader/shader_identity.hpp"
#include "application/shader/sprite_shader.hpp"
#if defined(ISAAC_PRESENT_TRIAL)
#include "application/shader/display_settings.hpp"
#include "application/shader/native_shader_backend.hpp"
#include "application/shader/frame_cadence.hpp"
#include "native_room_events.hpp"
#include "application/callback/callback_dispatcher.hpp"
#endif
#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <limits>
#include <new>
namespace isaac::runtime {
namespace {
struct Program {
 Program* next;ShaderProgramView view;void *native,*tileNative;ShaderBackend backend;
 char *owner,*name,*vertex,*fragment,*tileVertex,*tileFragment;ShaderAttribute* attributes;ShaderParameter* parameters;float* vertices;
 std::size_t bytes;
 shader_identity::Kind identity;
};
struct State {
 Program* programs;Program* copyProgram;std::size_t count,bytes;ShaderValueProvider values;
 ShaderTarget targets[2];ShaderFrameInfo frame;const ShaderBackend* frameBackend;
 ShaderBackend targetBackend;std::uint32_t targetWidth,targetHeight;bool active,finishing,unloadPending;
 std::uint64_t frames,passes,valueFailures;ShaderPipelineError error;
};
bool SleeperInterface(const Program& p,std::size_t count) {
 constexpr const char* names[]={"ActiveIn","TargetPositionOne","TargetPositionTwo","FadePositions","WarpCheck","RandomIn","ColorPulseIn"};
 constexpr unsigned components[]={1,4,4,4,2,1,1};
 if(count!=7)return false;
 unsigned seen=0;
 for(std::size_t i=0;i<count;++i){
  unsigned j=0;while(j<7&&std::strcmp(p.parameters[i].name,names[j]))++j;
  if(j==7||p.parameters[i].components!=components[j]||(seen&(1U<<j)))return false;
  seen|=1U<<j;
 }
 return seen==127;
}
template <std::size_t Count>
bool MatchesParameters(const Program& program, std::size_t count,
                       const char* const (&names)[Count], std::size_t scalarCount) {
 if (count != Count) return false;
 for (std::size_t index = 0; index < Count; ++index) {
  const auto& parameter = program.parameters[index];
  const auto components = index < scalarCount ? 1u : 3u;
  if (parameter.components != components || std::strcmp(parameter.name, names[index]))
   return false;
 }
 return true;
}
bool ReverieInterface(const Program& program, std::size_t count) {
 using shader_identity::Kind;
 switch (program.identity) {
  case Kind::ReverieGeneral: {
   constexpr const char* names[] = {"BlackAlpha","WhiteAlpha","PipeOffset","PipeAlpha"};
   return MatchesParameters(program, count, names, 4);
  }
  case Kind::ReverieTimeWarp: {
   constexpr const char* names[] = {"Value","WhiteAlpha"};
   return MatchesParameters(program, count, names, 2);
  }
  case Kind::ReverieBloodboon: {
   constexpr const char* names[] = {"RedAlpha","RedAlpha2","Pos1","Pos2","Pos3","Pos4",
                                    "Pos5","Pos6","Pos7","Pos8"};
   return MatchesParameters(program, count, names, 2);
  }
  default: return true;
 }
}
State g_State{};
bool Space(char c){return c==' '||c=='\t'||c=='\r'||c=='\n';}
std::string_view Trim(std::string_view v){while(!v.empty()&&Space(v.front()))v.remove_prefix(1);while(!v.empty()&&Space(v.back()))v.remove_suffix(1);return v;}
struct Tag {std::string_view name,attributes;bool end,empty;};
struct Xml {
 std::string_view source;std::size_t position;
 bool Next(Tag* out) {
  while(position<source.size()) {
   const auto open=source.find('<',position);if(open==source.npos)return false;position=open;
   if(source.substr(open,4)=="<!--"){const auto close=source.find("-->",open+4);if(close==source.npos)return false;position=close+3;continue;}
   if(source.substr(open,2)=="<?"){const auto close=source.find("?>",open+2);if(close==source.npos)return false;position=close+2;continue;}
   std::size_t end=open+1;char quote=0;
   for(;end<source.size();++end){const char c=source[end];if(quote){if(c==quote)quote=0;}else if(c=='\''||c=='"')quote=c;else if(c=='>')break;}
   if(end==source.size())return false;
   auto text=Trim(source.substr(open+1,end-open-1));position=end+1;out->end=!text.empty()&&text.front()=='/';
   if(out->end){text.remove_prefix(1);}
   out->empty=!text.empty()&&text.back()=='/';if(out->empty)text.remove_suffix(1);
   std::size_t n=0;while(n<text.size()&&!Space(text[n]))++n;out->name=text.substr(0,n);out->attributes=text.substr(n);return !out->name.empty();
  }
  return false;
 }
 bool Text(std::string_view name,std::string_view* out,bool* entities) {
  *entities=true;
  const auto begin=position;auto content=Trim(source.substr(begin));
  if(content.substr(0,9)=="<![CDATA["){
   const auto cdata=source.find("<![CDATA[",begin);const auto close=source.find("]]>",cdata+9);if(close==source.npos)return false;
   *entities=false;*out=source.substr(cdata+9,close-cdata-9);position=close+3;Tag end{};return Next(&end)&&end.end&&end.name==name;
  }
  const auto close=source.find("</",begin);if(close==source.npos)return false;*out=Trim(source.substr(begin,close-begin));position=close;Tag end{};return Next(&end)&&end.end&&end.name==name;
 }
};
std::string_view Attribute(std::string_view text,std::string_view wanted) {
 while(!text.empty()) {
  text=Trim(text);std::size_t n=0;while(n<text.size()&&!Space(text[n])&&text[n]!='=')++n;
  const auto name=text.substr(0,n);text.remove_prefix(n);text=Trim(text);if(text.empty()||text.front()!='=')return {};
  text.remove_prefix(1);text=Trim(text);if(text.empty()||(text.front()!='\''&&text.front()!='"'))return {};
  const auto quote=text.front();text.remove_prefix(1);const auto end=text.find(quote);if(end==text.npos)return {};
  const auto value=text.substr(0,end);text.remove_prefix(end+1);if(name==wanted)return value;
 }
 return {};
}
char* Copy(std::string_view v) {
 if(v.size()==std::numeric_limits<std::size_t>::max())return nullptr;
 auto* out=static_cast<char*>(std::malloc(v.size()+1));if(out){std::memcpy(out,v.data(),v.size());out[v.size()]=0;}return out;
}
char* DecodeXml(std::string_view value) {
 auto* output=static_cast<char*>(std::malloc(value.size()+1));if(!output){return nullptr;}
 std::size_t n=0;
 for(std::size_t i=0;i<value.size();++i){
  if(value[i]!='&'){output[n++]=value[i];continue;}
  const auto end=value.find(';',i+1);if(end==value.npos){std::free(output);return nullptr;}
  const auto token=value.substr(i+1,end-i-1);std::uint32_t cp{};
  if(token=="amp")cp='&';else if(token=="lt")cp='<';else if(token=="gt")cp='>';
  else if(token=="quot")cp='"';else if(token=="apos")cp='\'';
  else if(!token.empty()&&token.front()=='#'){
   std::size_t digit=1;unsigned radix=10;if(digit<token.size()&&(token[digit]=='x'||token[digit]=='X')){++digit;radix=16;}
   if(digit==token.size()){std::free(output);return nullptr;}
   for(;digit<token.size();++digit){const char c=token[digit];const unsigned v=c>='0'&&c<='9'?unsigned(c-'0'):c>='a'&&c<='f'?unsigned(c-'a'+10):c>='A'&&c<='F'?unsigned(c-'A'+10):radix;
    if(v>=radix||cp>(0x10ffff-v)/radix){std::free(output);return nullptr;}cp=cp*radix+v;
   }
  }else{std::free(output);return nullptr;}
  if(!cp||cp>0x10ffff||(cp>=0xd800&&cp<=0xdfff)){std::free(output);return nullptr;}
  if(cp<0x80)output[n++]=static_cast<char>(cp);
  else if(cp<0x800){output[n++]=static_cast<char>(0xc0|(cp>>6));output[n++]=static_cast<char>(0x80|(cp&63));}
  else if(cp<0x10000){output[n++]=static_cast<char>(0xe0|(cp>>12));output[n++]=static_cast<char>(0x80|((cp>>6)&63));output[n++]=static_cast<char>(0x80|(cp&63));}
  else{output[n++]=static_cast<char>(0xf0|(cp>>18));output[n++]=static_cast<char>(0x80|((cp>>12)&63));output[n++]=static_cast<char>(0x80|((cp>>6)&63));output[n++]=static_cast<char>(0x80|(cp&63));}
  i=end;
 }
 output[n]=0;return output;
}
bool WordChar(char c){return(c>='a'&&c<='z')||(c>='A'&&c<='Z')||(c>='0'&&c<='9')||c=='_';}
bool HasCodeWord(std::string_view source,std::string_view wanted) {
 for(std::size_t i=0;i<source.size();) {
  if(source.substr(i,2)=="//") {const auto end=source.find('\n',i+2);i=end==source.npos?source.size():end+1;continue;}
  if(source.substr(i,2)=="/*") {const auto end=source.find("*/",i+2);i=end==source.npos?source.size():end+2;continue;}
  if(WordChar(source[i])) {
   auto end=i+1;while(end<source.size()&&WordChar(source[end]))++end;
   if(source.substr(i,end-i)==wanted)return true;
   i=end;
  }else ++i;
 }
 return false;
}
// Require the whole first argument to be a vec3 constructor, not a swizzle
// or an expression whose type would need GLSL overload resolution.
bool Vec3Incident(std::string_view rest) {
 using shader_identity::Token;
 if(Token(rest)!="("||Token(rest)!="vec3"||Token(rest)!="(")return false;
 for(std::size_t depth=1;depth;){
  const auto token=Token(rest);
  if(token.empty())return false;
  if(token=="(")++depth;
  if(token==")")--depth;
 }
 return Token(rest)==",";
}
constexpr std::string_view kRefract3=R"(
vec3 RPlusRefract3(vec3 i, vec3 n, float eta) {
 float d = dot(n, i);
 float k = 1.0 - eta * eta * (1.0 - d * d);
 return k < 0.0 ? vec3(0.0) : eta * i - (eta * d + sqrt(k)) * n;
}
)";
// 只改变表示方式：PC attribute/varying改为NVN GLSL430；Transform保留原值和名字，放入原生ProjectionMatrix块。
char* Translate(std::string_view source,bool vertex) {
 if(source.size()>(SIZE_MAX-512)/3)return nullptr;
 auto* out=static_cast<char*>(std::malloc(source.size()*3+512));if(!out)return nullptr;
 std::size_t used=0;auto emit=[&](std::string_view v){std::memcpy(out+used,v.data(),v.size());used+=v.size();};
 emit("#version 430\n");
 const auto headerSize=used;
 const bool lowerRefract=!vertex&&source.find("refract")!=source.npos&&
     source.find("RPlusRefract3")==source.npos&&source.find("#extension")==source.npos&&
     source.find("#define")==source.npos;
 bool emittedRefract=false;
 // 原生以分离阶段编译；GLSL150以上须在使用gl_Position前重声明内置输出块。
 if(vertex&&!HasCodeWord(source,"gl_PerVertex"))emit("out gl_PerVertex { vec4 gl_Position; };\n");
 if(!vertex&&source.find("gl_FragColor")!=source.npos)emit("out vec4 RPlusFragmentColor;\n");
 for(std::size_t i=0;i<source.size();) {
  if(source.substr(i,2)=="//"){
   const auto newline=source.find('\n',i);const auto end=newline==source.npos?source.size():newline;emit(source.substr(i,end-i));i=end;continue;
  }
  if(source.substr(i,2)=="/*"){
   const auto close=source.find("*/",i+2);const auto end=close==source.npos?source.size():close+2;emit(source.substr(i,end-i));i=end;continue;
  }
  if(source.substr(i,8)=="#version"){const auto end=source.find('\n',i);i=end==source.npos?source.size():end+1;continue;}
  if(WordChar(source[i])) {
   auto end=i+1;while(end<source.size()&&WordChar(source[end]))++end;const auto word=source.substr(i,end-i);
   if(vertex&&word=="uniform") {
    std::size_t a=end;while(a<source.size()&&Space(source[a]))++a;
    if(source.substr(a,4)=="mat4"&&(a+4==source.size()||!WordChar(source[a+4]))) {
     a+=4;while(a<source.size()&&Space(source[a]))++a;
     if(source.substr(a,9)=="Transform"&&(a+9==source.size()||!WordChar(source[a+9]))) {
      a+=9;while(a<source.size()&&Space(source[a]))++a;
      if(a<source.size()&&source[a]==';'){emit("layout(std140) uniform ProjectionMatrix { mat4 Transform; };");i=a+1;continue;}
     }
    }
   }
   if(lowerRefract&&word=="refract"&&Vec3Incident(source.substr(end))){
    if(!emittedRefract){
     static_assert(kRefract3.size()<256);
     std::memmove(out+headerSize+kRefract3.size(),out+headerSize,used-headerSize);
     std::memcpy(out+headerSize,kRefract3.data(),kRefract3.size());
     used+=kRefract3.size();emittedRefract=true;
    }
    emit("RPlusRefract3");
   }
   else if(word=="attribute")emit("in");else if(word=="varying")emit(vertex?"out":"in");
   else if(word=="texture2D")emit("texture");else if(word=="gl_FragColor")emit("RPlusFragmentColor");else emit(word);
   i=end;
  }else {out[used++]=source[i++];}
 }
 out[used]=0;return out;
}
unsigned Components(std::string_view type) {
 if(type=="float"){return 1;}
 if(type=="vec2"){return 2;}
 if(type=="vec3"){return 3;}
 if(type=="vec4"){return 4;}
 return 0;
}
void Free(Program* p,bool native) {
 if(!p){return;}
 if(native&&p->native)p->backend.destroy(p->native);
 if(native&&p->tileNative)p->backend.destroy(p->tileNative);
 std::free(p->tileVertex);std::free(p->tileFragment);
 for(std::size_t i=0;i<p->view.parameterCount;++i)std::free(const_cast<char*>(p->parameters[i].name));
 std::free(p->owner);std::free(p->name);std::free(p->vertex);std::free(p->fragment);
 std::free(p->attributes);std::free(p->parameters);std::free(p->vertices);std::free(p);
}
void FreeList(Program* list,bool native){while(list){auto* next=list->next;Free(list,native);list=next;}}
bool Parameters(std::string_view text,std::size_t* count,std::size_t* floats,Program* program=nullptr) {
 Xml parser{text,0};Tag tag{};std::size_t n=0,f=14;
 while(parser.Next(&tag)) {
  if(tag.name!="param"||tag.end||!tag.empty)return false;
  const auto name=Attribute(tag.attributes,"name");const auto width=Components(Attribute(tag.attributes,"type"));
  if(name.empty()||!width)return false;
  if(program) {
   auto* key=DecodeXml(name);if(!key)return false;program->parameters[n]={key,width,static_cast<std::uint32_t>(f)};
   program->attributes[n+5]={key,width,0};program->view.parameterCount=n+1;
  }
  if(f>UINT32_MAX-width){return false;}
  f+=width;++n;
 }
 *count=n;*floats=f;return true;
}
// The fingerprint guarantees that each discarded input only occurs in a
// declaration or a standalone varying assignment in the corresponding pass.
void TrimTriangleInputs(char* text,bool keepEmitter=false){
 std::string_view rest=text;
 const char* start=nullptr;bool remove=false;
 while(!rest.empty()){
  const auto word=shader_identity::Token(rest);
  if(!start)start=word.data();
  if((word.starts_with("TriangleTile")&&(!keepEmitter||!word.starts_with("TriangleTile0")))||
     (!keepEmitter&&word.starts_with("TileMetrics")))remove=true;
  if(word==";"||word=="{"||word=="}"){
   if(word==";"&&remove)std::memset(text+(start-text),' ',rest.data()-start);
   start=nullptr;remove=false;
  }
 }
}
// Inverting twice cancels. Split the two independent coverage sums rather than
// compiling both large loops together. Only the first pass applies tint and
// global inversion; both use the same parameters from a single Lua callback.
bool SplitTriangle(Program& p) {
 using shader_identity::Token;
 using Text=std::string_view;
 Text vs=p.vertex,fs=p.fragment;
 auto find=[](Text source,Text pattern){
  while(!source.empty()){
   const auto token=Token(source);
   auto rest=source,expected=pattern;
   if(token!=Token(expected))continue;
   bool match=true;
   while(!expected.empty())if(Token(rest)!=Token(expected)){match=false;break;}
   if(match)return token.data();
  }
  return static_cast<const char*>(nullptr);
 };
 const auto main=find(vs,"void main"),hash=find(fs,"float triangleHash"),tileHash=find(fs,"float tileHash");
 const auto cross=find(fs,"float cross2");
 const auto flip=find(fs,"if ( TileConfigOut");
 const auto aspect=find(fs,"float aspect"),pixel=find(fs,"vec2 p ="),ellipse=find(fs,"vec2 ellipseCenter");
 const auto core=find(fs,"vec2 corePoint"),border=find(fs,"for ( int i"),slot=find(fs,"float slot");
 const auto test=find(fs,"if ( scale"),tiles=find(fs,"for ( int emitter"),result=find(fs,"float invertMask");
 const auto tileBody=find(fs,"vec4 tile ="),ratio=find(fs,"vec2 ratio ="),center=find(fs,"vec2 center =");
 const auto q=find(fs,"vec2 q ="),radiusCheck=find(fs,"if ( radius"),particle=find(fs,"float slot = float ( particle");
 const auto particleTest=particle?find(Text(particle),"if ( scale"):nullptr;
 const auto endMain=main?find(Text(main),"}"):nullptr;
 if(!ratio||!center||!q||!radiusCheck||!particle||!particleTest||!endMain)return false;
 if(!tileBody||!main||!hash||!tileHash||!cross||!flip||!aspect||!pixel||!ellipse||
    !core||!border||!slot||!test||!tiles||!result)return false;
 auto join=[](std::initializer_list<Text> parts){
  std::size_t n=0;for(auto part:parts)n+=part.size()+1;
  auto* dst=static_cast<char*>(std::malloc(n+1));if(!dst)return dst;
  auto* at=dst;for(auto part:parts){std::memcpy(at,part.data(),part.size());at+=part.size();*at++='\n';}
  *at=0;return dst;
 };
 p.tileVertex=p.vertex;p.tileFragment=p.fragment;
 // Evaluate the author's geometry on the quad vertices, not in a long
 // fragment loop. Five flat pairs plus the original five varyings fit in 15 slots.
 p.vertex=join({Text(vs.data(),main),Text(hash,tileHash),R"(
flat out vec4 RPlusX[5];flat out vec3 RPlusY[5];
)",Text(main,endMain),Text(aspect,pixel),Text(ellipse,core),R"(
 for(int j=0;j<5;++j){
  int i=int(TileConfigOut.y)+j;
  RPlusX[j]=vec4(0.0);RPlusY[j]=vec3(0.0);
  if(TriangleConfigOut.x<0.5 || i>=64 || float(i)>=TriangleConfigOut.z)continue;
)",Text(slot,test),R"(
  RPlusX[j]=vec4(a.x,b.x,c.x,scale);RPlusY[j]=vec3(a.y,b.y,c.y);
 }
}
)"});
 p.fragment=join({Text(fs.data(),hash),"flat in vec4 RPlusX[5];flat in vec3 RPlusY[5];",
                  Text(cross,border),R"(
 for(int j=0;j<5;++j){
  vec4 x=RPlusX[j];vec3 y=RPlusY[j];
  if(x.w>0.0001)coverage+=min(1.0,insideTriangle(p,vec2(x.x,y.x),vec2(x.y,y.y),vec2(x.z,y.z)));
 }
)",Text(result)});
 if(!p.vertex||!p.fragment)return false;
 // The emitter's radius and bounds are shared. Pass six particles per draw
 // and preserve the absolute particle/emitter indices used for randomness.
 auto* tileVertex=join({Text(vs.data(),main),Text(tileHash,cross),R"(
flat out vec4 RPlusX[6];flat out vec3 RPlusY[6];flat out vec3 RPlusBounds;
)",Text(main,endMain),Text(aspect,pixel),R"(
 int emitter=int(TriangleConfigOut.w);
 vec2 tileCenter=TriangleTile0Out.xy;
)",Text(tileBody,radiusCheck),Text(center,q),R"(
 RPlusBounds=vec3(center,radius);
 for(int j=0;j<6;++j){
  int particle=int(TriangleConfigOut.z)+j;
  RPlusX[j]=vec4(0.0);RPlusY[j]=vec3(0.0);
  if(radius<=0.0 || float(particle)>=TileConfigOut.y)continue;
)",Text(particle,particleTest),R"(
  RPlusX[j]=vec4(a.x,b.x,c.x,scale);RPlusY[j]=vec3(a.y,b.y,c.y);
 }
}
)"});
 auto* tile=join({Text(fs.data(),hash),R"(
flat in vec4 RPlusX[6];flat in vec3 RPlusY[6];flat in vec3 RPlusBounds;
)",Text(cross,flip),Text(ratio,ellipse),R"(
 float coverage=0.0;
 if(RPlusBounds.z>0.0){
  vec2 q=(p-RPlusBounds.xy)/RPlusBounds.z;
  if(abs(q.x)<=4.8 && q.y>=-6.4 && q.y<=3.7){
   for(int j=0;j<6;++j){
    vec4 x=RPlusX[j];vec3 y=RPlusY[j];
    if(x.w>0.0001)coverage+=min(1.0,insideTriangle(p,vec2(x.x,y.x),vec2(x.y,y.y),vec2(x.z,y.z)));
   }
  }
 }
)",Text(result)});
 if(!tile||!tileVertex){std::free(tile);std::free(tileVertex);return false;}
 std::free(p.tileVertex);std::free(p.tileFragment);p.tileVertex=tileVertex;p.tileFragment=tile;
 TrimTriangleInputs(p.tileVertex,true);TrimTriangleInputs(p.tileFragment,true);
 // Keep projection inputs local to the vertex stage to free varying slots.
 for(auto* stage:{p.tileVertex,p.tileFragment}){
  Text src=stage;
  while(!src.empty()){
   const auto token=Token(src);
   if(token!=(stage==p.tileVertex?"out":"in"))continue;
   auto rest=src;Token(rest);
   const auto name=Token(rest);
   if(name=="TriangleConfigOut"||name=="TileConfigOut"||name=="TriangleTile0Out"||name=="TileMetricsOut")
    std::memset(stage+(token.data()-stage),' ',token.size());
  }
 }
 TrimTriangleInputs(p.vertex);TrimTriangleInputs(p.fragment);
 return true;
}
Program* Make(std::string_view owner,std::string_view name,std::string_view vertex,
              std::string_view fragment,std::string_view parameters,const ShaderBackend& backend,bool vertexEntities=false,bool fragmentEntities=false) {
 std::size_t count=0,stride=0;if(!Parameters(parameters,&count,&stride))return nullptr;
 if(count>SIZE_MAX/sizeof(ShaderParameter)||count>SIZE_MAX/sizeof(ShaderAttribute)-6||stride>SIZE_MAX/(4*sizeof(float)))return nullptr;
 auto* p=static_cast<Program*>(std::calloc(1,sizeof(Program)));if(!p)return nullptr;p->backend=backend;
 p->owner=Copy(owner);p->name=DecodeXml(name);
 auto* vertexText=vertexEntities?DecodeXml(vertex):Copy(vertex);auto* fragmentText=fragmentEntities?DecodeXml(fragment):Copy(fragment);
 if(!vertexText||!fragmentText){std::free(vertexText);std::free(fragmentText);Free(p,false);return nullptr;}
 p->identity=shader_identity::Classify(vertexText,fragmentText);
 p->vertex=Translate(vertexText,true);p->fragment=Translate(fragmentText,false);std::free(vertexText);std::free(fragmentText);
 p->parameters=static_cast<ShaderParameter*>(std::calloc(count?count:1,sizeof(ShaderParameter)));
 p->attributes=static_cast<ShaderAttribute*>(std::calloc(count+6,sizeof(ShaderAttribute)));
 p->vertices=static_cast<float*>(std::calloc(4*stride,sizeof(float)));
 if(!p->owner||!p->name||!p->vertex||!p->fragment||!p->parameters||!p->attributes||!p->vertices){Free(p,false);return nullptr;}
 p->attributes[0]={"Position",3,0};p->attributes[1]={"Color",4,0};p->attributes[2]={"TexCoord",2,0};
 p->attributes[3]={"RenderData",4,0};p->attributes[4]={"Scale",1,0};
 if(!Parameters(parameters,&count,&stride,p)){Free(p,false);return nullptr;}
 using shader_identity::Kind;
 if(p->identity==Kind::TriangleInversion){
  constexpr const char* names[]={"TriangleConfig","TileConfig","TriangleTile0","TriangleTile1",
      "TriangleTile2","TriangleTile3","TriangleTile4","TriangleTile5","TriangleTile6","TriangleTile7","TileMetrics"};
  bool matches=count==std::size(names)&&stride==56;
  for(std::size_t i=0;matches&&i<count;++i)
   matches=p->parameters[i].components==(i==10?2u:4u)&&!std::strcmp(p->parameters[i].name,names[i]);
  if(!matches)p->identity=Kind::None;
  else if(!SplitTriangle(*p)){Free(p,false);return nullptr;}
 }
 if((p->identity==Kind::GravityWave&&(count!=9||stride!=48||std::strcmp(p->parameters[0].name,"WaveCommon")))||
    (p->identity==Kind::BlackHole&&(count!=5||stride!=34||std::strcmp(p->parameters[0].name,"BHCommon")))||
    (p->identity==Kind::NightVision&&(count!=1||stride!=18||std::strcmp(p->parameters[0].name,"NightVision"))))
  p->identity=Kind::None;
 const bool needsControlMemory = p->identity >= shader_identity::Kind::ExtendedCopy;
 if(((p->identity==shader_identity::Kind::Copy||p->identity==shader_identity::Kind::ExtendedCopy)&&count!=0)||
    (needsControlMemory&&backend.hasExpandedControlMemory&&!backend.hasExpandedControlMemory())||
    (p->identity==shader_identity::Kind::Pixelation&&
     (count!=1||p->parameters[0].components!=1||p->parameters[0].offset!=14||
      std::strcmp(p->parameters[0].name,"PixelAmount")))||
    (p->identity==shader_identity::Kind::InactiveSleeper&&!SleeperInterface(*p,count))||
    !ReverieInterface(*p,count))
  p->identity=shader_identity::Kind::None;
 p->view={p->owner,p->name,p->vertex,p->fragment,p->attributes,p->parameters,count+5,count,stride};
 p->bytes=sizeof(Program)+(count?count:1)*sizeof(ShaderParameter)+(count+6)*sizeof(ShaderAttribute)+4*stride*sizeof(float)+
  std::strlen(p->owner)+std::strlen(p->name)+std::strlen(p->vertex)+std::strlen(p->fragment)+4;
 for(std::size_t i=0;i<count;++i)p->bytes+=std::strlen(p->parameters[i].name)+1;
 if(p->tileFragment)p->bytes+=std::strlen(p->tileVertex)+std::strlen(p->tileFragment)+2;
 return p;
}
void Insert(Program** list,Program* value) {
 while(*list&&std::strcmp((*list)->name,value->name)<0)list=&(*list)->next;
 if(*list&&!std::strcmp((*list)->name,value->name)){auto* old=*list;value->next=old->next;*list=value;Free(old,true);}
 else {value->next=*list;*list=value;}
}
void Recount(){g_State.count=0;g_State.bytes=0;for(auto* p=g_State.programs;p;p=p->next){++g_State.count;g_State.bytes+=p->bytes;}}
}
char* TranslateShaderSource(std::string_view source,bool vertex) { return Translate(source,vertex); }
bool LoadShaderXml(std::string_view owner,std::string_view xml,const ShaderBackend& backend) noexcept {
 if(g_State.active){g_State.error=ShaderPipelineError::Busy;return false;}
 if(!backend.compile||!backend.destroy||!backend.frameInfo||!backend.createTarget||!backend.releaseTarget||
    !backend.target||!backend.clear||!backend.standardVertices||!backend.draw||!backend.drain){g_State.error=ShaderPipelineError::NativeCompile;return false;}
 Xml parser{xml,0};Tag tag{};Program* added=nullptr;
 if(!parser.Next(&tag)||tag.end||tag.name!="shaders"){g_State.error=ShaderPipelineError::Xml;return false;}
 const bool emptyRoot=tag.empty;
 while(!emptyRoot&&parser.Next(&tag)) {
  if(tag.end&&tag.name=="shaders")break;
  if(tag.end||tag.empty||tag.name!="shader")goto xml_failed;
  const auto name=Attribute(tag.attributes,"name");std::string_view vertex,fragment,parameters;bool closed=false,vertexEntities=false,fragmentEntities=false;
  while(parser.Next(&tag)) {
   if(tag.end&&tag.name=="shader"){closed=true;break;}
   if(tag.end)goto xml_failed;
   if(tag.empty){if(tag.name=="parameters"){parameters={};continue;}goto xml_failed;}
   if(tag.name=="vertex"){if(!parser.Text("vertex",&vertex,&vertexEntities))goto xml_failed;}
   else if(tag.name=="fragment"){if(!parser.Text("fragment",&fragment,&fragmentEntities))goto xml_failed;}
   else if(tag.name=="parameters") {
    const auto begin=parser.position;Tag param{};
    while(parser.Next(&param)&&!(param.end&&param.name=="parameters")){}
    if(!param.end||param.name!="parameters")goto xml_failed;
    const auto close=xml.rfind("</parameters",parser.position);if(close==xml.npos||close<begin)goto xml_failed;parameters=xml.substr(begin,close-begin);
   }else goto xml_failed;
  }
  if(!closed||vertex.empty()||fragment.empty())goto xml_failed;
  std::size_t parameterCount{},stride{};
  if(!Parameters(parameters,&parameterCount,&stride)){g_State.error=ShaderPipelineError::Type;FreeList(added,true);return false;}
  auto* program=Make(owner,name,vertex,fragment,parameters,backend,vertexEntities,fragmentEntities);
  if(!program){g_State.error=ShaderPipelineError::OutOfMemory;FreeList(added,true);return false;}
  auto native=program->view;
  // Both omit Scale; only the tile pass needs emitter pairs and metrics.
  ShaderAttribute border[7]{};
  if(program->tileFragment){
   std::memcpy(border,native.attributes,4*sizeof(ShaderAttribute));
   std::memcpy(border+4,native.attributes+5,2*sizeof(ShaderAttribute));
   native.attributes=border;native.attributeCount=6;native.strideFloats=21;
  }
  if(!backend.compile(native,&program->native)||!program->native){g_State.error=ShaderPipelineError::NativeCompile;Free(program,true);FreeList(added,true);return false;}
  if(program->tileFragment){
   auto tile=program->view;tile.vertex=program->tileVertex;tile.fragment=program->tileFragment;
   ShaderAttribute attrs[9]{};
   std::memcpy(attrs,tile.attributes,4*sizeof(ShaderAttribute));
   std::memcpy(attrs+4,tile.attributes+5,3*sizeof(ShaderAttribute));attrs[7]=tile.attributes[15];
   tile.attributes=attrs;tile.attributeCount=8;tile.strideFloats=27;
   if(!backend.compile(tile,&program->tileNative)||!program->tileNative){
    g_State.error=ShaderPipelineError::NativeCompile;Free(program,true);FreeList(added,true);return false;
   }
  }
  Insert(&added,program);
 }
 if(!emptyRoot&&(tag.name!="shaders"||!tag.end))goto xml_failed;
 // 发布新版本前先等待旧绘制结束。替换同owner时保留其他模组并按PC名字排序。
 if(!emptyRoot&&!g_State.copyProgram){
  auto* copy=Make("runtime","__copy_capture",
   "attribute vec3 Position; attribute vec2 TexCoord; varying vec2 RPlusUV; uniform mat4 Transform;void main(){gl_Position=Transform*vec4(Position,1.0);RPlusUV=TexCoord;}",
   "uniform sampler2D Texture0;varying vec2 RPlusUV;void main(){gl_FragColor=texture2D(Texture0,RPlusUV);}",{},backend);
  if(!copy){g_State.error=ShaderPipelineError::OutOfMemory;FreeList(added,true);return false;}
  if(!backend.compile(copy->view,&copy->native)||!copy->native){Free(copy,true);FreeList(added,true);g_State.error=ShaderPipelineError::NativeCompile;return false;}
  g_State.copyProgram=copy;
 }
 backend.drain();
 for(auto** slot=&g_State.programs;*slot;){auto* p=*slot;if(std::string_view(p->owner)==owner){*slot=p->next;Free(p,true);}else slot=&p->next;}
 while(added){auto* next=added->next;added->next=nullptr;Insert(&g_State.programs,added);added=next;}
 Recount();g_State.error=ShaderPipelineError::None;return true;
xml_failed:
 FreeList(added,true);g_State.error=ShaderPipelineError::Xml;return false;
}
void SetShaderValueProvider(ShaderValueProvider provider) noexcept {g_State.values=provider;}
namespace {
bool IdentityOutput(const Program& p,const float* before) {
 if(p.identity==shader_identity::Kind::None)return false;
 std::size_t activeOffset=0;
 if(p.identity==shader_identity::Kind::InactiveSleeper){
  for(std::size_t i=0;i<p.view.parameterCount;++i)
   if(!std::strcmp(p.parameters[i].name,"ActiveIn"))activeOffset=p.parameters[i].offset;
  if(!activeOffset)return false;
 }
 for(unsigned i=0;i<4;++i){
  const auto* v=p.vertices+i*p.view.strideFloats;
  if(std::memcmp(v,before+i*14,14*sizeof(float)))return false;
  for(unsigned component=3;component<7;++component)if(v[component]!=1.f)return false;
  if(p.identity==shader_identity::Kind::Pixelation&&
     (!std::isfinite(v[14])||v[14]>0.001f||v[14]!=p.vertices[14]))return false;
  if(p.identity==shader_identity::Kind::InactiveSleeper&&v[activeOffset]!=0.f)return false;
  // Common time/aspect values may change even with no emitters.
  if(p.identity==shader_identity::Kind::GravityWave||p.identity==shader_identity::Kind::BlackHole)
   for(std::size_t j=p.parameters[1].offset;j<p.view.strideFloats;++j)if(v[j]!=0.f)return false;
  if(p.identity==shader_identity::Kind::TriangleInversion&&
     (v[14]!=0.f||v[18]!=0.f||v[21]!=0.f))return false;
  if(p.identity==shader_identity::Kind::NightVision&&v[14]!=0.f)return false;
  // These slots are guarded by the full parameter declaration at load time.
  if (p.identity == shader_identity::Kind::ReverieGeneral &&
      (v[14] != 0.f || v[15] != 0.f || v[17] != 0.f)) return false;
  if (p.identity == shader_identity::Kind::ReverieTimeWarp && v[14] != 0.f) return false;
  if (p.identity == shader_identity::Kind::ReverieBloodboon &&
      (v[14] != 0.f || v[15] != 0.f)) return false;
 }
 return true;
}
}
#if defined(ISAAC_PRESENT_TRIAL)
bool NativeGenerationPresent(bool) noexcept;
// Remaining source frames, mode, begin, resolved, extra submits, captures,
// failures, extra submit ticks, composite ticks, dimensions and XML pass count.
// Phase ticks [13,14], submit location [15,16], manual override and auto state [17,18].
// [22] disables local protection for a paired comparison in the same process.
// [23] restores the previous dense combat thresholds for paired trials.
// [24] restores submission before input on direction changes for paired trials.
// [25] restores cancellation on turns at scene start for paired trials.
alignas(8) std::uint64_t g_InterpolationTrial[26]{};
// [19] retained halves, [20] native Present ticks, [21] elapsed ticks to submit.
void BeginGenerationLoad() noexcept;
bool GenerationInCombat(unsigned&) noexcept;
bool GenerationDirections(unsigned&) noexcept;
PredictionFocus GenerationFocus(const ShaderFrameInfo&) noexcept;
static PredictionInput predictionInput{};
// Trial-only circular trace of completed screen draws. Read off-thread after
// the sample. This records CPU submission boundaries, not display scanout.
std::uint64_t g_GenerationDraws[1025]{};
// Same slots as g_GenerationDraws. Top two bits distinguish original,
// first prediction, deferred first prediction and second prediction.
std::uint32_t g_GenerationSteps[1024]{};
// Bits 24..29 describe the interval ending at this draw, including cancelled
// predictions. Keep 24 native cycle bits and the original two draw-kind bits.
enum class PredictionDecision : unsigned {
 None, Inactive, History, Scene, Turn, Early, Expired, Backend, Target, Pack,
 Protected, MissingFocus, SecondScene, SecondExpired, SecondTurn, ProtectedScene
};
static PredictionDecision decision{};
static void RecordScreenDraw(std::uint64_t tick, unsigned kind=0) noexcept {
 auto& count=g_GenerationDraws[0];
 g_GenerationSteps[count&1023]=(kind<<30)|(static_cast<unsigned>(decision)<<24)|
     (NativeFrameClock::Count()&0xffffffu);
 decision=PredictionDecision::None;
 g_GenerationDraws[1+(count&1023)]=tick;
 ++count;
}
static FrameCadence sourceCadence{};
#include "application/shader/frame_generation.hpp"
// Most recent game input hook to original screen draw, in CPU ticks.
std::uint64_t g_FrameInputTiming[513]{};
static std::uint64_t inputTick{};
std::uint64_t g_DirectionTiming[129]{};
std::uint64_t g_DirectionOnset[128]{};
std::uint64_t g_DirectionDispatch[128]{};
static std::uint64_t directionTick{},dispatchDelay{};
bool NoteFrameInput() noexcept {
 if(!g_DisplaySettings.active.generation)return false;
 inputTick=generation::Tick();
 unsigned mask{};
 bool edge=false;
 if(GenerationDirections(mask)) {
  edge=!predictionInput.changed && mask!=predictionInput.previous;
  if(edge)directionTick=inputTick;
  predictionInput.Observe(mask);
 }
 // Only a fresh direction edge can benefit from reordering. Leave steady
 // movement and later input polls in the same update on their usual cadence.
 const bool inputFirst=edge && !__atomic_load_n(&g_InterpolationTrial[24],__ATOMIC_ACQUIRE);
 if(!inputFirst)SubmitPendingFrame(false);
 if(edge)dispatchDelay=generation::Tick()-inputTick;
 return inputFirst;
}
#endif
bool BeginShaderFrame() noexcept {
 if(g_State.active)return false;
#if defined(ISAAC_PRESENT_TRIAL)
 SubmitPendingFrame(true);
 auto& h=generation::history;
 auto remaining=__atomic_load_n(&g_InterpolationTrial[0],__ATOMIC_ACQUIRE);
 // An unfinished capture cannot supply a source or a retained half.
 if(h.active || (h.valid && !h.scene.Continues(generation::CurrentScene())))
  generation::DiscardHistory();
 h.active=false;
 const bool controlled=remaining && remaining<=3600;
 unsigned live{};
 const bool combat=g_DisplaySettings.active.generation && GenerationInCombat(live);
 const bool sustain=!(__atomic_load_n(&g_InterpolationTrial[23],__ATOMIC_ACQUIRE)&1);
 const bool automatic=g_DisplaySettings.active.generation &&
     sourceCadence.Advance(generation::Tick(),combat,live,sustain) &&
     !__atomic_load_n(&g_InterpolationTrial[17],__ATOMIC_ACQUIRE);
 g_InterpolationTrial[18]=automatic;
 if(!controlled && !automatic) {
  // Keep compiled programs and private images until resize or shader
  // unload. Recompiling after every pacing transition causes a long
  // interval that immediately disables generation again.
  generation::DiscardHistory();
  if(!g_State.programs)return false;
 } else {
  ++g_InterpolationTrial[2];
  if(controlled) {
   __atomic_compare_exchange_n(&g_InterpolationTrial[0],&remaining,remaining-1,false,__ATOMIC_RELEASE,__ATOMIC_RELAXED);
  } else {
   g_InterpolationTrial[1]=4;
  }
 }
 const auto& backend=g_State.programs?g_State.programs->backend:NativeShaderBackend();
#else
 if(!g_State.programs)return false;
 const auto& backend=g_State.programs->backend;
#endif
 ShaderFrameInfo frame{};if(!backend.frameInfo(&frame)||!frame.width||!frame.height){g_State.error=ShaderPipelineError::Target;return false;}
#if defined(ISAAC_PRESENT_TRIAL)
 if(controlled || automatic) {
  g_InterpolationTrial[9]=frame.width;
  g_InterpolationTrial[10]=frame.height;
  g_InterpolationTrial[11]=g_State.count;
  const bool cold=h.width!=frame.width || h.height!=frame.height;
  if(!generation::Arm(backend,frame)) {
   ++g_InterpolationTrial[6];
   __atomic_store_n(&g_InterpolationTrial[17],1,__ATOMIC_RELEASE);
   __atomic_store_n(&g_InterpolationTrial[0],0,__ATOMIC_RELEASE);
   if(!g_State.programs)return false;
  } else if(cold) {
   sourceCadence.last=generation::Tick();
   sourceCadence.elapsed=0;
   sourceCadence.samples=0;
  }
 }
#endif
 if(g_State.targetWidth!=frame.width||g_State.targetHeight!=frame.height||g_State.targetBackend.createTarget!=backend.createTarget) {
  backend.drain();if(g_State.targetBackend.releaseTarget)for(auto& target:g_State.targets)g_State.targetBackend.releaseTarget(&target);
  g_State.targetBackend=backend;
  g_State.targetWidth=0;g_State.targetHeight=0;
  if(!backend.createTarget(frame.width,frame.height,"PC custom shader capture",&g_State.targets[0])||
     !backend.createTarget(frame.width,frame.height,"PC custom shader intermediate",&g_State.targets[1])) {
   for(auto& target:g_State.targets){backend.releaseTarget(&target);}
   g_State.error=ShaderPipelineError::Target;return false;
  }
  g_State.targetWidth=frame.width;g_State.targetHeight=frame.height;
 }
 g_State.frame=frame;g_State.frameBackend=&backend;g_State.active=true;++g_State.frames;
 return true;
}
bool CaptureShaderScreenTarget() noexcept {
 if(!g_State.active||g_State.finishing){return false;}
#if defined(ISAAC_PRESENT_TRIAL)
 if(generation::history.active){generation::history.captured=true;++g_InterpolationTrial[5];}
#endif
 g_State.frame.previous={};g_State.frame.previousFlag=true;
 g_State.frameBackend->target(g_State.targets[0],true);g_State.frameBackend->clear();return true;
}
void FinishShaderFrame(std::uintptr_t manager) noexcept {
 if(!g_State.active||g_State.finishing){return;}
 g_State.finishing=true;
 const auto& backend=*g_State.frameBackend;unsigned source=0;bool pendingCopy=false;
#if defined(ISAAC_PRESENT_TRIAL)
 const bool generate=generation::history.active && generation::history.captured;
 if(generation::history.active&&!generate){
  generation::DiscardHistory();
  ++g_InterpolationTrial[12];
 }
#else
 constexpr bool generate=false;
#endif
 unsigned consecutiveCopies = 0;
 for(auto* p=g_State.programs;p;p=p->next) {
  for(unsigned i=0;i<4;++i)std::memset(p->vertices+i*p->view.strideFloats+14,0,(p->view.strideFloats-14)*sizeof(float));
  if(!backend.standardVertices(g_State.targets[source],g_State.frame,p->vertices,p->view.strideFloats)){
   g_State.error=ShaderPipelineError::Target;g_State.finishing=false;AbortShaderFrame();return;
  }
  float standardBefore[4*14];
  if(p->identity!=shader_identity::Kind::None)
   for(unsigned i=0;i<4;++i)std::memcpy(standardBefore+i*14,p->vertices+i*p->view.strideFloats,14*sizeof(float));
  if(g_State.values&&backend.prepareCallbackDraw)backend.prepareCallbackDraw();
  const bool valuesOk=!g_State.values||g_State.values(p->view,p->vertices,manager);
  if(!valuesOk){
   ++g_State.valueFailures;g_State.error=ShaderPipelineError::Values;
   for(unsigned i=0;i<4;++i)std::memset(p->vertices+i*p->view.strideFloats+14,0,(p->view.strideFloats-14)*sizeof(float));
  }
  if(backend.flushPending)backend.flushPending();
  if(g_State.unloadPending){
   // Lua回调返回后才释放Program；先用原生标准shader拷回已画好的场景。
   backend.target(g_State.frame.previous,g_State.frame.previousFlag);backend.clear();
   float standard[4*14]{};
   if(backend.standardVertices(g_State.targets[source],g_State.frame,standard,14))
    backend.draw(g_State.targets[source],g_State.copyProgram->native,standard,4,14*sizeof(float));
   g_State.active=false;g_State.finishing=false;return; // 原Present结束后才释放GPU对象。
  }
  // 作者回调与其绘制批次已经按原顺序提交。原图输出无需另清目标/绘制；
  // 保留同一源图供下一项消费，末尾只做一次必要的屏幕输出。
  if(consecutiveCopies<8&&valuesOk&&IdentityOutput(*p,standardBefore)){
   ++consecutiveCopies;pendingCopy=true;continue;
  }
  unsigned tiles=0,groups=1;
  float packed[4*27];
  auto stride=p->view.strideFloats;
  const float* vertices=p->vertices;
  if(p->tileNative){
   vertices=packed;stride=21;
   for(unsigned i=0;i<4;++i){
    const auto* vertex=p->vertices+i*p->view.strideFloats;
    const auto count=vertex[p->parameters[1].offset];
    const auto particles=vertex[19];
    if(particles>0.f)groups=std::max(groups,static_cast<unsigned>(std::ceil(std::min(particles,18.f)/6.f)));
    if(count>0.f)tiles=std::max(tiles,static_cast<unsigned>(std::ceil(std::min(count,16.f))));
    std::memcpy(packed+i*21,vertex,13*sizeof(float));
    std::memcpy(packed+i*21+13,vertex+14,8*sizeof(float));
   }
  }
  unsigned limit=1;
  if(p->tileNative)for(unsigned i=0;i<4;++i){
   const auto* config=packed+i*21+13;
   if(config[0]>=0.5f&&config[2]>0.f)
    limit=std::max(limit,static_cast<unsigned>(std::ceil(std::min(config[2],64.f))));
  }
  for(unsigned first=0;first<limit;first+=5){
   if(p->tileNative)for(unsigned i=0;i<4;++i){
    auto* v=packed+i*21;
    v[18]=static_cast<float>(first); // tile particle count is unused in the border stage
    if(first){v[3]=v[4]=v[5]=v[6]=1.f;v[20]=0.f;}
   }
   const bool intermediate=first+5<limit||tiles||p->next||generate;
   backend.target(intermediate?g_State.targets[1-source]:g_State.frame.previous,intermediate||g_State.frame.previousFlag);backend.clear();
   backend.draw(g_State.targets[source],p->native,vertices,4,static_cast<unsigned>(stride*sizeof(float)));
   ++g_State.passes;source=1-source;pendingCopy=false;consecutiveCopies=0;
  }
  for(unsigned batch=0;batch<tiles*groups;++batch){
   const unsigned emitter=batch/groups;
   const bool more=batch+1<tiles*groups||p->next||generate;
   backend.target(more?g_State.targets[1-source]:g_State.frame.previous,more||g_State.frame.previousFlag);backend.clear();
   for(unsigned i=0;i<4;++i){
    const auto* vertex=p->vertices+i*p->view.strideFloats;
    auto* v=packed+i*27;
    std::memcpy(v,vertex,13*sizeof(float));
    v[3]=v[4]=v[5]=v[6]=1.f;
    std::memcpy(v+13,vertex+14,8*sizeof(float));
    v[15]=static_cast<float>((batch%groups)*6);v[16]=static_cast<float>(emitter);
    std::memcpy(v+21,vertex+22+emitter*2,2*sizeof(float));v[23]=v[24]=0.f;
    std::memcpy(v+25,vertex+54,2*sizeof(float));
   }
   backend.draw(g_State.targets[source],p->tileNative,packed,4,27*sizeof(float));
   ++g_State.passes;source=1-source;
  }
 }
#if defined(ISAAC_PRESENT_TRIAL)
 if(generate){
  // With no XML pass, the engine's final scene batches still belong to the
  // capture. Flush them before Output switches to the screen and samples it.
  if(!g_State.programs)backend.flushPending();
  generation::Output(backend,g_State.targets[source],g_State.frame);
  pendingCopy=false;
 }
#endif
 if(pendingCopy){
  float standard[4*14]{};
  if(!backend.standardVertices(g_State.targets[source],g_State.frame,standard,14)){
   g_State.error=ShaderPipelineError::Target;g_State.finishing=false;AbortShaderFrame();return;
  }
  backend.target(g_State.frame.previous,g_State.frame.previousFlag);backend.clear();
  backend.draw(g_State.targets[source],g_State.copyProgram->native,standard,4,14*sizeof(float));
  ++g_State.passes;
 }
#if defined(ISAAC_PRESENT_TRIAL)
 RecordScreenDraw(generation::Tick());
 if(!generate)decision=PredictionDecision::Inactive;
 else if(!generation::history.pending)decision=PredictionDecision::History;
 if(inputTick) {
  const auto elapsed=generation::Tick()-inputTick;
  const bool changed=predictionInput.Consume();
  if(elapsed<FrameCadence::frequency/10) {
   if(changed) {
    auto& changeCount=g_DirectionTiming[0];
    g_DirectionOnset[changeCount&127]=inputTick+elapsed-directionTick;
    g_DirectionDispatch[changeCount&127]=dispatchDelay;
    g_DirectionTiming[1+(changeCount&127)]=elapsed;
    ++changeCount;
   }
   auto& n=g_FrameInputTiming[0];
   g_FrameInputTiming[1+(n&511)]=elapsed;
   ++n;
  }
  inputTick=directionTick=0;
 }
#endif
 backend.target(g_State.frame.previous,g_State.frame.previousFlag);g_State.active=false;g_State.finishing=false;
}
void AbortShaderFrame() noexcept {
#if defined(ISAAC_PRESENT_TRIAL)
 // The manager also calls Abort after a successful Finish. Preserve a
 // completed frame in that case, but discard an interrupted capture.
 if(g_State.active)generation::DiscardHistory();
#endif
 if(g_State.active){g_State.frameBackend->target(g_State.frame.previous,g_State.frame.previousFlag);g_State.active=false;}
 if(g_State.unloadPending&&!g_State.finishing){g_State.unloadPending=false;UnloadShaderPrograms();}
}
void UnloadShaderPrograms() noexcept {
 if(g_State.active){g_State.unloadPending=true;return;}
#if defined(__SWITCH__)
 sprite_shader::Unload();
#endif
#if defined(ISAAC_PRESENT_TRIAL)
 generation::Reset(NativeShaderBackend());
 sourceCadence={};
 inputTick=directionTick=0;predictionInput={};decision=PredictionDecision::None;
#endif
 AbortShaderFrame();if(g_State.targetBackend.drain)g_State.targetBackend.drain();
 if(g_State.targetBackend.releaseTarget)for(auto& target:g_State.targets)g_State.targetBackend.releaseTarget(&target);
 if(g_State.programs){g_State.programs->backend.drain();FreeList(g_State.programs,true);}
 Free(g_State.copyProgram,true);g_State.copyProgram=nullptr;
 g_State.programs=nullptr;g_State.count=0;g_State.bytes=0;g_State.targetWidth=0;g_State.targetHeight=0;
}
ShaderPipelineStats ShaderPipelineStatsSnapshot() noexcept {return{g_State.count,g_State.bytes,g_State.frames,g_State.passes,g_State.valueFailures,g_State.error};}
}
