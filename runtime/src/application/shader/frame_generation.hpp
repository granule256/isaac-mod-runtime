// Included inside isaac::runtime by shader_pipeline.cpp in the opt-in device build.
// The original frame retains ownership of Lua callbacks and the normal Present.
namespace { namespace generation {
struct History {
    ShaderTarget previous{}, pair{};
    // Borrow the swapped-out source only until the next BeginShaderFrame.
    const ShaderTarget* prior{};
    Program* resolve{};
    Program* prediction{};
    unsigned width{}, height{};
    PredictionFocus focus{};
    PredictionScene scene{};
    bool active{}, captured{}, valid{}, pending{}, packed{}, reuse{}, right{}, marked{};
    std::uint64_t previousTick{}, sourceCycle{}, firstPrediction{};
};
static History history;
static PredictionScene CurrentScene() noexcept {
    return {NativeRoomLoadStartGeneration(),NativeLevelInitGeneration(),
            NativeLevelInitializing() || g_NativeRoomLoadDepth.load(std::memory_order_acquire)!=0};
}
static void DiscardHistory() noexcept {
    auto& h=history;
    h.pending=h.valid=h.packed=h.reuse=false;
    h.firstPrediction=0;
    h.prior=nullptr;
    h.focus={};
}
// Native stages compile separately. Match Make's vertex slots and keep UV
// at the same location even when the resolve pass consumes no motion data.
static constexpr char vertex[] = R"(
layout(location=0) in vec3 Position;
layout(location=1) in vec4 Color;
layout(location=2) in vec2 TexCoord;
layout(location=0) out vec2 uv;
layout(location=1) flat out vec4 info;
uniform mat4 Transform;
void main() {
    gl_Position = Transform * vec4(Position,1.0);
    uv=TexCoord;
    info=Color;
})";
static constexpr char resolve[] = R"(
layout(binding=0) uniform sampler2D Texture0;
layout(location=0) in vec2 uv;
layout(location=0) out vec4 resultColor;
void main() { resultColor = texture(Texture0,uv); }
)";
// Each half holds a full-resolution scene. The right/left order alternates.
// Predict only short, consistent motion. Static pixels, HUD and unmatched
// disocclusions use the exact newest texel, without temporal blending.
static constexpr char motion[] = R"(
layout(binding=0) uniform sampler2D Texture0;
layout(location=0) in vec2 uv;
layout(location=1) flat in vec4 info;
layout(location=0) out vec4 resultColor;
vec3 scene(ivec2 p) { return texelFetch(Texture0,p,0).rgb; }
float delta(vec3 d) { return dot(abs(d),vec3(0.27,0.55,0.18)); }
void main() {
    ivec2 dim=ivec2(info.xy+0.5);
    ivec2 p=clamp(ivec2(uv*vec2(textureSize(Texture0,0))*vec2(0.5,1.0)),ivec2(0),dim-1);
    ivec2 side=ivec2(dim.x,0);
    ivec2 now=p+(info.w>0.5 ? side : ivec2(0));
    ivec2 old=p+(info.w>0.5 ? ivec2(0) : side);
    vec3 current=scene(now), previous=scene(old), result=current;
    float change=delta(current-previous);
    vec2 q=vec2(p)/vec2(dim);
    // On turns z stores the prediction phase plus screen x, w stores the
    // texture side plus a quarter of screen y. Keep the player and a margin
    // around the head and feet identical to the last original.
    bool guarded=info.z>1.5;
    bool later=guarded ? info.z>3.5 : (info.z>0.125 && info.z<0.375);
    vec2 focus=vec2(info.z-(later?4.0:2.0),(info.w-(info.w>0.5?1.0:0.0))*4.0);
    vec2 dist=q-focus;
    bool keep=guarded && abs(dist.x)<0.09 && dist.y> -0.22 && dist.y<0.09;
    if(!keep && change>0.04 && q.x>0.1 && q.x<0.9 && q.y>0.16 && q.y<0.92 &&
       all(greaterThan(min(p,dim-p),ivec2(16)))) {
        float best=0.06;
        ivec2 shift=ivec2(0);
        // Compare displaced two-point patches at both ends of the motion.
        for(int i=0;i<8;i++) {
            int d=i<4 ? 4 : 8;
            ivec2 v=i%4<2 ? ivec2(d,0) : ivec2(0,d);
            if(i%2==1)v=-v;
            float cost=delta(current-scene(old-v))+delta(previous-scene(now+v));
            if(cost<best) { best=cost; shift=v; }
        }
        if(best<0.06 && best<change*0.4) {
            ivec2 offset=later ? (shift*3)/4 : shift/2;
            vec3 candidate=scene(now-offset);
            if(delta(candidate-scene(old-shift-offset))<0.045) result=candidate;
        }
    }
    if(!guarded && info.z>0.5 && uv.x<0.045 && uv.y<0.025) result=vec3(0.05,1.0,0.7);
    resultColor=vec4(result,1.0);
})";

