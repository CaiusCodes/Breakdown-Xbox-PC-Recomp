#!/bin/bash
# dis.sh <va_hex> [bytes]  disassemble default.xbe at a guest VA (sections are raw-mapped: raw = va - sec.va + sec.raw)
python3 -I - "$1" "${2:-256}" <<'PY'
import json,sys,subprocess
va=int(sys.argv[1],16); n=int(sys.argv[2])
x=json.load(open("/home/claude/breakdown-recomp/analysis/xbe.json"))
for s in x["sections"]:
    if s["va"]<=va<s["va"]+s["rsize"]:
        raw=va-s["va"]+s["raw"]; break
d=open("/home/claude/breakdown-recomp/assets/default.xbe","rb").read()[raw:raw+n]
open("/tmp/dis.bin","wb").write(d)
out=subprocess.run(["objdump","-D","-b","binary","-mi386","-Mintel",f"--adjust-vma={va:#x}","/tmp/dis.bin"],capture_output=True,text=True).stdout
print("\n".join(out.splitlines()[7:]))
PY
