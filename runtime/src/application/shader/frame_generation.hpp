// Included inside isaac::runtime by shader_pipeline.cpp in the opt-in device build.
// The original frame retains ownership of Lua callbacks and the normal Present.
namespace { namespace generation {
struct History {
    ShaderTarget previous{}, pair{};
    Program* resolve{};
    Program* midpoint{};
    unsigned width{}, height{};
    bool active{}, captured{}, valid{}, pending{}, packed{}, right{};
    std::uint64_t previousTick{};
};
static History history;
static constexpr char vertex[] = R"(
attribute vec3 Position;
attribute vec2 TexCoord;
attribute vec4 Color;
varying vec2 uv;
varying vec4 info;
uniform mat4 Transform;
void main() {
    gl_Position = Transform * vec4(Position,1.0);
    uv=TexCoord;
    info=Color;
})";
static constexpr char resolve[] = R"(
uniform sampler2D Texture0;
varying vec2 uv;
varying vec4 info;
void main() { gl_FragColor = texture2D(Texture0,uv); }
)";
// The left and right halves contain consecutive full scenes. Search both
// directions around the midpoint. Use current pixels for uncertain matches.
static constexpr char motion[] = R"(
uniform sampler2D Texture0;
varying vec2 uv;
varying vec4 info;
vec3 a(vec2 p) { return textureLod(Texture0,vec2(p.x*0.5+info.w*0.5,p.y),0.0).rgb; }
vec3 b(vec2 p) { return textureLod(Texture0,vec2(p.x*0.5+(info.x-info.w)*0.5,p.y),0.0).rgb; }
float distanceRGB(vec3 d) { return dot(abs(d),vec3(0.27,0.55,0.18)); }
void main() {
    vec2 p=uv;
    p.x=clamp(p.x,1.0/float(textureSize(Texture0,0).x),info.x-1.0/float(textureSize(Texture0,0).x));
    vec3 first=a(p), last=b(p);
    vec3 result=last;
    float difference=distanceRGB(first-last);
    // Keep the current sample for HUD edges, white glyphs and disocclusions.
    float white=max(min(first.r,min(first.g,first.b)),min(last.r,min(last.g,last.b)));
    if (difference>0.024 && white<0.60 && p.x>0.08*info.x && p.x<0.92*info.x && p.y>0.13*info.y && p.y<0.94*info.y) {
        // Match opposite sides of each sample with a bounded tap count.
        vec2 px=4.0/vec2(textureSize(Texture0,0));
        vec2 dx=vec2(px.x,0.0),dy=vec2(0.0,px.y);
        vec3 al=a(p-dx), ar=a(p+dx), au=a(p-dy), ad=a(p+dy);
        vec3 bl=b(p-dx), br=b(p+dx), bu=b(p-dy), bd=b(p+dy);
        float x1=distanceRGB(al-br),x2=distanceRGB(ar-bl);
        float y1=distanceRGB(au-bd),y2=distanceRGB(ad-bu);
        // Test the displacement against both endpoints. A flat background
        // alone otherwise tends to win at the edge of a bright moving sprite.
        vec2 sx=x1<x2 ? dx : -dx;
        vec2 sy=y1<y2 ? dy : -dy;
        float x=min(x1,x2)+0.25*(distanceRGB(a(p-2.0*sx)-last)+distanceRGB(b(p+2.0*sx)-first));
        float y=min(y1,y2)+0.25*(distanceRGB(a(p-2.0*sy)-last)+distanceRGB(b(p+2.0*sy)-first));
        vec3 hx=x1<x2 ? al+br : ar+bl;
        vec3 hy=y1<y2 ? au+bd : ad+bu;
        vec3 mid=x<y?hx:hy;
        float confidence=clamp(1.0-2.0*min(x,y)/difference,0.0,1.0);
        confidence*=smoothstep(0.02,0.15,abs(x-y));
        // Prefer the current image over drawing two translucent contours.
        result=mix(last,0.5*mid,confidence);
    }
    if(info.z>0.5 && uv.x<0.045 && uv.y<0.025) result=vec3(0.05,1.0,0.7);
    gl_FragColor=vec4(result,1.0);
})";

