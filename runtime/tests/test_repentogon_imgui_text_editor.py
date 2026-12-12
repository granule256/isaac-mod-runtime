"""Unicode editing sessions retain geometry/state and reject stale keyboard work."""
from pathlib import Path
import subprocess
import tempfile
import unittest

ROOT=Path(__file__).resolve().parents[1]
DRIVER=r'''
#include "interfaces/lua/repentogon_imgui_text_editor.hpp"
#include <cassert>
#include <cstdlib>
#include <cstring>
#include <new>
using namespace isaac::runtime::imgui_text;
static std::size_t allocations;
void* operator new(std::size_t size) {++allocations;if(auto* p=std::malloc(size))return p;throw std::bad_alloc();}
void operator delete(void* p) noexcept {std::free(p);}
void operator delete(void* p,std::size_t) noexcept {std::free(p);}
static void UnicodeAndLifecycle() {
 Session s;
 assert(s.Reset("初始😀中文",false));
 assert(s.Text()=="初始😀中文" && s.Size()==5 && s.Caret()==5);
 KeyboardRequest request;
 assert(s.BeginKeyboard(request)==BeginResult::Ready);
 assert(request.initialUnits==std::u32string({U'初',U'始',0xd83d,0xde00,U'中',U'文',0}));
 assert(s.Apply(request.ticket,true,"初始😀中文")==ApplyResult::Unchanged);
 assert(s.Apply(request.ticket,true,"replay")==ApplyResult::Stale);
 assert(s.BeginKeyboard(request)==BeginResult::Ready);
 assert(s.Apply(request.ticket,false,"")==ApplyResult::Cancelled && s.Text()=="初始😀中文");
 assert(s.BeginKeyboard(request)==BeginResult::Ready);
 assert(s.Apply(request.ticket,true,"")==ApplyResult::Changed && s.Text().empty());
 assert(s.Reset("old",false));
 assert(s.BeginKeyboard(request)==BeginResult::Ready);
 auto ticket=request.ticket;
 assert(s.Reset("reused",false));
 assert(s.Apply(ticket,true,"late")==ApplyResult::Stale && s.Text()=="reused");
 assert(s.BeginKeyboard(request)==BeginResult::Ready);ticket=request.ticket;
 Session moved(std::move(s));
 assert(s.Apply(ticket,true,"wrong object")==ApplyResult::Stale);
 assert(moved.Apply(ticket,true,"moved")==ApplyResult::Changed);
 assert(moved.BeginKeyboard(request)==BeginResult::Ready);ticket=request.ticket;
 Session replacement;assert(replacement.Reset("replacement",false));
 moved=std::move(replacement);
 assert(moved.Apply(ticket,true,"late")==ApplyResult::Stale);
 // Deletion and same-address construction cannot recycle an owner identity.
 alignas(Session) unsigned char storage[sizeof(Session)];
 auto* first=new(storage) Session;assert(first->Reset("first",false));
 assert(first->BeginKeyboard(request)==BeginResult::Ready);ticket=request.ticket;first->~Session();
 auto* next=new(storage) Session;assert(next->Reset("second",false));
 assert(next->Apply(ticket,true,"stale")==ApplyResult::Stale);next->~Session();
 assert(moved.Reset("valid",false));
 assert(!moved.SetText(std::string_view("\xc0\xaf",2)) && moved.Text()=="valid");
 assert(!moved.Insert("\n") && moved.Text()=="valid");
 assert(moved.BeginKeyboard(request)==BeginResult::Ready);
 assert(moved.Apply(request.ticket,true,std::string_view("\xed\xa0\x80",3))==ApplyResult::InvalidText);
 assert(moved.Text()=="valid");
 assert(moved.BeginKeyboard(request)==BeginResult::Ready);ticket=request.ticket;
 moved.MoveHorizontal(-1);
 assert(moved.Apply(ticket,true,"old caret")==ApplyResult::Stale);
 assert(moved.BeginKeyboard(request)==BeginResult::Ready);ticket=request.ticket;
 assert(moved.SetText("programmatic"));
 assert(moved.Apply(ticket,true,"old value")==ApplyResult::Stale);
}
static void LinesSelectionAndScroll() {
 Session s;assert(s.Reset("零😀\nabc\n\n尾",true));
 assert(s.LineCount()==4 && s.Size()==9);
 assert(s.Line(0).text=="零😀" && s.Line(1).text=="abc" && s.Line(2).text.empty());
 assert(std::strcmp(s.Line(0).text.data(),"零😀")==0); // renderer can borrow a C string
 assert(std::strcmp(s.Line(1).text.data(),"abc")==0);
 s.SetViewport(2,2);s.Select(2,2);
 s.MoveVertical(1);assert(s.Caret()==5 && s.Position().line==1 && s.Position().column==2);
 s.MoveVertical(1);assert(s.Caret()==7 && s.Position().column==0);
 s.MoveVertical(-1);assert(s.Caret()==5 && s.Position().column==2); // preferred column survives short line
 s.Select(0,2);assert(s.Selection().begin==0 && s.Selection().end==2);
 assert(s.Insert("甲") && s.Text()=="甲\nabc\n\n尾");
 assert(s.Caret()==1 && s.Anchor()==1 && s.LineCount()==4);
 assert(s.InsertNewline() && s.Text()=="甲\n\nabc\n\n尾" && s.LineCount()==5);
 assert(s.Backspace() && s.Text()=="甲\nabc\n\n尾" && s.LineCount()==4);
 assert(s.DeleteForward() && s.Text()=="甲abc\n\n尾" && s.LineCount()==3);
 s.Select(0,1);assert(!s.Insert("甲") && s.Text()=="甲abc\n\n尾");
 s.Select(s.Size(),s.Size());s.SetViewport(1,1);
 assert(s.View().firstLine==2 && s.View().firstColumn==1);
 s.Scroll(-99,-99);assert(s.View().firstLine==0 && s.View().firstColumn==0);
 assert(s.VisibleLine(0).text=="甲abc");
 assert(s.VisibleLine(1).text.empty() && s.VisibleLine(1).text.data()!=nullptr); // outside viewport
 const auto allocated=allocations;
 for(int i=0;i<1000;++i) {
  s.MoveHorizontal(-1);s.MoveHorizontal(1);s.MoveVertical(-1);s.MoveVertical(1);
  s.SetViewport(2,3);s.Scroll(1);s.Scroll(-1);
  (void)s.Line(1);(void)s.VisibleLine(0);(void)s.Text();(void)s.Selection();
  assert(!s.SetText(s.Text()));
 }
 assert(allocated==allocations);
}
static void LongTextAndKeyboardRange() {
 Session s;
 std::string text(1300,'x');text.replace(700,1,"😀");
 assert(s.Reset(text,false));s.Select(710,710);
 KeyboardRequest request;
 assert(s.BeginKeyboard(request)==BeginResult::Ready);
 assert(request.end-request.begin<=500 && request.initialUnits.size()<=501);
 assert(s.KeyboardPending() && s.KeyboardRange().begin==request.begin && s.KeyboardRange().end==request.end);
 assert(request.begin>0 && request.end<s.Size());
 const auto prefix=std::string(s.Text().substr(0,s.ByteOffset(request.begin)));
 const auto suffix=std::string(s.Text().substr(s.ByteOffset(request.end)));
 assert(s.Apply(request.ticket,true,"新😀")==ApplyResult::Changed);
 assert(s.Text()==prefix+"新😀"+suffix);
 assert(s.Text().size()>500);
 assert(s.Reset(std::string(700,'a'),false));s.Select(0,s.Size());
 assert(s.BeginKeyboard(request)==BeginResult::SelectionTooLong && s.Text().size()==700);
 assert(s.Reset("前\n当前😀\n后",true));s.Select(5,5);
 assert(s.BeginKeyboard(request)==BeginResult::Ready);
 assert(request.begin==2 && request.end==5 && request.initialUnits.size()==5);
 assert(s.Apply(request.ticket,true,"")==ApplyResult::Changed && s.Text()=="前\n\n后");
 assert(s.Reset(std::string("a\0b",3),false));
 assert(s.BeginKeyboard(request)==BeginResult::ContainsNul);
 assert(s.Reset("😀😀😀",false));s.Select(1,1);
 assert(s.BeginKeyboard(request,3)==BeginResult::Ready);
 assert(request.end-request.begin==1 && request.initialUnits.size()==3);
 assert(s.BeginKeyboard(request)==BeginResult::Busy);s.CancelKeyboard();
 assert(s.BeginKeyboard(request,501)==BeginResult::InvalidLimit);
 std::string emojis;
 for(int i=0;i<250;++i)emojis+="😀";
 assert(s.Reset(emojis,false));
 assert(s.BeginKeyboard(request)==BeginResult::Ready && request.initialUnits.size()==501);
 std::string roundtrip;
 assert(DecodeKeyboardUnits(request.initialUnits.data(),request.initialUnits.size(),roundtrip) && roundtrip==emojis);
 assert(s.Apply(request.ticket,true,roundtrip)==ApplyResult::Unchanged && !s.KeyboardPending());
 assert(s.SetText(emojis+"😀"));s.Select(0,s.Size());
 assert(s.BeginKeyboard(request)==BeginResult::SelectionTooLong);
 s.Select(s.Size(),s.Size());assert(s.BeginKeyboard(request)==BeginResult::Ready);
 assert(request.begin==250 && request.end==251 && request.initialUnits.size()==3);
 assert(s.Apply(request.ticket,true,"")==ApplyResult::Changed && s.Text()==emojis);
}
int main(){UnicodeAndLifecycle();LinesSelectionAndScroll();LongTextAndKeyboardRange();}
'''

class ImGuiTextEditorTests(unittest.TestCase):
 def test_sessions_unicode_geometry_and_no_idle_allocations(self):
  with tempfile.TemporaryDirectory(prefix='imgui-text-editor-') as temp:
   work=Path(temp);source=work/'driver.cpp';source.write_text(DRIVER);binary=work/'editor'
   result=subprocess.run(['c++','-std=c++20','-Wall','-Wextra','-Werror','-I',str(ROOT/'src'),str(source),'-o',str(binary)],capture_output=True,text=True)
   self.assertEqual(result.returncode,0,result.stdout+result.stderr)
   result=subprocess.run([str(binary)],capture_output=True,text=True)
   self.assertEqual(result.returncode,0,result.stdout+result.stderr)
