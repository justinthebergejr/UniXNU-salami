import sys,uuid,hashlib,struct,zlib,gzip,re
from pathlib import Path
sys.path.insert(0,str(Path.home()/'salami-build/src/UniXNU/scripts'))
from unixnu import boot_template as b
def parse(p):
    d=Path(p).read_bytes(); assert d[:8]==b'ANDROID!'
    ks,rs,osv,hs=struct.unpack_from('<4I',d,8); hv=struct.unpack_from('<I',d,40)[0]
    k=d[4096:4096+ks]; z=zlib.decompressobj(31) if k[:2]==b'\x1f\x8b' else None
    comb=z.decompress(k) if z else k; tail=z.unused_data if z else b''
    fv=comb.find(b'_FVH')-40
    return d,ks,rs,hv,z is not None,comb,tail,fv
if __name__=='__main__':
    d,ks,rs,hv,gz,comb,tail,fv=parse(sys.argv[1])
    print('hdr v',hv,'kernel',ks,'ramdisk',rs,'gzip',gz,'combined',len(comb),'tail',len(tail),'fv at',fv,'file',len(d),'end',4096+(ks+4095&~4095))
    g=re.search(r'FILE_GUID\s*=\s*(\S+)',(Path.home()/'Documents/GitHub/UniXNU/drivers/DarwinBoot/DarwinBootPkg/Driver/DarwinBoot.inf').read_text())[1].lower()
    fw=comb[fv:]; pe=b.loader_pe(fw,g)
    e=(Path.home()/'Documents/GitHub/Mu-Silicium/Build/salamiPkg/DEBUG_CLANGPDB/AARCH64/DarwinBootPkg/Driver/DarwinBoot/OUTPUT/DarwinBoot.efi').read_bytes()
    print(g,'loader in image',len(pe),'build output',len(e),'identical',pe==e, 'fw',len(fw))
