"""Swaps DarwinBoot in a salami boot image. pack.py IN.img LOADER.efi OUT.img; every other firmware module, the shim and the device tree stay byte-identical."""
import sys,struct,gzip,hashlib
from pathlib import Path
sys.path.insert(0,str(Path.home()/'salami-build/src/UniXNU/scripts')); sys.path.insert(0,str(Path(__file__).resolve().parent))
from unixnu import boot_template as b
import img
src,pe,out=Path(sys.argv[1]),Path(sys.argv[2]).read_bytes(),Path(sys.argv[3])
G='1b64af87-8415-4b57-9b16-680d70913b9f'
d,ks,rs,hv,gz,comb,tail,fv=img.parse(src)
assert hv==4 and rs==0 and gz and tail[:4]==b'\xd0\x0d\xfe\xed'
fw,rep=b.replace_loader(comb[fv:],pe,G)
assert len(fw)==len(comb)-fv
k=gzip.compress(comb[:fv]+fw,mtime=0)+tail
end=4096+(ks+4095&~4095); extra=d[end:]
hdr=bytearray(d[:4096]); struct.pack_into('<I',hdr,8,len(k))
new=bytes(hdr)+k+b'\0'*(-len(k)%4096)+extra
out.write_bytes(new)
d2,ks2,rs2,hv2,gz2,c2,t2,f2=img.parse(out)
assert c2[:fv]==comb[:fv] and t2==tail and f2==fv and b.loader_pe(c2[f2:],G)==pe
print(rep); print('header bytes changed',[i for i in range(4096) if hdr[i]!=d[i]],'trailing',len(extra),extra[:16]); print(len(d),len(new),hashlib.sha256(new).hexdigest())
