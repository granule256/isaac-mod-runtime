#pragma once
// Included inside the retained API's private namespace after its drawing
// primitives. The node model itself has no dependency on this adapter or Lua.
namespace docking_ui {
using imgui_docking::Rect;
using imgui_docking::Direction;
imgui_docking::Preview preview;
int splitDrag=-1,menu=-1;
Rect grabbedTab{};
float grabX{},grabY{},splitOffset{},startWidth{},startHeight{};
void Reset() noexcept {preview={};splitDrag=menu=-1;grabbedTab={};}
int Owner(int node) noexcept {
    const auto& n=g_docking.GetNode(node);
    if(ValidElement(n.owner))return n.owner;
    if(n.selected>=0)return n.selected;
    return n.axis>=0?Owner(n.first):-1;
}
template<class Visit>
void Tabs(int node,float scale,Visit visit) {
    const auto& n=g_docking.GetNode(node);if(n.axis>=0||!n.visible)return;
    const auto count=g_docking.Count(node);if(!count)return;
    float total{};
    for(int w=n.head;w>=0;w=g_docking.GetWindow(w).next)if(g_docking.GetWindow(w).visible)
        total+=std::max(48*scale,TextExtent(g_elements[static_cast<std::size_t>(w)].label.c_str(),scale*kNormalScale)+32*scale);
    const float available=std::max(0.0F,n.rect.width-48*scale);
    const float factor=total>available&&total>0?available/total:1;
    float x=n.rect.x+24*scale;
    for(int w=n.head;w>=0;w=g_docking.GetWindow(w).next)if(g_docking.GetWindow(w).visible) {
        const float width=std::max(48*scale,TextExtent(g_elements[static_cast<std::size_t>(w)].label.c_str(),scale*kNormalScale)+32*scale)*factor;
        visit(w,Rect{x,n.rect.y,width,44*scale});x+=width;
    }
}
void Adopt(int w,Rect area) noexcept {
    auto& e=g_elements[static_cast<std::size_t>(w)];e.windowX=area.x;e.windowY=area.y;e.width=area.width;e.height=area.height;
    e.positionSet=e.sizeRequested=true;if(g_docking.Chrome(w))e.collapsed=false;e.autoFitFrames=0;
}
void Sync(float scale,bool commit=true) noexcept {
    g_docking.BeginSync();
    for(std::size_t i=0;i<g_elementCount;++i) {
        const auto& e=g_elements[i];if(!e.active||e.kind!=ElementKind::Window||e.parent>=0)continue;
        const auto& area=e.lastArea;
        const bool before=g_docking.Docked(static_cast<int>(i));
        g_docking.Sync(static_cast<int>(i),e.generation,e.settingsKey,e.visible&&(g_visible||e.pinned),e.windowFlags,{area.x,area.y,area.width,area.height});
        if(before&&!g_docking.Docked(static_cast<int>(i)))Adopt(static_cast<int>(i),g_docking.Area(static_cast<int>(i)));
    }
    g_docking.EndSync(scale);if(commit)g_docking.Commit();g_docking.Layout();
}
// A floating dock host has one display layer even when its leaves contain
// windows with different historical focus orders. Cache that layer once per pass.
std::array<std::uint64_t,imgui_docking::Model::kNodes> hostOrder{};
std::array<int,kMaxElements> hostRoot{};
std::array<bool,imgui_docking::Model::kNodes> paintedHost{};
bool ValidNode(int n) noexcept {return n>=0&&n<imgui_docking::Model::kNodes;}
void RefreshOrder() noexcept {
    hostOrder.fill(0);hostRoot.fill(-1);paintedHost.fill(false);
    for(std::size_t i=0;i<g_elementCount&&i<g_elements.size();++i) {
        const auto& e=g_elements[i];
        if(!e.active||e.kind!=ElementKind::Window||e.parent>=0||!e.visible||(!g_visible&&!e.pinned))continue;
        const int root=g_docking.Root(g_docking.NodeFor(static_cast<int>(i)));
        if(!ValidNode(root))continue;
        hostRoot[i]=root;
        hostOrder[static_cast<std::size_t>(root)]=std::max(hostOrder[static_cast<std::size_t>(root)],e.focusOrder);
    }
}
std::uint64_t Order(std::size_t w) noexcept {
    if(w>=g_elements.size())return 0;
    const int root=hostRoot[w];
    return ValidNode(root)?hostOrder[static_cast<std::size_t>(root)]:g_elements[w].focusOrder;
}
int FrontWindow(float x,float y) noexcept {
    int hit=-1;std::uint64_t order{};
    for(std::size_t i=0;i<g_elementCount&&i<g_elements.size();++i) {
        const auto& e=g_elements[i];
        if(!e.active||e.kind!=ElementKind::Window||e.parent>=0||!e.visible||(!g_visible&&!e.pinned)||
           !g_docking.Presented(static_cast<int>(i))||(WindowBits(static_cast<int>(i))&NoMouseInputs))continue;
        const auto& area=e.lastArea;
        const int root=hostRoot[i];
        const auto box=ValidNode(root)?g_docking.GetNode(root).rect:Rect{area.x,area.y,area.width,area.height};
        if(!box.Contains(x,y))continue;
        const auto layer=Order(i);
        if(hit<0||layer>order||(layer==order&&Rect{area.x,area.y,area.width,area.height}.Contains(x,y))) {
            hit=static_cast<int>(i);order=layer;
        }
    }
    return hit;
}
void Input(float scale,bool released) {
    preview={};const float px=g_framePointer.x,py=g_framePointer.y;
    const bool insideCanvas=Rect{g_screenViewport.x,g_screenViewport.y,g_screenViewport.width,g_screenViewport.height}.Contains(px,py);
    if(g_pointerEdge&&g_framePointer.valid&&insideCanvas) {
        const int front=FrontWindow(px,py);
        const int hitRoot=ValidElement(front)?hostRoot[static_cast<std::size_t>(front)]:-1;
        for(int n=0;n<imgui_docking::Model::kNodes;++n) {
            const auto& node=g_docking.GetNode(n);if(!node.used||!node.visible||node.parent>=0||n!=hitRoot)continue;
            const int owner=Owner(n);if(!ValidElement(owner)||(node.axis<0&&!g_docking.Chrome(owner)))continue;
            if(Rect{node.rect.x+node.rect.width-10*scale,node.rect.y+node.rect.height-10*scale,10*scale,10*scale}.Contains(px,py)) {
                g_pointerDrag=owner;g_dragMode=5;g_dragX=px;g_dragY=py;startWidth=node.rect.width;startHeight=node.rect.height;FocusWindow(owner);break;
            }
        }
        // Node splitters are submitted by the floating host before its windows.
        for(int n=0;n<imgui_docking::Model::kNodes&&g_dragMode!=5;++n) {
            const auto& node=g_docking.GetNode(n);if(!node.used||!node.visible||node.axis<0||g_docking.Root(n)!=hitRoot)continue;
            auto box=g_docking.Splitter(n);box.x-=2*scale;box.y-=2*scale;box.width+=4*scale;box.height+=4*scale;
            if(box.Contains(px,py)){splitDrag=n;const auto edge=g_docking.Splitter(n);splitOffset=node.axis==0?px-edge.x:py-edge.y;break;}
        }
        for(int n=0;n<imgui_docking::Model::kNodes&&splitDrag<0&&g_dragMode!=5;++n) {
            const auto& node=g_docking.GetNode(n);if(!node.used||!node.visible||node.axis>=0||node.selected<0||!g_docking.Chrome(node.selected)||g_docking.Root(n)!=hitRoot)continue;
            if(!node.rect.Contains(px,py)||py>=node.rect.y+44*scale)continue;
            const int active=node.selected;if(g_docking.GetWindow(active).flags&imgui_docking::Model::NoMouse)continue;
            if(Rect{node.rect.x,node.rect.y,24*scale,44*scale}.Contains(px,py)){menu=menu==n?-1:n;break;}
            if(Rect{node.rect.x+node.rect.width-24*scale,node.rect.y,24*scale,44*scale}.Contains(px,py)) {
                static_cast<void>(FlushRepentogonImGuiSettings());g_elements[static_cast<std::size_t>(active)].visible=false;RefreshWindowVisibility();break;
            }
            bool tabHit=false;
            Tabs(n,scale,[&](int w,Rect box){if(!box.Contains(px,py))return;
                if(box.width>=28*scale&&px>=box.x+box.width-16*scale) {
                    tabHit=true;static_cast<void>(FlushRepentogonImGuiSettings());g_elements[static_cast<std::size_t>(w)].visible=false;RefreshWindowVisibility();return;
                }
                tabHit=true;g_docking.Select(w);FocusWindow(w);
                if(!(g_docking.GetWindow(w).flags&imgui_docking::Model::NoMove)) {
                    g_pointerDrag=w;g_dragMode=3;grabbedTab=box;grabX=px;grabY=py;
                }
            });
            if(!tabHit&&!(g_docking.GetWindow(active).flags&imgui_docking::Model::NoMove)) {
                g_pointerDrag=active;g_dragMode=4;g_dragX=px;g_dragY=py;FocusWindow(active);
            }
            break;
        }
        if(menu>=0&&g_docking.Root(menu)==hitRoot) {
            const auto& n=g_docking.GetNode(menu);float y=n.rect.y+44*scale;
            for(int w=n.head;w>=0;w=g_docking.GetWindow(w).next)if(g_docking.GetWindow(w).visible) {
                if(Rect{n.rect.x,y,std::min(240*scale,n.rect.width),24*scale}.Contains(px,py)){g_docking.Select(w);FocusWindow(w);menu=-1;break;}y+=24*scale;
            }
        }
    }
    if(splitDrag>=0&&g_pointerHeld) {
        const auto& node=g_docking.GetNode(splitDrag);g_docking.ResizeSplit(splitDrag,(node.axis==0?px:py)-splitOffset,32*scale);
    }
    if(ValidElement(g_pointerDrag)&&g_pointerHeld) {
        bool undock=false;
        if(g_dragMode==3&&g_docking.Docked(g_pointerDrag)) {
            const int node=g_docking.NodeFor(g_pointerDrag);Rect current=grabbedTab;int before=-2;
            Tabs(node,scale,[&](int w,Rect box){if(w==g_pointerDrag)current=box;});
            const auto& tab=g_docking.GetWindow(g_pointerDrag);
            const bool edge=(px<current.x&&tab.previous<0)||(px>current.x+current.width&&tab.next<0);
            const bool vertical=imgui_docking::Model::UndockThreshold(current,current.x+current.width*0.5F,py,px-grabX,13*scale);
            undock=vertical||(edge&&imgui_docking::Model::UndockThreshold(current,px,py,px-grabX,13*scale));
            if(!undock&&py>=current.y&&py<current.y+current.height) {
                Tabs(node,scale,[&](int w,Rect box){
                    if(w==g_pointerDrag||!box.Contains(px,py))return;
                    if(px<current.x&&px<box.x+box.width*0.5F)before=w;
                    else if(px>current.x+current.width&&px>=box.x+box.width*0.5F)before=g_docking.GetWindow(w).next;
                });
                if(before>=-1)g_docking.Reorder(g_pointerDrag,before);
            }
        }
        if(g_dragMode==3&&g_docking.Docked(g_pointerDrag)&&undock) {
            const auto docked=g_docking.Area(g_pointerDrag);g_docking.Detach(g_pointerDrag);
            auto area=docked;area.x=px-std::min(grabX-docked.x,docked.width*0.5F);area.y=py-std::min(grabY-docked.y,22*scale);
            Adopt(g_pointerDrag,area);g_docking.Observe(g_pointerDrag,area);g_dragX=px;g_dragY=py;g_dragMode=1;
        } else if(g_dragMode==4&&g_docking.Docked(g_pointerDrag)) {
            g_docking.MoveRoot(g_docking.NodeFor(g_pointerDrag),px-g_dragX,py-g_dragY);g_dragX=px;g_dragY=py;
        } else if(g_dragMode==5&&g_docking.Docked(g_pointerDrag)) {
            g_docking.ResizeRoot(g_docking.NodeFor(g_pointerDrag),startWidth+px-g_dragX,startHeight+py-g_dragY);
        }
    }
    if(ValidElement(g_pointerDrag)&&(g_dragMode==1||g_dragMode==4)&&g_framePointer.valid&&insideCanvas) {
        const int source=g_pointerDrag;std::uint64_t order{};
        for(std::size_t i=0;i<g_elementCount;++i) {
            const auto& e=g_elements[i];if(!e.active||e.kind!=ElementKind::Window||e.parent>=0||!e.visible||
                (!g_visible&&!e.pinned)||!g_docking.Presented(static_cast<int>(i)))continue;
            const auto candidate=g_docking.Target(source,static_cast<int>(i),px,py,13*scale,44*scale,g_dockShift);
            if(candidate.target>=0&&(preview.target<0||e.focusOrder>=order)){preview=candidate;order=e.focusOrder;}
        }
        if(g_dragMode==4&&g_docking.Docked(source)&&g_docking.GetNode(g_docking.Root(g_docking.NodeFor(source))).axis>=0&&preview.direction==Direction::Center)preview.allowed=false;
        if(released&&preview.allowed)g_docking.Queue(preview,source,g_dragMode==4);
    }
    if(released){splitDrag=-1;g_pointerDrag=-1;g_dragMode=0;}
    g_docking.Layout();
}
void Text(const ImGuiDrawHooks& hooks,int owner,const char* text,float x,float y,float scale) {
    const auto color=GraphicColor(owner,color_slot::Text,{1,1,1,1});
    if(hooks.drawText)hooks.drawText(hooks.user,text,x,y,scale*kNormalScale,color.data());else DrawNativeText(text,x,y,scale*kNormalScale,color.data());
}
void DrawNode(int n,const ImGuiViewport& viewport,const ImGuiDrawHooks& hooks,float scale) {
    do {
        const auto& node=g_docking.GetNode(n);if(!node.used||!node.visible)continue;const int owner=Owner(n);
        if(node.axis>=0) {
            const auto box=g_docking.Splitter(n);if(box.width<=0||box.height<=0)continue;
            const bool hovered=box.Contains(g_framePointer.x,g_framePointer.y);
            const auto slot=splitDrag==n?color_slot::ResizeGripActive:hovered?color_slot::ResizeGripHovered:color_slot::Border;
            GraphicRect(viewport,box.x,box.y,box.width,box.height,GraphicColor(owner,slot,{0.35F,0.35F,0.35F,1}));continue;
        }
        // The real consumer is an empty visible central dock node. Default Lua
        // floating docking cannot create one; do not draw it behind ordinary tabs.
        if(node.central&&node.head<0) {
            GraphicRect(viewport,node.rect.x,node.rect.y,node.rect.width,node.rect.height,GraphicColor(owner,color_slot::DockingEmptyBg,{0.2F,0.2F,0.2F,1}));continue;
        }
        if(node.selected<0||!g_docking.Chrome(node.selected))continue;
        GraphicRect(viewport,node.rect.x,node.rect.y,node.rect.width,44*scale,GraphicColor(node.selected,color_slot::TitleBgActive,{0.08F,0.08F,0.08F,1}));
        Tabs(n,scale,[&](int w,Rect box){
            const bool selected=w==node.selected,hovered=box.Contains(g_framePointer.x,g_framePointer.y);
            const bool focused=g_focusedRenderWindow>=0&&g_docking.Docked(g_focusedRenderWindow)&&g_docking.Root(g_docking.NodeFor(g_focusedRenderWindow))==g_docking.Root(n);
            const int slot=hovered?color_slot::TabHovered:selected?(focused?color_slot::TabSelected:color_slot::TabDimmedSelected):(focused?color_slot::Tab:color_slot::TabDimmed);
            GraphicRect(viewport,box.x,box.y,box.width,box.height,GraphicColor(w,slot,selected?std::array<float,4>{0.2F,0.3F,0.45F,1}:std::array<float,4>{0.1F,0.15F,0.2F,1}));
            if(selected)GraphicRect(viewport,box.x,box.y,box.width,2*scale,GraphicColor(w,focused?color_slot::TabSelectedOverline:color_slot::TabDimmedSelectedOverline,{0,0,0,0}));
            const bool close=(selected||hovered)&&box.width>=28*scale;
            char label[kLineBytes]{};CopyPixelClipped(g_elements[static_cast<std::size_t>(w)].label,box.width-(close?24:8)*scale,scale*kNormalScale,label,sizeof(label));Text(hooks,w,label,box.x+4*scale,box.y+12*scale,scale);
            if(close)Text(hooks,w,"x",box.x+box.width-14*scale,box.y+12*scale,scale);
        });
        Text(hooks,owner,menu==n?"^":"v",node.rect.x+6*scale,node.rect.y+12*scale,scale);
        Text(hooks,node.selected,"x",node.rect.x+node.rect.width-18*scale,node.rect.y+12*scale,scale);
        if(menu==n) {
            const float width=std::min(240*scale,node.rect.width);float y=node.rect.y+44*scale;
            for(int w=node.head;w>=0;w=g_docking.GetWindow(w).next)if(g_docking.GetWindow(w).visible) {
                GraphicRect(viewport,node.rect.x,y,width,24*scale,GraphicColor(w,color_slot::PopupBg,{0.08F,0.08F,0.08F,1}));Text(hooks,w,g_elements[static_cast<std::size_t>(w)].label.c_str(),node.rect.x+4*scale,y+3*scale,scale);y+=24*scale;
            }
        }
    } while(false);
}
void DrawWindow(int w,const ImGuiViewport& viewport,const ImGuiDrawHooks& hooks,float scale) {
    if(!ValidElement(w)||!g_docking.Chrome(w))return;
    const int leaf=g_docking.NodeFor(w),root=g_docking.Root(leaf);
    if(!ValidNode(root))return;
    const auto slot=static_cast<std::size_t>(root);
    if(!paintedHost[slot]) {
        paintedHost[slot]=true;
        // Walk this host once; splitters belong to the same display layer as
        // its panes, below every subsequently submitted floating host/window.
        std::array<int,imgui_docking::Model::kNodes> pending{};std::size_t count=1;pending[0]=root;
        while(count) {
            const int n=pending[--count];if(!ValidNode(n))continue;
            const auto& node=g_docking.GetNode(n);
            if(node.axis<0)continue;
            DrawNode(n,viewport,hooks,scale);
            if(count+2<=pending.size()){pending[count++]=node.first;pending[count++]=node.second;}
        }
    }
    if(ValidNode(leaf))DrawNode(leaf,viewport,hooks,scale);
}
void DrawPreview(const ImGuiViewport& viewport,const ImGuiDrawHooks& hooks,float scale) {
    static_cast<void>(hooks);
    if(preview.target>=0&&g_pointerHeld) {
        const auto target=g_docking.Area(preview.target);const auto owner=preview.target;
        auto color=GraphicColor(owner,color_slot::DockingPreview,{0.26F,0.59F,0.98F,0.7F});
        if(preview.allowed) {
            auto area=preview.future;if(preview.direction==Direction::Center){area.y+=44*scale;area.height=std::max(0.0F,area.height-44*scale);}
            auto fill=color;fill[3]*=0.4F;GraphicRect(viewport,area.x,area.y,area.width,area.height,fill);
        }
        for(int d=-1;d<4;++d) {
            const auto direction=static_cast<Direction>(d);const auto box=imgui_docking::Model::DropRect(target,direction,13*scale);
            auto fill=color;fill[3]*=preview.direction==direction?1:0.7F;GraphicRect(viewport,box.x,box.y,box.width,box.height,fill);
        }
        if(g_docking.Docked(owner)&&g_docking.GetNode(g_docking.NodeFor(owner)).parent>=0) {
            const auto root=g_docking.GetNode(g_docking.Root(g_docking.NodeFor(owner))).rect;
            for(int d=0;d<4;++d){const auto dir=static_cast<Direction>(d);const auto box=imgui_docking::Model::DropRect(root,dir,13*scale,true);auto fill=color;fill[3]*=preview.outer&&preview.direction==dir?1:0.7F;GraphicRect(viewport,box.x,box.y,box.width,box.height,fill);}
        }
    }
}
} // namespace docking_ui
