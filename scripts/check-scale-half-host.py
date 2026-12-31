#!/usr/bin/env python3
"""Host test of GopFramebuffer's scaleHalfCopy (a half-float frame scaled to the 8-bit screen), cut out of the source that is built.
Usage: check-scale-half-host.py [NativeLegacyDisplay.cpp]"""
import os, pathlib, subprocess, sys, tempfile
path = pathlib.Path(sys.argv[1] if len(sys.argv) > 1 else os.path.expanduser('~/salami-build/src/UniXNU-ci/drivers/GopFramebuffer/NativeLegacyDisplay.cpp'))
s = path.read_text()
i = s.index('    static bool scaleHalfCopy('); body = s[i:s.index('    static constexpr uint32_t kVig[2]', i)]
main = r'''
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <vector>
#include <chrono>
static uint8_t table_[32768];
static uint8_t *halfTable() {return table_;}
''' + body + r'''
#define CHECK(x) do {if(!(x)) {printf("FAIL %s\n",#x);return 1;}} while(0)
int main() {
    for(unsigned i=0;i<32768;++i)table_[i]=uint8_t(i>>7);
    const uint32_t sw=1320,sh=2868,dw=1080,dh=2412; const uint64_t ss=sw*8+64,ds=dw*4+128;
    std::vector<uint8_t> src(ss*sh),dst(ds*dh,0x5a);
    for(uint32_t y=0;y<sh;++y)for(uint32_t x=0;x<sw;++x) {
        const uint64_t r=(x*7+y)&0x7fff,g=(y*5)&0x7fff,b=x%9?(x*3)&0x7fff:0x8000|x;
        *reinterpret_cast<uint64_t *>(&src[y*ss+x*8])=r|g<<16|b<<32|UINT64_C(0x3c00)<<48;
    }
    const auto t=std::chrono::steady_clock::now();
    CHECK(scaleHalfCopy(dst.data(),dst.size(),ds,dw,dh,src.data(),src.size(),ss,sw,sh));
    const double ms=std::chrono::duration<double,std::milli>(std::chrono::steady_clock::now()-t).count();
    for(uint32_t y=0;y<dh;++y) {
        for(uint32_t x=0;x<dw;++x) {
            const uint32_t sx=uint32_t((uint64_t(x)*sw+sw/2)/dw),sy=uint32_t((uint64_t(y)*sh+sh/2)/dh);
            const uint32_t r=(sx*7+sy)&0x7fff,g=(sy*5)&0x7fff,b=(sx*3)&0x7fff;
            const uint32_t want=0xff000000u|uint32_t(table_[r])<<16|uint32_t(table_[g])<<8|(sx%9?table_[b]:0);
            CHECK(sx<sw && sy<sh);
            CHECK(*reinterpret_cast<uint32_t *>(&dst[y*ds+x*4])==want);
        }
        for(uint64_t p=dw*4;p<ds;++p)CHECK(dst[y*ds+p]==0x5a);
    }
    CHECK(!scaleHalfCopy(dst.data(),dst.size(),ds,dw,dh,src.data(),src.size()-65,ss,sw,sh));
    CHECK(!scaleHalfCopy(dst.data(),dst.size()-129,ds,dw,dh,src.data(),src.size(),ss,sw,sh));
    CHECK(!scaleHalfCopy(dst.data(),dst.size(),ds,dw,dh,src.data(),src.size(),sw*4,sw,sh));
    CHECK(!scaleHalfCopy(nullptr,dst.size(),ds,dw,dh,src.data(),src.size(),ss,sw,sh));
    printf("PASS half-float frame scaling: every pixel, row ends, refusals (%.1f ms a frame on this Mac)\n",ms);
}
'''
with tempfile.TemporaryDirectory() as d:
    f = pathlib.Path(d, 't.cpp'); f.write_text(main)
    subprocess.run(['clang++', '-std=c++17', '-O2', '-Wall', '-Werror', str(f), '-o', d + '/t'], check=True)
    sys.exit(subprocess.run([d + '/t']).returncode)
