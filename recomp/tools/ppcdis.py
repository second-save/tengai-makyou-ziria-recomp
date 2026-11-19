import sys
from capstone import *
d=open(sys.argv[1],'rb').read()
md=Cs(CS_ARCH_PPC,CS_MODE_64|CS_MODE_BIG_ENDIAN)
va=int(sys.argv[2],16); maxn=int(sys.argv[3]) if len(sys.argv)>3 else 100
off=va-0x82000000
for k in range(maxn):
    w=d[off+4*k:off+4*k+4]
    ins=list(md.disasm(w,va+4*k))
    if ins: print(f"{ins[0].address:08x}  {ins[0].mnemonic:8s} {ins[0].op_str}")
    else: print(f"{va+4*k:08x}  .long 0x{w.hex()}")
    if ins and ins[0].mnemonic=='blr' and '--stop' in sys.argv: break
