#pragma once
#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdio>

namespace isaac::runtime::imgui_docking {
struct Rect {
    float x{},y{},width{},height{};
    bool Contains(float px,float py) const noexcept {return px>=x&&py>=y&&px<x+width&&py<y+height;}
};
enum class Direction:int {None=-2,Center=-1,Left=0,Right=1,Up=2,Down=3};
struct Preview {
    int target{-1},node{-1};Direction direction{Direction::None};Rect future{};
    bool allowed{},outer{};
};
// Default pinned ImGui 1.92.9b floating-window docking: no DockSpace is
// manufactured. Nodes/tabs are stable bounded storage, independent of Lua.
class Model {
public:
    static constexpr int kWindows=256,kNodes=kWindows*2-1;
    static constexpr std::uint32_t NoResize=2,NoMove=4,NoMouse=512,NoDocking=524288;
    struct Window {
        std::uint64_t generation{};std::uint32_t key{},flags{};
        Rect floating{};int node{-1},previous{-1},next{-1};bool exists{},seen{},visible{};
        int savedNode{-1}; // In-memory DockId, also while an inactive window is detached.
    };
    struct Node {
        Rect rect{};float ratio{0.5F};int parent{-1},first{-1},second{-1},axis{-1};
        float referenceWidth{},referenceHeight{};
        int head{-1},tail{-1},selected{-1},owner{-1};bool used{},visible{},central{};
    };
private:
    std::array<Window,kWindows> windows_{};
    std::array<Node,kNodes> nodes_{};
    struct Request {int source{-1},target{-1},tree{-1};Direction direction{Direction::None};bool outer{};std::uint64_t sourceGeneration{},targetGeneration{};} queued_;
    float separator_{2};bool dirty_{};
    static bool ValidWindow(int w) noexcept {return static_cast<unsigned>(w)<static_cast<unsigned>(kWindows);}
    static bool ValidNode(int n) noexcept {return static_cast<unsigned>(n)<static_cast<unsigned>(kNodes);}
    static bool ValidDirection(Direction direction) noexcept {return direction>=Direction::Center&&direction<=Direction::Down;}
    static bool SameRect(Rect a,Rect b) noexcept {return a.x==b.x&&a.y==b.y&&a.width==b.width&&a.height==b.height;}
    int Allocate(int preferred=-1) noexcept {
        if(ValidNode(preferred)&&!nodes_[preferred].used){nodes_[preferred]=Node{};nodes_[preferred].used=true;dirty_=true;return preferred;}
        for(int i=0;i<kNodes;++i)if(!nodes_[i].used){nodes_[i]=Node{};nodes_[i].used=true;dirty_=true;return i;}
        return -1;
    }
    void Elect(int n) noexcept {
        auto& node=nodes_[n];node.visible=false;int first=-1;
        for(int w=node.head;w>=0;w=windows_[w].next)if(windows_[w].visible){node.visible=true;if(first<0)first=w;}
        if(node.selected<0||windows_[node.selected].node!=n||!windows_[node.selected].visible)
            if(node.selected!=first){node.selected=first;dirty_=true;}
    }
    void Attach(int n,int w) noexcept {
        auto& node=nodes_[n];auto& window=windows_[w];window.node=window.savedNode=n;window.previous=node.tail;window.next=-1;dirty_=true;
        if(node.tail>=0)windows_[node.tail].next=w;else node.head=w;
        node.tail=w;node.selected=w;if(node.owner<0)node.owner=w;Elect(n);
    }
    void Relink(int n) noexcept {for(int w=nodes_[n].head;w>=0;w=windows_[w].next)windows_[w].node=windows_[w].savedNode=n;}
    void RenameSavedReferences(int from,int to) noexcept {
        for(auto& window:windows_)if(window.node<0&&window.savedNode==from)window.savedNode=to;
    }
    void CollapseEmpty(int n) noexcept {
        if(!ValidNode(n)||!nodes_[n].used||nodes_[n].head>=0||nodes_[n].axis>=0||nodes_[n].central)return;
        dirty_=true;
        const auto parent=nodes_[n].parent;
        if(parent<0){nodes_[n]=Node{};return;}
        auto& p=nodes_[parent];const int sibling=p.first==n?p.second:p.first;
        RenameSavedReferences(n,parent);RenameSavedReferences(sibling,parent);
        const auto rect=p.rect;const int grand=p.parent;const auto rw=p.referenceWidth,rh=p.referenceHeight;
        p=nodes_[sibling];p.parent=grand;p.rect=rect;
        p.referenceWidth=rw;p.referenceHeight=rh;
        if(p.axis>=0){nodes_[p.first].parent=parent;nodes_[p.second].parent=parent;}else Relink(parent);
        nodes_[n]=Node{};nodes_[sibling]=Node{};
    }
    void Unlink(int w,bool inactive) noexcept {
        auto& window=windows_[w];const int n=window.node;
        if(n<0) {
            if(inactive)return;
            const int saved=window.savedNode;window.savedNode=-1;
            if(ValidNode(saved)) {
                for(const auto& other:windows_)if(other.savedNode==saved)return;
                CollapseEmpty(saved);
            }
            return;
        }
        auto& node=nodes_[n];window.floating=node.rect;dirty_=true;
        if(window.previous>=0)windows_[window.previous].next=window.next;else node.head=window.next;
        if(window.next>=0)windows_[window.next].previous=window.previous;else node.tail=window.previous;
        window.node=window.previous=window.next=-1;window.savedNode=inactive?n:-1;
        Elect(n);if(!inactive)CollapseEmpty(n);
    }
    void RestoreSavedReference(int w) noexcept {
        auto& window=windows_[w];int n=window.savedNode;
        if(!window.visible||window.node>=0||!ValidNode(n)||(window.flags&NoDocking))return;
        if(nodes_[n].used&&nodes_[n].axis>=0){window.savedNode=-1;return;}
        if(!nodes_[n].used){n=Allocate(n);if(n<0)return;nodes_[n].rect=window.floating;}
        Attach(n,w);
    }
    bool Measure(int n) noexcept {
        auto& node=nodes_[n];if(node.axis<0){Elect(n);return node.visible;}
        const bool a=Measure(node.first),b=Measure(node.second);node.visible=a||b;return node.visible;
    }
    void Place(int n,Rect rect) noexcept {
        auto& node=nodes_[n];node.rect=rect;if(node.axis<0)return;
        auto& a=nodes_[node.first];auto& b=nodes_[node.second];
        if(!a.visible){if(b.visible)Place(node.second,rect);return;}
        if(!b.visible){Place(node.first,rect);return;}
        const float extent=node.axis==0?rect.width:rect.height;
        const float available=std::max(0.0F,extent-separator_);
        const float minimum=std::trunc(std::min(available,32*separator_)*0.5F);
        const float first=std::clamp(std::trunc(available*node.ratio+0.5F),minimum,available-minimum);Rect ra=rect,rb=rect;
        if(node.axis==0){ra.width=first;rb.x+=first+separator_;rb.width=available-first;}
        else{ra.height=first;rb.y+=first+separator_;rb.height=available-first;}
        Place(node.first,ra);Place(node.second,rb);
    }
    int EnsureNode(int w) noexcept {
        if(windows_[w].node>=0)return windows_[w].node;
        Detach(w);
        const auto n=Allocate();if(n<0)return n;nodes_[n].rect=windows_[w].floating;Attach(n,w);return n;
    }
    bool Split(int target,int payload,Direction direction,Rect desired) noexcept {
        const int a=Allocate();if(a<0)return false;const int b=Allocate();if(b<0){nodes_[a]=Node{};return false;}
        auto old=nodes_[target];const bool start=direction==Direction::Left||direction==Direction::Up;
        const int source=start?a:b,inherit=start?b:a;
        nodes_[inherit]=old;nodes_[inherit].parent=target;
        RenameSavedReferences(target,inherit);
        if(old.axis>=0){nodes_[old.first].parent=inherit;nodes_[old.second].parent=inherit;}else Relink(inherit);
        auto& p=nodes_[target];p=Node{};p.used=true;p.rect=old.rect;p.parent=old.parent;p.owner=old.owner;
        p.first=a;p.second=b;p.axis=(direction==Direction::Left||direction==Direction::Right)?0:1;
        // DockNodeCalcSplitRects + DockNodeTreeSplit, pinned imgui.cpp:
        // use the payload's desired size up to half the available extent.
        const float extent=p.axis==0?p.rect.width:p.rect.height;
        const float available=std::max(0.0F,extent-separator_*2);
        const float wanted=p.axis==0?desired.width:desired.height;
        const float sourceSize=wanted>0&&wanted<=available*0.5F?wanted:std::trunc(available*0.5F);
        const float ratio=extent>0?sourceSize/extent:0.5F;
        // Preview uses ItemInnerSpacing.x=4; queued ratio divides by the
        // original extent. TreeSplit then truncates SizeRef using separator=2.
        const float actual=std::max(0.0F,extent-separator_);
        const float firstRef=std::trunc(actual*(start?ratio:1-ratio));
        p.ratio=actual>0?firstRef/actual:0.5F;
        nodes_[a].referenceWidth=nodes_[b].referenceWidth=old.rect.width;
        nodes_[a].referenceHeight=nodes_[b].referenceHeight=old.rect.height;
        if(p.axis==0){nodes_[a].referenceWidth=firstRef;nodes_[b].referenceWidth=actual-firstRef;}
        else{nodes_[a].referenceHeight=firstRef;nodes_[b].referenceHeight=actual-firstRef;}
        nodes_[source].parent=target;Attach(source,payload);return true;
    }
public:
    void Reset() noexcept {bool changed=dirty_;for(const auto& node:nodes_)changed|=node.used;*this=Model{};dirty_=changed;}
    bool TakeDirty() noexcept {const bool dirty=dirty_;dirty_=false;return dirty;}
    const auto& Nodes() const noexcept {return nodes_;}
    const Window& GetWindow(int w) const noexcept {return windows_[w];}
    const Node& GetNode(int n) const noexcept {return nodes_[n];}
    int Root(int n) const noexcept {
        for(int depth=0;ValidNode(n)&&nodes_[n].used&&depth<kNodes;++depth){if(nodes_[n].parent<0)return n;n=nodes_[n].parent;}
        return -1;
    }
    void BeginSync() noexcept {for(auto& w:windows_)w.seen=false;}
    void Sync(int w,std::uint64_t generation,std::uint32_t key,bool visible,std::uint32_t flags,Rect observed) noexcept {
        if(!ValidWindow(w))return;
        auto& state=windows_[w];
        if(state.exists&&state.key!=key){Detach(w);state=Window{};}
        state.exists=state.seen=true;state.generation=generation;state.key=key;state.visible=visible;state.flags=flags;
        if(state.node<0&&observed.width>0&&observed.height>0)state.floating=observed;
        if(flags&NoDocking)Detach(w);
    }
    void EndSync(float scale=1) noexcept {
        separator_=2*scale;
        for(int w=0;w<kWindows;++w)if(windows_[w].exists&&!windows_[w].seen){Detach(w);windows_[w]=Window{};}
        for(int w=0;w<kWindows;++w)if(windows_[w].exists&&!windows_[w].visible)Unlink(w,true);
        for(int w=0;w<kWindows;++w)if(windows_[w].exists)RestoreSavedReference(w);
        Layout();
    }
    void Observe(int w,Rect rect) noexcept {
        if(!ValidWindow(w)||!windows_[w].exists)return;
        if(windows_[w].node<0)windows_[w].floating=rect;
        else if(!Chrome(w)&&!SameRect(nodes_[windows_[w].node].rect,rect)){nodes_[windows_[w].node].rect=rect;dirty_=true;Layout();}
    }
    void Layout() noexcept {for(int n=0;n<kNodes;++n)if(nodes_[n].used&&nodes_[n].parent<0){Measure(n);Place(n,nodes_[n].rect);}}
    int NodeFor(int w) const noexcept {return ValidWindow(w)?windows_[w].node:-1;}
    bool Docked(int w) const noexcept {return w>=0&&w<kWindows&&windows_[w].node>=0;}
    bool Presented(int w) const noexcept {return ValidWindow(w)&&(!Docked(w)||nodes_[windows_[w].node].selected==w);}
    Rect Area(int w) const noexcept {return !ValidWindow(w)?Rect{}:Docked(w)?nodes_[windows_[w].node].rect:windows_[w].floating;}
    int Count(int n,bool visibleOnly=true) const noexcept {
        if(!ValidNode(n)||!nodes_[n].used)return 0;
        int count{};for(int w=nodes_[n].head;w>=0;w=windows_[w].next)if(!visibleOnly||windows_[w].visible)++count;return count;
    }
    bool Chrome(int w) const noexcept {return Docked(w)&&(nodes_[windows_[w].node].parent>=0||Count(windows_[w].node)>1);}
    void Select(int w) noexcept {if(Docked(w)&&windows_[w].visible&&nodes_[windows_[w].node].selected!=w){nodes_[windows_[w].node].selected=w;dirty_=true;}}
    void Reorder(int window,int before) noexcept {
        if(!ValidWindow(window)||!Docked(window)||before==window||before<-1||
            (before>=0&&(!ValidWindow(before)||windows_[before].node!=windows_[window].node)))return;
        auto& w=windows_[window];auto& node=nodes_[w.node];
        if((before<0&&node.tail==window)||w.next==before)return;
        if(w.previous>=0)windows_[w.previous].next=w.next;else node.head=w.next;
        if(w.next>=0)windows_[w.next].previous=w.previous;else node.tail=w.previous;
        const int previous=before<0?node.tail:windows_[before].previous;
        w.previous=previous;w.next=before;
        if(previous>=0)windows_[previous].next=window;else node.head=window;
        if(before>=0)windows_[before].previous=window;else node.tail=window;
        dirty_=true;
    }
    void Detach(int w) noexcept {
        if(!ValidWindow(w))return;
        Unlink(w,false);
    }
    bool Dock(int source,int target,Direction direction,bool outer=false) noexcept {
        if(source==target||!ValidWindow(source)||!ValidWindow(target)||!ValidDirection(direction)||!windows_[source].exists||!windows_[target].exists||
           ((windows_[source].flags|windows_[target].flags)&NoDocking))return false;
        if(Docked(source)&&Docked(target)&&Root(NodeFor(source))==Root(NodeFor(target)))return false;
        const auto desired=Area(source);int destination=EnsureNode(target);if(destination<0)return false;
        if(outer&&direction!=Direction::Center)destination=Root(destination);
        if(direction!=Direction::Center) {
            // Keep source attached until allocation succeeds, so capacity cannot
            // partially destroy a tree. External payloads never share this root.
            int available{};for(const auto& n:nodes_)available+=!n.used;if(available<2)return false;
            Detach(source);destination=NodeFor(target);if(outer)destination=Root(destination);
            if(!Split(destination,source,direction,desired))return false;
        } else {
            Detach(source);Attach(NodeFor(target),source);
        }
        Layout();return true;
    }
    bool DockTree(int tree,int target,Direction direction,bool outer=false) noexcept {
        if(!ValidNode(tree)||!nodes_[tree].used||nodes_[tree].parent>=0||!ValidWindow(target)||!ValidDirection(direction)||!windows_[target].exists||
           (windows_[target].flags&NoDocking)||(Docked(target)&&Root(NodeFor(target))==tree))return false;
        if(direction==Direction::Center) {
            if(nodes_[tree].axis>=0)return false;
            const int destination=EnsureNode(target);if(destination<0)return false;
            const int selected=nodes_[tree].selected;
            while(nodes_[tree].used&&nodes_[tree].head>=0){const int w=nodes_[tree].head;Detach(w);Attach(destination,w);}
            RenameSavedReferences(tree,destination);Select(selected);Layout();return true;
        }
        int destination=EnsureNode(target);if(destination<0)return false;if(outer)destination=Root(destination);
        const int inherit=Allocate();if(inherit<0)return false;
        const auto old=nodes_[destination];const auto desired=nodes_[tree].rect;
        nodes_[inherit]=old;nodes_[inherit].parent=destination;
        RenameSavedReferences(destination,inherit);
        if(old.axis>=0){nodes_[old.first].parent=inherit;nodes_[old.second].parent=inherit;}else Relink(inherit);
        const bool start=direction==Direction::Left||direction==Direction::Up;
        auto& p=nodes_[destination];p=Node{};p.used=true;p.parent=old.parent;p.rect=old.rect;p.owner=old.owner;
        p.first=start?tree:inherit;p.second=start?inherit:tree;p.axis=(direction==Direction::Left||direction==Direction::Right)?0:1;
        nodes_[tree].parent=destination;
        const float extent=p.axis==0?p.rect.width:p.rect.height,available=std::max(0.0F,extent-separator_*2);
        const float wanted=p.axis==0?desired.width:desired.height,part=wanted>0&&wanted<=available*0.5F?wanted:std::trunc(available*0.5F);
        const float queued=extent>0?part/extent:0.5F,actual=std::max(0.0F,extent-separator_);
        const float first=std::trunc(actual*(start?queued:1-queued));p.ratio=actual>0?first/actual:0.5F;
        nodes_[p.first].referenceWidth=nodes_[p.second].referenceWidth=p.rect.width;
        nodes_[p.first].referenceHeight=nodes_[p.second].referenceHeight=p.rect.height;
        if(p.axis==0){nodes_[p.first].referenceWidth=first;nodes_[p.second].referenceWidth=actual-first;}
        else{nodes_[p.first].referenceHeight=first;nodes_[p.second].referenceHeight=actual-first;}
        Layout();return true;
    }
    void Queue(const Preview& preview,int source,bool wholeTree=false) noexcept {
        if(!preview.allowed||!ValidWindow(source)||!ValidWindow(preview.target)||!ValidDirection(preview.direction)){queued_={};return;}
        queued_={source,preview.target,wholeTree&&Docked(source)?Root(NodeFor(source)):-1,preview.direction,preview.outer,
            windows_[source].generation,windows_[preview.target].generation};
    }
    void Commit() noexcept {
        const auto r=queued_;queued_={};if(!ValidWindow(r.source)||!ValidWindow(r.target)||windows_[r.source].generation!=r.sourceGeneration||windows_[r.target].generation!=r.targetGeneration)return;
        if(r.tree>=0){if(Docked(r.source)&&Root(NodeFor(r.source))==r.tree)static_cast<void>(DockTree(r.tree,r.target,r.direction,r.outer));}
        else static_cast<void>(Dock(r.source,r.target,r.direction,r.outer));
    }
    void MoveRoot(int n,float dx,float dy) noexcept {n=Root(n);if(n<0||!std::isfinite(dx)||!std::isfinite(dy)||(dx==0&&dy==0))return;nodes_[n].rect.x+=dx;nodes_[n].rect.y+=dy;dirty_=true;Layout();}
    void ResizeRoot(int n,float width,float height) noexcept {n=Root(n);if(n<0||!std::isfinite(width)||!std::isfinite(height))return;width=std::max(48.0F,width);height=std::max(48.0F,height);if(nodes_[n].rect.width==width&&nodes_[n].rect.height==height)return;nodes_[n].rect.width=width;nodes_[n].rect.height=height;dirty_=true;Layout();}
    Rect Splitter(int n) const noexcept {
        if(!ValidNode(n))return {};
        const auto& node=nodes_[n];if(!node.used||node.axis<0||!nodes_[node.first].visible||!nodes_[node.second].visible)return {};
        const auto& a=nodes_[node.first].rect;
        return node.axis==0?Rect{a.x+a.width,a.y,separator_,a.height}:Rect{a.x,a.y+a.height,a.width,separator_};
    }
    void ResizeSplit(int n,float coordinate,float minimum=32) noexcept {
        if(!ValidNode(n)||!nodes_[n].used||nodes_[n].axis<0||!std::isfinite(coordinate)||!std::isfinite(minimum)||minimum<0)return;
        auto& node=nodes_[n];const float start=node.axis==0?node.rect.x:node.rect.y;
        const float available=(node.axis==0?node.rect.width:node.rect.height)-separator_;
        if(available<=0)return;
        const float bound=std::min(minimum,available*0.5F);
        const float first=std::clamp(coordinate-start,bound,available-bound),ratio=first/available;
        auto& a=nodes_[node.first];auto& b=nodes_[node.second];
        if(node.ratio==ratio&&(node.axis==0?(a.referenceWidth==first&&b.referenceWidth==available-first):(a.referenceHeight==first&&b.referenceHeight==available-first)))return;
        node.ratio=ratio;dirty_=true;
        if(node.axis==0){a.referenceWidth=first;b.referenceWidth=available-first;}
        else{a.referenceHeight=first;b.referenceHeight=available-first;}Layout();
    }
    // Geometry/hit test from DockNodeCalcDropRectsAndTestMousePos. All inputs
    // are actual target-node coordinates, with default font/style scaled once.
    static Rect DropRect(Rect parent,Direction dir,float font,bool outer=false) noexcept {
        const float smaller=std::min(parent.width,parent.height);
        const float hs=std::min(font*1.5F,std::max(font*0.5F,smaller/8));
        const float w=std::trunc(hs*(outer?1.5F:1)),h=std::trunc(hs*(outer?0.8F:0.9F));
        const float ox=std::trunc(outer?parent.width*0.5F-h:w*2.4F),oy=std::trunc(outer?parent.height*0.5F-h:w*2.4F);
        const float cx=std::trunc(parent.x+parent.width*0.5F),cy=std::trunc(parent.y+parent.height*0.5F);
        if(dir==Direction::Center)return {cx-w,cy-w,w*2,w*2};
        if(dir==Direction::Left)return {cx-ox-h,cy-w,h*2,w*2};
        if(dir==Direction::Right)return {cx+ox-h,cy-w,h*2,w*2};
        if(dir==Direction::Up)return {cx-w,cy-oy-h,w*2,h*2};
        return {cx-w,cy+oy-h,w*2,h*2};
    }
    static Direction DropDirection(Rect parent,float x,float y,float font,bool outer=false) noexcept {
        const float hs=std::trunc(std::min(font*1.5F,std::max(font*0.5F,std::min(parent.width,parent.height)/8)));
        const float dx=x-std::trunc(parent.x+parent.width*0.5F),dy=y-std::trunc(parent.y+parent.height*0.5F),d2=dx*dx+dy*dy;
        if(!outer&&d2<hs*hs*1.4F*1.4F)return Direction::Center;
        if(!outer&&d2<hs*hs*2.6F*2.6F)return std::fabs(dx)>std::fabs(dy)?(dx>0?Direction::Right:Direction::Left):(dy>0?Direction::Down:Direction::Up);
        for(int d=outer?0:-1;d<4;++d){const auto dir=static_cast<Direction>(d);auto box=DropRect(parent,dir,font,outer);
            const float expand=outer?0:std::trunc(hs*0.3F);box.x-=expand;box.y-=expand;box.width+=2*expand;box.height+=2*expand;
            if(box.Contains(x,y))return dir;}
        return Direction::None;
    }
    Preview Target(int source,int target,float x,float y,float font,float titleHeight,bool shift=false) const noexcept {
        Preview p;if(!ValidWindow(source)||!ValidWindow(target)||source==target||shift||!std::isfinite(x)||!std::isfinite(y)||!std::isfinite(font)||font<=0)return p;
        const auto& a=windows_[source];const auto& b=windows_[target];
        if(!a.visible||!b.visible||((a.flags|b.flags)&NoDocking)||(b.flags&NoMouse))return p;
        if(Docked(source)&&Docked(target)&&Root(NodeFor(source))==Root(NodeFor(target)))return p;
        p.target=target;p.node=b.node;Rect box=Area(target);p.direction=DropDirection(box,x,y,font);
        if(b.node>=0&&nodes_[b.node].parent>=0){const auto root=nodes_[Root(b.node)].rect;const auto dir=DropDirection(root,x,y,font,true);if(dir!=Direction::None){p.direction=dir;p.outer=true;box=root;}}
        if(!box.Contains(x,y))return {};
        if(p.direction==Direction::None&&y<box.y+titleHeight)p.direction=Direction::Center;
        p.allowed=p.direction!=Direction::None;p.future=box;
        if(p.allowed&&p.direction!=Direction::Center){const auto size=Area(source);const bool horizontal=p.direction==Direction::Left||p.direction==Direction::Right;
            const float avail=(horizontal?box.width:box.height)-separator_*2,wanted=horizontal?size.width:size.height;
            const float part=wanted>0&&wanted<=avail*0.5F?wanted:std::trunc(avail*0.5F);
            if(horizontal){p.future.width=part;if(p.direction==Direction::Right)p.future.x+=box.width-part;}
            else{p.future.height=part;if(p.direction==Direction::Down)p.future.y+=box.height-part;}}
        return p;
    }
    static bool UndockThreshold(Rect tab,float px,float py,float dx,float font) noexcept {
        const float thresholdY=font*1.5F+std::clamp((std::fabs(dx)-font*2)*0.2F,0.0F,font*4);
        const float edgeY=std::max(tab.y-py,py-tab.y-tab.height);
        const float edgeX=std::max(tab.x-px,px-tab.x-tab.width);
        return edgeY>=thresholdY||edgeX>font*2.2F;
    }
    template<class TabId>
    bool WriteIni(char* buffer,std::size_t capacity,std::size_t& used,TabId tabId) const noexcept {
        used=0;if(!buffer||!capacity)return false;bool ok=true;
        const auto integer=[](float value){return static_cast<int>(std::clamp(std::trunc(value),-32768.0F,32767.0F));};
        const auto append=[&](const char* format,auto... args){if(!ok)return;const int size=std::snprintf(buffer+used,capacity-used,format,args...);
            if(size<0||static_cast<std::size_t>(size)>=capacity-used){ok=false;return;}used+=static_cast<std::size_t>(size);};
        // Pre-order, as DockSettingsHandler_DockNodeToSettings/WriteAll. No
        // window->DockId is fabricated: the pinned custom window writer omits it.
        std::array<int,kNodes> stack{};std::size_t count{};
        for(int root=0;root<kNodes;++root)if(nodes_[root].used&&nodes_[root].parent<0) {
            stack[count++]=root;
            while(count) {
                const int n=stack[--count];const auto& node=nodes_[n];
                if(!std::isfinite(node.rect.x)||!std::isfinite(node.rect.y)||!std::isfinite(node.rect.width)||!std::isfinite(node.rect.height))return false;
                append("DockNode ID=0x%08X",static_cast<unsigned>(n+1));
                if(node.parent>=0)append(" Parent=0x%08X SizeRef=%d,%d",static_cast<unsigned>(node.parent+1),integer(node.referenceWidth),integer(node.referenceHeight));
                else append(" Pos=%d,%d Size=%d,%d",integer(node.rect.x),integer(node.rect.y),integer(node.rect.width),integer(node.rect.height));
                if(node.axis>=0)append(" Split=%c",node.axis==0?'X':'Y');
                if(node.central)append("%s"," CentralNode=1");
                if(node.selected>=0)append(" Selected=0x%08X",static_cast<unsigned>(tabId(windows_[node.selected].key)));
                append("%s","\n");if(node.axis>=0){stack[count++]=node.second;stack[count++]=node.first;}
            }
        }
        return ok;
    }
};
} // namespace isaac::runtime::imgui_docking