static std::uint64_t Tick() {
    std::uint64_t t;
    asm volatile("mrs %0, cntpct_el0":"=r"(t));
    return t;
}
static void Reset(const ShaderBackend& b) {
    auto& h=history;
    if(h.resolve || h.midpoint || h.previous.image || h.pair.image) {
        b.drain();
        b.releaseTarget(&h.previous);
        b.releaseTarget(&h.pair);
        Free(h.resolve,true);
        Free(h.midpoint,true);
    }
    h={};
}
static bool Arm(const ShaderBackend& b, const ShaderFrameInfo& frame) {
    auto& h=history;
    if(h.width!=frame.width || h.height!=frame.height) Reset(b);
    if(!h.width) {
        if(frame.width>1920 || frame.height>1080 || !NativeGenerationPresent(false)) return false;
        h.resolve=Make("runtime","fg_resolve",vertex,resolve,{},b);
        h.midpoint=Make("runtime","fg_midpoint",vertex,motion,{},b);
        if(!h.resolve || !h.midpoint || !b.compile(h.resolve->view,&h.resolve->native) ||
           !b.compile(h.midpoint->view,&h.midpoint->native) ||
           !b.createTarget(frame.width,frame.height,"FG history",&h.previous) ||
           !b.createTarget(frame.width,frame.height,"FG pair",&h.pair)) {
            Reset(b);
            return false;
        }
        h.width=frame.width;
        h.height=frame.height;
    }
    h.active=true;
    h.captured=false;
    return true;
}
static void Output(const ShaderBackend& b,ShaderTarget& src,const ShaderFrameInfo& f) {
    auto& h=history;
    float quad[56]{};
    if(!b.standardVertices(src,f,quad,14)) {
        h.valid=false;
        ++g_InterpolationTrial[6];
        return;
    }
    auto now=Tick();
    auto mode=g_InterpolationTrial[1];
    bool insert=h.valid && now>h.previousTick && now-h.previousTick<1920000 && mode>=2;
    // Mode 4 leaves fast source frames alone. Mode 5 samples one in two.
    if(mode==4 && now-h.previousTick<460800) insert=false;
    if(mode==5 && (g_InterpolationTrial[2]&1)) insert=false;
    auto paint=[&](const ShaderTarget& target,Program* pg,float* v){
        b.draw(target,pg->native,v,4,14*sizeof(float));
        b.flushPending();
    };
    if(insert) {
        b.target(h.pair,true);
        // The previous source is already in one half. Only replace the
        // other half while frames are consecutive, reseeding after a gap.
        const bool reuse=h.packed;
        if(reuse) {
            BeginGenerationLoad();
            ++g_InterpolationTrial[19];
        } else {
            h.right=false;
            b.clear();
        }
        float side[56];
        std::memcpy(side,quad,sizeof(side));
        for(unsigned i=0;i<4;i++) side[14*i]*=0.5f;
        if(!reuse) paint(h.previous,h.resolve,side);
        if(!h.right) for(unsigned i=0;i<4;i++) side[14*i]+=f.projectionWidth*0.5f;
        paint(src,h.resolve,side);
        g_InterpolationTrial[13]+=Tick()-now;
        b.target(f.previous,f.previousFlag);
        b.clear();
        std::memcpy(side,quad,sizeof(side));
        for(unsigned i=0;i<4;i++) {
            side[14*i+3]=quad[2*14+7];
            side[14*i+4]=quad[2*14+8];
            side[14*i+5]=mode==3?1.f:0.f;
            side[14*i+6]=h.right?side[14*i+3]:0.f;
        }
        paint(h.pair,h.midpoint,side);
        h.right=!h.right;
        const auto start=Tick();
        g_InterpolationTrial[14]+=start-now;
        if(mode==6) {
            if(NativeGenerationPresent(true)) {
                ++g_InterpolationTrial[4];
                g_InterpolationTrial[7]+=Tick()-start;
            }
        } else {
            // Let the engine present this midpoint. Submit the real image
            // after the next update has done useful work on the game thread.
            h.pending=true;
        }
    }
    h.packed=insert;
    if(!h.pending) {
        b.target(f.previous,f.previousFlag);
        b.clear();
        paint(src,h.resolve,quad);
    }
    RecordScreenDraw(Tick());
    const auto swap=h.previous;
    h.previous=src;
    src=swap;
    h.valid=true;
    h.previousTick=now;
    h.active=false;
    ++g_InterpolationTrial[3];
    g_InterpolationTrial[8]+=Tick()-now;
}
} } // namespace generation

void SubmitPendingFrame(bool beforeScene) noexcept {
    auto& h=generation::history;
    if(!h.pending || g_State.active) return;
    const auto now=generation::Tick();
    const auto elapsed=now-h.previousTick;
    if(!beforeScene && elapsed<180000) return;
    h.pending=false;
    // Never replay a stale scene across suspension, loading or mode changes.
    if(elapsed>1920000 || !h.valid || !NativeGenerationPresent(false)) {
        h.valid=false;
        ++g_InterpolationTrial[12];
        return;
    }
    const auto& b=NativeShaderBackend();
    ShaderFrameInfo current{};
    float quad[56]{};
    if(!b.frameInfo(&current) || current.previous.image ||
       current.width!=h.width || current.height!=h.height ||
       !b.standardVertices(h.previous,current,quad,14)) {
        ++g_InterpolationTrial[6];
        h.valid=false;
        return;
    }
    b.target(current.previous,true);
    b.clear();
    b.draw(h.previous,h.resolve->native,quad,4,14*sizeof(float));
    b.flushPending();
    const auto present=generation::Tick();
    if(NativeGenerationPresent(true)) {
        RecordScreenDraw(present);
        g_InterpolationTrial[20]+=generation::Tick()-present;
        g_InterpolationTrial[21]+=elapsed;
        if(beforeScene) ++sourceCadence.lateSubmits;
        ++g_InterpolationTrial[4];
        g_InterpolationTrial[7]+=generation::Tick()-now;
        ++g_InterpolationTrial[beforeScene?15:16];
    }
}
