#!/usr/bin/env python3
"""Host test of the NativeMetal patch's scaling shader (SalamiScanoutScale.ll): the text and the embedded bytes are the same shader, and compiled
for this Mac it gives the exact bilinear result for every pixel. It does not test NativeMetal's shader compiler or the phone's GPU.
Usage: check-gpu-scale-host.py [0002-scale-frames-on-the-gpu.patch]   (needs Homebrew's llvm)"""
import pathlib, re, subprocess, sys, tempfile
root = pathlib.Path(__file__).resolve().parent.parent
patch = pathlib.Path(sys.argv[1]) if len(sys.argv) > 1 else root / 'drivers/patches/NativeMetal/0002-scale-frames-on-the-gpu.patch'
llvm = pathlib.Path('/opt/homebrew/opt/llvm/bin')
files = {}
for part in patch.read_text().split('diff --git ')[1:]:
    name = part.split('\n', 1)[0].rsplit('/', 1)[-1]
    files[name] = '\n'.join(l[1:] for l in part.split('\n') if l.startswith('+') and not l.startswith('+++')) + '\n'
ll, header = files['SalamiScanoutScale.ll'], files['SalamiScanoutScale.h']
main = r'''
#include <cstdint>
#include <cstdio>
#include <vector>
typedef __attribute__((ext_vector_type(2))) uint32_t U2;
extern "C" void scanout_scale(const uint32_t *,uint32_t *,const uint32_t *,const uint32_t *,U2);
struct Axis {uint32_t a,b,f;};
static Axis axis(uint32_t c,uint32_t step,uint32_t last) {
    int64_t v=int64_t(c)*step+step/2-32768;if(v<0)v=0;
    uint32_t a=uint32_t(v>>16);if(a>last)a=last;
    return {a,a<last?a+1:last,uint32_t(v>>8)&255};
}
int main() {
    const uint32_t cases[][6]={{1320,2868,1344,1080,2412,1088},{1320,2868,1320,1080,2412,1080},{1080,2412,1080,1080,2412,1080},{4320,2412,4320,1080,2412,1080}};
    for(auto &c:cases) {
        const uint32_t sw=c[0],sh=c[1],ss=c[2],dw=c[3],dh=c[4],ds=c[5];
        std::vector<uint32_t> s(size_t(ss)*sh),o(size_t(ds)*dh,0x12345678);
        uint64_t seed=1;for(auto &v:s){seed=seed*6364136223846793005ull+1442695040888963407ull;v=uint32_t(seed>>32);}
        const uint32_t q[4]={sw,sh,uint32_t((uint64_t(sw)<<16)/dw),uint32_t((uint64_t(sh)<<16)/dh)},p[4]={dw,dh,ss,ds};
        for(uint32_t y=0;y<(dh+7)/8*8;++y)for(uint32_t x=0;x<(dw+15)/16*16;++x)scanout_scale(s.data(),o.data(),q,p,U2{x,y});
        for(uint32_t y=0;y<dh;++y)for(uint32_t x=0;x<ds;++x) {
            uint32_t want=0x12345678;
            if(x<dw) {
                const Axis h=axis(x,q[2],sw-1),v=axis(y,q[3],sh-1);want=0xff000000;
                for(int k=0;k<24;k+=8) {
                    auto at=[&](uint32_t i,uint32_t j){return s[size_t(j)*ss+i]>>k&255;};
                    const uint32_t t=(at(h.a,v.a)*(256-h.f)+at(h.b,v.a)*h.f)>>8,u=(at(h.a,v.b)*(256-h.f)+at(h.b,v.b)*h.f)>>8;
                    want|=((t*(256-v.f)+u*v.f)>>8)<<k;
                }
            }
            if(o[size_t(y)*ds+x]!=want){printf("FAIL %ux%u to %ux%u at %u,%u\n",sw,sh,dw,dh,x,y);return 1;}
        }
    }
    puts("PASS GPU scaling shader: every pixel, 4 sizes");
}
'''
with tempfile.TemporaryDirectory() as t:
    t = pathlib.Path(t)
    (t / 's.ll').write_text(ll)
    subprocess.run([llvm / 'llvm-as', '-o', t / 's.air', t / 's.ll'], check=True)
    embedded = bytes(int(v) for v in re.findall(r'\d+', header[header.index('{'):]))
    a, b = (subprocess.run([llvm / 'llvm-dis', '-o', '-', f], check=True, capture_output=True).stdout.split(b'\n', 2)[2]
            for f in (t / 's.air', (t / 'e.air').write_bytes(embedded) and t / 'e.air'))
    if a != b:
        sys.exit('FAIL the embedded shader is not SalamiScanoutScale.ll')
    native = re.sub(r'target (datalayout|triple) = .*\n|addrspace\(\d\)|"air-[a-z-]+"', '', ll[:ll.index('attributes #0')])
    native = re.sub(r'\) *(local_unnamed_addr )?#0', ')', native)
    (t / 'n.ll').write_text(native)
    (t / 'm.cpp').write_text(main)
    subprocess.run([llvm / 'clang', '-Wno-override-module', '-O2', '-c', t / 'n.ll', '-o', t / 'n.o'], check=True)
    subprocess.run(['xcrun', 'clang++', '-std=c++20', '-O2', t / 'm.cpp', t / 'n.o', '-o', t / 'm'], check=True)
    sys.exit(subprocess.run([t / 'm']).returncode)
