"""Rebuilds only DarwinBoot from the module's generated makefile and static libraries. build.py SRC_DIR OUT_DIR"""
import re,shlex,subprocess,sys
from pathlib import Path
G=Path.home()/'Documents/GitHub'
B=G/'Mu-Silicium/Build/salamiPkg/DEBUG_CLANGPDB/AARCH64/DarwinBootPkg/Driver/DarwinBoot'
src,out=Path(sys.argv[1]).resolve(),Path(sys.argv[2]).resolve(); out.mkdir(parents=True,exist_ok=True)
mk=(B/'GNUmakefile').read_text().replace('\\\n',' ')
var=dict(re.findall(r'^([A-Z0-9_]+) *= *(.*)$',mk,re.M))
def ex(s):
    for _ in range(9):
        n=re.sub(r'\$\((\w+)\)',lambda m:var.get(m[1],''),s)
        if n==s: break
        s=n
    return shlex.split(s)
old=[p for p in ex(var['INC']) if p.endswith('DarwinBootPkg/Driver')][0][2:]
inc=[('-I'+str(src)) if p[2:]==old else p for p in ex(var['INC'])]
run=lambda c:subprocess.run([str(x) for x in c],check=True)
run([*ex('$(CC)'),*ex('$(CC_FLAGS)'),'-c','-o',out/'DarwinBoot.obj',*inc,src/'DarwinBoot.c'])
objs=[l.strip().strip('"') for l in (B/'OUTPUT/object_files.lst').read_text().split()]
objs=[str(out/'DarwinBoot.obj') if o.endswith('/DarwinBoot.obj') else o for o in objs]
lib=re.search(r'"\$\(SLINK\)" (.*)',mk)
run([*ex('$(SLINK)'),*ex('$(SLINK_FLAGS)'),'/OUT:'+str(out/'DarwinBoot.lib'),*objs])
libs=[l.strip() for l in (B/'OUTPUT/static_library_files.lst').read_text().split()]
libs=[str(out/'DarwinBoot.lib') if l.endswith('/DarwinBoot.lib') else l for l in libs]
run([*ex('$(DLINK)'),'/OUT:'+str(out/'DarwinBoot.dll'),*ex('$(DLINK_FLAGS)'),*ex(var.get('DLINK_SPATH','')),*libs,*ex(var.get('DLINK2_FLAGS',''))])
gen=G/'UniXNU/out/feeds/mu_basecore-8f10084c/BaseTools/Source/C/bin/GenFw'
run([gen,'-e',var['MODULE_TYPE'],'-o',out/'DarwinBoot.efi',out/'DarwinBoot.dll',*ex('$(GENFW_FLAGS)')])
print('built',(out/'DarwinBoot.efi').stat().st_size)