static std::uint64_t Tick() {
    std::uint64_t t;
    asm volatile("mrs %0, cntpct_el0":"=r"(t));
    return t;
}
static void Reset(const ShaderBackend& b) {
    auto& h=history;
    if(h.resolve || h.prediction || h.previous.image || h.pair.image) {
        b.drain();
        b.releaseTarget(&h.previous);
        b.releaseTarget(&h.pair);
        Free(h.resolve,true);
        Free(h.prediction,true);
    }
    h={};
}
static bool Arm(const ShaderBackend& b, const ShaderFrameInfo& frame) {
    auto& h=history;
    if(h.width!=frame.width || h.height!=frame.height) Reset(b);
    if(!h.width) {
        if(frame.width>1920 || frame.height>1080 || !NativeGenerationPresent(false)) return false;
        h.resolve=Make("runtime","fg_resolve",vertex,resolve,{},b);
        h.prediction=Make("runtime","fg_prediction",vertex,motion,{},b);
        if(!h.resolve || !h.prediction || !b.compile(h.resolve->view,&h.resolve->native) ||
           !b.compile(h.prediction->view,&h.prediction->native) ||
           !b.createTarget(frame.width,frame.height,"FG history",&h.previous) ||
           !b.createTarget(2*frame.width,frame.height,"FG pair",&h.pair)) {
            Reset(b);
            return false;
        }
        h.width=frame.width;
        h.height=frame.height;
    }
    h.scene=CurrentScene();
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
    // The actual submission slot is checked after the update. An earlier
    // fast source interval does not tell us when the next one will finish.
    if(mode==5 && (g_InterpolationTrial[2]&1)) insert=false;
    h.reuse=h.packed && insert;
    h.packed=false;
    h.marked=mode==3;
    h.pending=insert;
    h.focus=insert && !h.marked && sourceCadence.fighting &&
        !__atomic_load_n(&g_InterpolationTrial[22],__ATOMIC_ACQUIRE) ?
        GenerationFocus(f) : PredictionFocus{};
    // The engine always presents the newly rendered image first. Only a
    // speculative image may remain in flight across the next update.
    b.target(f.previous,f.previousFlag);
    b.clear();
    b.draw(src,h.resolve->native,quad,4,14*sizeof(float));
    b.flushPending();
    const auto swap=h.previous;
    h.previous=src;
    src=swap;
    h.prior=insert?&src:nullptr;
    h.valid=h.scene.Continues(CurrentScene());
    if(!h.valid)DiscardHistory();
    h.previousTick=now;
    h.sourceCycle=NativeFrameClock::Count();
    h.firstPrediction=0;
    h.active=false;
    ++g_InterpolationTrial[3];
    g_InterpolationTrial[8]+=Tick()-now;
}

static bool Pack(const ShaderBackend& b,const ShaderFrameInfo& f) {
    auto& h=history;
    float side[56]{};
    if(!h.prior || !h.prior->image || !b.standardVertices(h.previous,f,side,14))
        return false;
    for(unsigned i=0;i<4;i++) side[14*i]*=0.5f;
    b.target(h.pair,true);
    auto paint=[&](const ShaderTarget& target){
        b.draw(target,h.resolve->native,side,4,14*sizeof(float));
        b.flushPending();
    };
    // Only a submitted predecessor can supply the retained half. After a
    // cancellation the two sources are still intact, so rebuild both halves.
    if(h.reuse) {
        BeginGenerationLoad();
        ++g_InterpolationTrial[19];
    } else {
        h.right=false;
        b.clear();
        paint(*h.prior);
    }
    if(!h.right) for(unsigned i=0;i<4;i++) side[14*i]+=f.projectionWidth*0.5f;
    paint(h.previous);
    h.right=!h.right;
    h.packed=true;
    return true;
}
} } // namespace generation

