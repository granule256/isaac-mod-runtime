"""Independent topology, layout and lifecycle contracts for bounded dock nodes."""
from pathlib import Path
import subprocess,tempfile,unittest
ROOT=Path(__file__).resolve().parents[1]
DRIVER=r'''
#include "interfaces/lua/repentogon_imgui_docking.hpp"
#include <cassert>
#include <climits>
using namespace isaac::runtime::imgui_docking;
static void Valid(const Model& m){
 std::array<unsigned,Model::kWindows> membership{};
 for(int n=0;n<Model::kNodes;++n){const auto& node=m.GetNode(n);if(!node.used)continue;
  if(node.parent>=0){const auto& parent=m.GetNode(node.parent);assert(parent.used&&(parent.first==n||parent.second==n));}
  unsigned depth{};for(int p=n;p>=0;p=m.GetNode(p).parent)assert(++depth<=Model::kNodes);
  if(node.axis>=0){assert(node.first>=0&&node.second>=0&&node.first!=node.second);assert(m.GetNode(node.first).used&&m.GetNode(node.second).used);assert(m.GetNode(node.first).parent==n&&m.GetNode(node.second).parent==n);assert(node.head<0);}
  int previous=-1;unsigned count{};for(int w=node.head;w>=0;w=m.GetWindow(w).next){assert(w<Model::kWindows&&++count<=Model::kWindows);assert(++membership[w]==1);const auto& state=m.GetWindow(w);assert(state.exists&&state.node==n&&state.previous==previous);previous=w;}assert(previous==node.tail);
  if(node.selected>=0)assert(m.GetWindow(node.selected).node==n&&m.GetWindow(node.selected).visible);
 }
 for(int w=0;w<Model::kWindows;++w)assert(membership[w]==static_cast<unsigned>(m.Docked(w)));
}
static void Setup(Model& m){m.BeginSync();for(int w=0;w<6;++w)m.Sync(w,1,static_cast<unsigned>(w+1),true,0,{w==0?20.0F:350.0F,20,w==0?220.0F:300.0F,300});m.EndSync();}
int main(){
 Model m;Setup(m);auto preview=m.Target(0,1,500,170,13,44);assert(preview.allowed&&preview.direction==Direction::Center);m.Queue(preview,0);assert(!m.Docked(0));m.Commit();assert(m.NodeFor(0)==m.NodeFor(1)&&m.Presented(0)&&!m.Presented(1));Valid(m);
 for(const int invalid:{-1,Model::kWindows,INT_MAX}) {
  assert(m.Target(0,invalid,500,170,13,44).target<0);assert(m.Target(invalid,0,500,170,13,44).target<0);
  assert(!m.Dock(0,invalid,Direction::Center)&&!m.Dock(invalid,0,Direction::Left));
  m.Sync(invalid,1,1,true,0,{0,0,100,100});m.Observe(invalid,{0,0,1,1});m.Detach(invalid);m.Select(invalid);
  auto bad=preview;bad.target=invalid;m.Queue(bad,0);m.Commit();Valid(m);
 }
 m.Select(1);assert(m.Presented(1)&&!m.Presented(0));m.Detach(1);assert(!m.Docked(1)&&m.Presented(0));Valid(m);
 m.Reset();Setup(m);assert(m.Dock(0,1,Direction::Left));assert(m.Area(0).x==350&&m.Area(0).width==147&&m.Area(1).x==499&&m.Area(1).width==151);Valid(m);
 const auto root=m.Root(m.NodeFor(0));m.ResizeSplit(root,517);assert(m.Area(0).width==167&&m.Area(1).width==131);Valid(m);
 assert(m.Dock(2,0,Direction::Down));Valid(m);m.Detach(2);Valid(m);m.Detach(0);assert(m.Area(1).width==300&&m.Area(1).x==350);Valid(m);
 m.Reset();Setup(m);assert(m.Dock(0,1,Direction::Center));assert(m.DockTree(m.Root(m.NodeFor(0)),2,Direction::Center));assert(m.NodeFor(0)==m.NodeFor(1)&&m.NodeFor(1)==m.NodeFor(2));Valid(m);
 const auto tree=m.Root(m.NodeFor(0));assert(m.DockTree(tree,3,Direction::Right));Valid(m);assert(m.Root(m.NodeFor(0))==m.Root(m.NodeFor(3)));
 // NoDocking updates detach; disappearance and slot reuse cannot retain links.
 m.BeginSync();m.Sync(0,2,1,true,Model::NoDocking,m.Area(0));m.Sync(1,2,2,false,0,m.Area(1));m.EndSync();assert(!m.Docked(0)&&!m.GetWindow(3).exists);Valid(m);
 m.Reset();Setup(m);preview=m.Target(0,1,500,170,13,44);m.Queue(preview,0);m.BeginSync();m.Sync(0,9,999,true,0,{0,0,100,100});m.Sync(1,1,2,true,0,{350,20,300,300});m.EndSync();m.Commit();assert(!m.Docked(0));Valid(m);
 // Fixed-seed lifetime stress: this checks topology/ownership invariants rather
 // than reproducing the docking algorithm's calculations.
 m.Reset();std::uint32_t rng=7;
 for(unsigned pass=0;pass<2500;++pass){rng=rng*1664525U+1013904223U;const int a=static_cast<int>((rng>>8)%Model::kWindows);rng=rng*1664525U+1013904223U;const int b=static_cast<int>((rng>>8)%Model::kWindows);
  if(pass%11==0){m.BeginSync();for(int w=0;w<Model::kWindows;++w)m.Sync(w,pass/100+1,static_cast<unsigned>(w+1),w%7!=static_cast<int>(pass%7),w==a?Model::NoDocking:0,{0,0,800,600});m.EndSync();}
  else if(pass%5==0)m.Detach(a);else static_cast<void>(m.Dock(a,b,static_cast<Direction>(static_cast<int>(pass%5)-1),pass%3==0));Valid(m);
 }
}
'''
class ImGuiDockingModelTests(unittest.TestCase):
 def run_model(self,body):
  with tempfile.TemporaryDirectory() as d:
   source=Path(d)/'test.cpp';source.write_text(DRIVER.split('int main(){',1)[0]+body);binary=Path(d)/'test'
   r=subprocess.run(['c++','-std=c++20','-O2','-Wall','-Wextra','-Werror','-fsanitize=undefined,bounds','-fno-sanitize-recover=all','-I',str(ROOT/'src'),str(source),'-o',str(binary)],capture_output=True,text=True);self.assertEqual(r.returncode,0,r.stdout+r.stderr)
   r=subprocess.run([str(binary)],capture_output=True,text=True);self.assertEqual(r.returncode,0,r.stdout+r.stderr)
 def test_dirty_reorder_and_quiescent_sync(self):
  self.run_model(r'''
int main(){
 Model m;Setup(m);assert(!m.TakeDirty());
 assert(m.Dock(0,1,Direction::Center));assert(m.TakeDirty()&&!m.TakeDirty());
 m.Select(0);assert(!m.TakeDirty());m.Select(1);assert(m.TakeDirty()&&!m.TakeDirty());
 assert(m.Dock(2,1,Direction::Center));m.Select(0);assert(m.TakeDirty());
 const int n=m.NodeFor(0);m.Reorder(2,1);
 assert(m.GetNode(n).head==2&&m.GetWindow(2).next==1&&m.GetWindow(1).next==0&&m.GetNode(n).tail==0);
 assert(m.Presented(0)&&m.TakeDirty()&&!m.TakeDirty());Valid(m);
 m.Reorder(2,1);assert(!m.TakeDirty());m.Reorder(2,-1);
 assert(m.GetNode(n).head==1&&m.GetNode(n).tail==2&&m.Presented(0)&&m.TakeDirty());
 m.Reorder(2,-1);m.Reorder(0,0);m.Reorder(0,-2);assert(!m.TakeDirty());
 for(int invalid:{-1,Model::kWindows,INT_MAX}){m.Reorder(invalid,0);if(invalid!=-1)m.Reorder(0,invalid);m.Select(invalid);m.Detach(invalid);}
 assert(!m.TakeDirty());
 for(unsigned frame=0;frame<8;++frame){
  m.BeginSync();for(int w=0;w<6;++w)m.Sync(w,frame+2,static_cast<unsigned>(w+1),true,0,m.Area(w));m.EndSync();m.Layout();
  for(int w=0;w<6;++w)m.Observe(w,m.Area(w));assert(!m.TakeDirty());Valid(m);
 }
 m.MoveRoot(n,0,0);auto rect=m.GetNode(m.Root(n)).rect;m.ResizeRoot(n,rect.width,rect.height);assert(!m.TakeDirty());
 m.MoveRoot(n,8,6);assert(m.TakeDirty());m.ResizeRoot(n,rect.width+20,rect.height+30);assert(m.TakeDirty());
 assert(m.Dock(3,4,Direction::Left));assert(m.TakeDirty());const auto split=m.Root(m.NodeFor(3));
 const auto divider=m.Splitter(split);m.ResizeSplit(split,divider.x);assert(!m.TakeDirty());
 m.ResizeSplit(split,divider.x+5);assert(m.TakeDirty());m.ResizeSplit(split,divider.x+5);assert(!m.TakeDirty());
 m.Reorder(0,3);assert(!m.TakeDirty());m.Detach(0);assert(m.TakeDirty());m.Detach(0);assert(!m.TakeDirty());Valid(m);
}
''')
 def test_center_tree_keeps_payload_selection_and_hidden_references(self):
  self.run_model(r'''
int main(){
 Model m;Setup(m);assert(m.Dock(0,1,Direction::Center));assert(m.Dock(2,1,Direction::Center));m.Select(1);
 assert(m.Dock(4,3,Direction::Center));assert(m.DockTree(m.Root(m.NodeFor(0)),3,Direction::Center));
 assert(m.Presented(1)&&!m.Presented(2)&&!m.Presented(4));Valid(m);
 m.Reset();Setup(m);assert(m.Dock(0,1,Direction::Center));
 m.BeginSync();for(int w=0;w<6;++w)m.Sync(w,1,static_cast<unsigned>(w+1),w!=0,0,m.Area(w));m.EndSync();
 assert(!m.Docked(0));assert(m.DockTree(m.Root(m.NodeFor(1)),3,Direction::Center));
 m.BeginSync();for(int w=0;w<6;++w)m.Sync(w,1,static_cast<unsigned>(w+1),true,0,m.Area(w));m.EndSync();
 assert(m.NodeFor(0)==m.NodeFor(1)&&m.NodeFor(0)==m.NodeFor(3));Valid(m);
}
''')
 def test_inactive_members_leave_but_saved_refs_rejoin_without_lost_split(self):
  self.run_model(r'''
int main(){
 Model m;Setup(m);assert(m.Dock(0,1,Direction::Center));assert(m.Dock(2,1,Direction::Right));
 const int root=m.Root(m.NodeFor(0)),leaf=m.NodeFor(0);const auto before=m.Area(0);
 for(int frame=0;frame<3;++frame){m.BeginSync();for(int w=0;w<6;++w)m.Sync(w,1,static_cast<unsigned>(w+1),w>=2,0,m.Area(w));m.EndSync();
  assert(!m.Docked(0)&&!m.Docked(1)&&m.Count(leaf,false)==0&&m.GetNode(leaf).used&&m.GetNode(root).axis>=0);Valid(m);}
 m.BeginSync();for(int w=0;w<6;++w)m.Sync(w,1,static_cast<unsigned>(w+1),true,0,m.Area(w));m.EndSync();
 assert(m.NodeFor(0)==leaf&&m.NodeFor(1)==leaf&&m.Area(0).width==before.width);Valid(m);
 // A really removed leaf renames hidden refs into the surviving parent.
 m.BeginSync();for(int w=0;w<6;++w)m.Sync(w,1,static_cast<unsigned>(w+1),w!=0,0,m.Area(w));m.EndSync();m.Detach(1);
 assert(m.GetNode(root).axis<0&&m.NodeFor(2)==root);
 m.BeginSync();for(int w=0;w<6;++w)m.Sync(w,1,static_cast<unsigned>(w+1),true,0,m.Area(w));m.EndSync();
 assert(m.NodeFor(0)==root&&m.NodeFor(0)==m.NodeFor(2)&&m.GetNode(root).axis<0);Valid(m);
 // Splitting a leaf migrates inactive references to its inheriting child.
 m.Reset();Setup(m);assert(m.Dock(0,1,Direction::Center));
 m.BeginSync();for(int w=0;w<6;++w)m.Sync(w,1,static_cast<unsigned>(w+1),w!=0,0,m.Area(w));m.EndSync();
 assert(m.Dock(2,1,Direction::Left));
 m.BeginSync();for(int w=0;w<6;++w)m.Sync(w,1,static_cast<unsigned>(w+1),true,0,m.Area(w));m.EndSync();
 assert(m.NodeFor(0)==m.NodeFor(1)&&m.NodeFor(0)!=m.NodeFor(2));Valid(m);
 // An entirely hidden center group holds only refs, then rebinds once shown.
 m.BeginSync();for(int w=0;w<6;++w)m.Sync(w,1,static_cast<unsigned>(w+1),w>=3,0,m.Area(w));m.EndSync();
 assert(!m.Docked(0)&&!m.Docked(1)&&!m.Docked(2));
 m.BeginSync();for(int w=0;w<6;++w)m.Sync(w,1,static_cast<unsigned>(w+1),true,0,m.Area(w));m.EndSync();
 assert(m.NodeFor(0)==m.NodeFor(1)&&m.Root(m.NodeFor(0))==m.Root(m.NodeFor(2)));Valid(m);
 // NoDocking and identity replacement clear saved refs, not just membership.
 m.BeginSync();for(int w=0;w<6;++w)m.Sync(w,1,static_cast<unsigned>(w+1),w!=0,w==0?Model::NoDocking:0,m.Area(w));m.EndSync();
 m.BeginSync();for(int w=0;w<6;++w)m.Sync(w,1,static_cast<unsigned>(w+1),true,0,m.Area(w));m.EndSync();assert(!m.Docked(0));Valid(m);
 // Clearing an inactive source can merge its old sibling into the parent;
 // Dock must resolve its target again before allocating split children.
 m.Reset();Setup(m);assert(m.Dock(0,1,Direction::Left));
 m.BeginSync();for(int w=0;w<6;++w)m.Sync(w,1,static_cast<unsigned>(w+1),w!=0,0,m.Area(w));m.EndSync();
 assert(m.Dock(0,1,Direction::Right));Valid(m);
 // A merged parent may itself still be split. PC rejects rebinding a window
 // directly to that split node instead of manufacturing the deleted split.
 m.Reset();Setup(m);assert(m.Dock(0,1,Direction::Left));assert(m.Dock(2,1,Direction::Down));assert(m.Dock(3,0,Direction::Center));
 const int splitRoot=m.Root(m.NodeFor(0));
 m.BeginSync();for(int w=0;w<6;++w)m.Sync(w,1,static_cast<unsigned>(w+1),w!=0,0,m.Area(w));m.EndSync();m.Detach(3);
 assert(m.GetNode(splitRoot).axis>=0);
 m.BeginSync();for(int w=0;w<6;++w)m.Sync(w,1,static_cast<unsigned>(w+1),true,0,m.Area(w));m.EndSync();assert(!m.Docked(0));Valid(m);
 // Reusing the custom-window slot does not inherit its former hidden DockId.
 assert(m.Dock(0,1,Direction::Center));
 m.BeginSync();for(int w=0;w<6;++w)m.Sync(w,1,static_cast<unsigned>(w+1),w!=0,0,m.Area(w));m.EndSync();
 m.BeginSync();for(int w=0;w<6;++w)m.Sync(w,1,w==0?777U:static_cast<unsigned>(w+1),true,0,m.Area(w));m.EndSync();assert(!m.Docked(0));Valid(m);
}
''')
 def test_topology_layout_capacity_and_lifetime(self):
  with tempfile.TemporaryDirectory() as d:
   source=Path(d)/'test.cpp';source.write_text(DRIVER);binary=Path(d)/'test'
   r=subprocess.run(['c++','-std=c++20','-O2','-Wall','-Wextra','-Werror','-fsanitize=undefined,bounds','-fno-sanitize-recover=all','-I',str(ROOT/'src'),str(source),'-o',str(binary)],capture_output=True,text=True);self.assertEqual(r.returncode,0,r.stdout+r.stderr)
   r=subprocess.run([str(binary)],capture_output=True,text=True);self.assertEqual(r.returncode,0,r.stdout+r.stderr)
