"""真实shader帧必须先提交场景和Lua回调产生的批次，再清理下一目标。"""
import subprocess
import tempfile
import unittest
from pathlib import Path
from .test_shader_pipeline import HARNESS, ROOT


class ShaderDeferredFlushTests(unittest.TestCase):
    def test_frame_generation_flushes_capture_without_xml_passes(self):
        source = HARNESS.split('int main(')[0] + r'''
#include "application/shader/frame_cadence.hpp"
#include "application/callback/callback_dispatcher.hpp"
namespace isaac::runtime {
extern std::uint64_t g_InterpolationTrial[26];
std::uint64_t NativeFrameClock::Count() noexcept {return 1;}
const ShaderBackend& NativeShaderBackend() noexcept {return backend;}
bool NativeGenerationPresent(bool) noexcept {return true;}
bool GenerationInCombat(unsigned&) noexcept {return false;}
bool GenerationDirections(unsigned&) noexcept {return false;}
PredictionFocus GenerationFocus(const ShaderFrameInfo&) noexcept {return {};}
void BeginGenerationLoad() noexcept {}
}
bool queued=false;
void Flush(){
 if(queued && current.image) *static_cast<int*>(current.image)=42;
 queued=false;
}
void Resolve(const ShaderTarget& src,void*,const float*,unsigned,unsigned){
 if(current.image || *static_cast<int*>(src.image)!=42)std::exit(63);
 ++draws;
}
int main(){
 backend.flushPending=Flush;backend.draw=Resolve;
 g_InterpolationTrial[0]=2;g_InterpolationTrial[1]=1;
 for(int i=0;i<2;++i){
  if(!BeginShaderFrame() || !CaptureShaderScreenTarget())return 60;
  queued=true;
  FinishShaderFrame(0);
 }
 UnloadShaderPrograms();
 return draws==2 ? 0 : 61;
}
'''
        with tempfile.TemporaryDirectory(prefix='fg-flush-') as folder:
            work = Path(folder)
            header = Path('application/shader/frame_generation.hpp')
            (work/header).parent.mkdir(parents=True)
            # Only the device counter instruction is unavailable on host CPUs.
            text = (ROOT/'runtime/src'/header).read_text()
            (work/header).write_text(text.replace('asm volatile("mrs %0, cntpct_el0":"=r"(t));', 't=1;'))
            (work/'test.cpp').write_text(source)
            subprocess.run(['c++','-std=c++20','-DISAAC_PRESENT_TRIAL','-I'+folder,
                            '-I'+str(ROOT/'runtime/src'),'-I'+str(ROOT/'runtime/source'),
                            str(work/'test.cpp'),str(ROOT/'runtime/src/application/shader/shader_pipeline.cpp'),
                            '-o',str(work/'test')],check=True)
            result = subprocess.run([str(work/'test')])
            self.assertEqual(result.returncode,0,'resolve sampled before scene batches reached the capture')

    def test_scene_and_callback_batches_flush_before_destination_clear(self):
        extra = r'''
unsigned flushes=0;
void Flush(){if(queries!=flushes+1)std::exit(60);++flushes;}
template<class B> void BindFlush(B& b){
 if constexpr(requires {b.flushPending;})b.flushPending=Flush;
 else {std::fputs("missing deferred batch flush phase\n",stderr);std::exit(61);}
}
'''
        source=HARNESS.replace('int main(int argc,char**argv){',extra+'\nint main(int argc,char**argv){BindFlush(backend);')
        source=source.replace('void Target(const ShaderTarget&t,bool){current=t;}',
                              'extern unsigned flushes;void Target(const ShaderTarget&t,bool){if(queries && !unloadInValues && flushes!=queries)std::exit(62);current=t;}')
        # Target先于原声明出现；仅提前声明测试布尔值，不改变被测实现。
        source=source.replace('extern unsigned flushes;','extern unsigned flushes;extern bool unloadInValues;')
        with tempfile.TemporaryDirectory(prefix='shader-flush-') as folder:
            cpp,exe=Path(folder)/'flush.cpp',Path(folder)/'flush';cpp.write_text(source)
            r=subprocess.run(['c++','-std=c++20','-O2','-Wall','-Wextra','-Werror','-I'+str(ROOT/'runtime/src'),str(cpp),str(ROOT/'runtime/src/application/shader/shader_pipeline.cpp'),'-o',str(exe)],capture_output=True,text=True)
            self.assertEqual(r.returncode,0,r.stdout+r.stderr)
            r=subprocess.run([str(exe)],capture_output=True,text=True)
            self.assertEqual(r.returncode,0,r.stdout+r.stderr)