void SubmitPendingFrame(bool beforeScene) noexcept {
    auto& h=generation::history;
    const bool second=h.firstPrediction!=0;
    if((!h.pending && !second) || g_State.active) return;
    // Leave the slot to the engine until it actually omits a render.
    // In particular, never let a speculative Present throttle the next
    // real frame just because the current update took more than 10 ms.
    if(!h.scene.Continues(generation::CurrentScene())) {
        generation::DiscardHistory();
        decision=PredictionDecision::History;
        return;
    }
    const auto cycle=NativeFrameClock::Count();
    const auto cycles=cycle-h.sourceCycle;
    const auto now=generation::Tick();
    const auto elapsed=now-h.previousTick;
    const bool deferred=LatePredictionSlot(cycles,elapsed,beforeScene);
    const bool turning=predictionInput.changed && !h.marked;
    const bool protect=turning && h.focus.AllowsTurn(
        sourceCadence.fighting,beforeScene,second,elapsed,sourceCadence.crowded) &&
        (!beforeScene || !__atomic_load_n(&g_InterpolationTrial[25],__ATOMIC_ACQUIRE));
    if(second) {
        // The pair is immutable until the next scene. Never advance it twice.
        if(beforeScene || (turning && !protect) || !h.packed || !h.valid ||
           cycle<h.sourceCycle || cycles>4 || elapsed>40*19200) {
            decision=beforeScene ? PredictionDecision::SecondScene :
                (turning && !protect ? PredictionDecision::SecondTurn : PredictionDecision::SecondExpired);
            h.firstPrediction=0;
            return;
        }
        if(!SecondPredictionSlot(cycles,elapsed,now-h.firstPrediction,beforeScene)) return;
        h.firstPrediction=0;
    } else if(!h.marked && !MissedRender(h.sourceCycle,cycle) && !deferred) {
        if(beforeScene) {
            decision=PredictionDecision::Scene;
            h.pending=false;
            ++g_InterpolationTrial[12];
        }
        return;
    }
    if(turning && !protect) {
        decision=(!h.focus.valid && !__atomic_load_n(&g_InterpolationTrial[22],__ATOMIC_RELAXED) &&
                  sourceCadence.fighting) ? PredictionDecision::MissingFocus : PredictionDecision::Turn;
        // Cancel only this prediction. Both real images remain valid, and
        // the next render will overwrite the older one with the new input.
        h.pending=false;
        ++g_InterpolationTrial[12];
        return;
    }
    if(!beforeScene && elapsed<230400) return;
    h.pending=false;
    // Never replay a stale scene across suspension, loading or mode changes.
    if(elapsed<192000) {
        decision=PredictionDecision::Early;
        ++g_InterpolationTrial[12];
        return;
    }
    if((!second && elapsed>512000) || !h.valid || !NativeGenerationPresent(false)) {
        decision=elapsed>512000 && !second ? PredictionDecision::Expired :
            (!h.valid ? PredictionDecision::History : PredictionDecision::Backend);
        h.valid=false;
        ++g_InterpolationTrial[12];
        return;
    }
    const auto& b=NativeShaderBackend();
    ShaderFrameInfo current{};
    float quad[56]{};
    if(!b.frameInfo(&current) || current.previous.image ||
       current.width!=h.width || current.height!=h.height ||
       !b.standardVertices(h.pair,current,quad,14)) {
        decision=PredictionDecision::Target;
        ++g_InterpolationTrial[6];
        h.valid=false;
        return;
    }
    const auto packStart=generation::Tick();
    if(!second && !generation::Pack(b,current)) {
        decision=PredictionDecision::Pack;
        ++g_InterpolationTrial[6];
        h.valid=false;
        return;
    }
    const auto packed=generation::Tick();
    g_InterpolationTrial[13]+=packed-packStart;
    b.target(current.previous,true);
    b.clear();
    for(unsigned i=0;i<4;i++) {
        quad[14*i+3]=static_cast<float>(h.width);
        quad[14*i+4]=static_cast<float>(h.height);
        quad[14*i+5]=h.marked?1.f:(second?0.25f:0.f);
        quad[14*i+6]=h.right?1.f:0.f;
        if(protect) {
            quad[14*i+5]=(second?4.f:2.f)+h.focus.x;
            quad[14*i+6]+=0.25f*h.focus.y;
        }
    }
    b.draw(h.pair,h.prediction->native,quad,4,14*sizeof(float));
    b.flushPending();
    const auto present=generation::Tick();
    g_InterpolationTrial[14]+=present-packed;
    if(NativeGenerationPresent(true)) {
        if(protect)decision=beforeScene ? PredictionDecision::ProtectedScene : PredictionDecision::Protected;
        RecordScreenDraw(present,second?3u:(deferred?2u:1u));
        if(!second && !beforeScene && !h.marked && !deferred)
            h.firstPrediction=present;
        g_InterpolationTrial[20]+=generation::Tick()-present;
        g_InterpolationTrial[21]+=elapsed;
        if(beforeScene) ++sourceCadence.lateSubmits;
        ++g_InterpolationTrial[4];
        g_InterpolationTrial[7]+=generation::Tick()-now;
        ++g_InterpolationTrial[beforeScene?15:16];
    } else decision=PredictionDecision::Backend;
}
