"""Build the English Program Manager and Explorer editions from the same GUI.

Each program links the run time of rt/ (design record 0023), built by the
Makefile's rt target first, and nothing of Open Watcom's library: -zl, -s,
"option nodefaultlibs", the start-up from rt/ and rt/'s library; a link
map is written beside each object for installer/check_rt.py."""
import hashlib
import os
import re
import shutil
import subprocess
import sys
from pathlib import Path

sys.path.insert(0,os.path.dirname(os.path.abspath(__file__)))
from kits import tools_kit
from pe_normalise import normalise_file

root=Path(__file__).resolve().parents[1]
in_tools=tools_kit(["watcom"],"h/stdio.h")
watcom=Path(os.environ.get("WATCOM") or tools_kit(["watcom"],"h/stdio.h") or sys.exit("build_gui: no Open Watcom 2 tree (WATCOM or tools/watcom)"))
if in_tools and str(watcom)==in_tools:
    # the tree found in tools/: the compilers it holds, and WATCOM for them, as an installed tree would give
    os.environ["WATCOM"]=str(watcom)
    os.environ["PATH"]=os.pathsep.join([str(watcom/("binnt64" if os.name=="nt" else "binl64")),os.environ.get("PATH","")])
version_file=root/"installer"/"kit_version.nsh"
version=re.search(r'^!define KIT_VERSION "([0-9.]+)"$',version_file.read_text(encoding="ascii"),re.M)
if not version: sys.exit("build_gui: invalid kit version in "+str(version_file))
out=root/"build"
if "--out" in sys.argv: out=Path(sys.argv[sys.argv.index("--out")+1]).resolve()
def run(*args, cwd=root, env=None):
    subprocess.run([str(a) for a in args],cwd=cwd,env=env,check=True)

qa_info="--qa-info" in sys.argv
install_trace="--qa-install-trace" in sys.argv
if install_trace and ("--out" not in sys.argv or "--nt3-only" not in sys.argv
                      or out == root/"build" or qa_info):
    sys.exit("build_gui: --qa-install-trace needs a separate --out and plain --nt3-only")
if qa_info:
    # --nt3-only limits edition builds. QAINFO has its own output directory.
    platforms=(("QAINFO","nt","wcc386"),)
else:
    platforms=(("NT3","nt","wcc386"),)
    if "--nt3-only" not in sys.argv:
        platforms=(("WIN3","windows","wcc"),)+platforms
for platform, target, cc in platforms:
    win16=platform=="WIN3"
    dest=out/platform; dest.mkdir(exist_ok=True)
    env=dict(os.environ,INCLUDE=os.pathsep.join(map(str,[watcom/"h"/("win" if win16 else "nt"),watcom/"h"])))
    roles=("SETUP",) if install_trace else (("INFO",) if qa_info else
          ("INFO","SETUP","UNINST") + (() if win16 else ("NTSVC",)))
    for role in roles:
        objdir=out/"obj"/platform/role; objdir.mkdir(parents=True,exist_ok=True)
        sources=["gui","probe","target"]
        if not win16 and role=="INFO": sources+=["vendor","native","nativeparse","nativecollect","nativeadopt","hosted","hostedwin"]
        if role in ("SETUP","UNINST"): sources+=["install","dde","ini" if win16 else "service"]
        if role=="NTSVC": sources=["service_tool","service","probe","target"]
        define={"INFO":"WK_INFO","UNINST":"WK_REMOVE"}.get(role,"WK_SETUP")
        defines=["-d"+define]
        defines.append('-dWK_KIT_VERSION='+version[1])
        if role=="SETUP" and not win16 and "--no-amd64" in sys.argv:
            defines.append("-dKIT_NO_AMD64")
        if role=="NTSVC": defines.append("-dWK_SERVICE_TOOL")
        if qa_info: defines.append("-dWK_INFO_QA")
        if install_trace: defines.append("-dWK_INSTALL_TRACE")
        objects=[]
        for src in sources:
            obj=objdir/(src+".obj"); objects.append(obj)
            run(cc,"-zq","-bt="+target,* (["-ml","-zw","-2"] if win16 else ["-3r"]),"-zl","-s",
                "-i="+str(root/"rt"),"-i="+str(root/"include"),"-i="+str(root/"gui"),*defines,
                "-fo="+str(obj),root/"gui"/(src+".c"),env=env)
        exe=dest/(role+".EXE")
        commands=["system "+("windows" if win16 else "nt_win"),
                  "option quiet,nodefaultlibs,stack=16000","name "+(exe.name if win16 else str(exe)),
                  "option map="+str(objdir/"link.map")]
        if win16: commands.append("option version=3.0")
        else: commands+=["runtime windows=3.10","option start=_wstart_","option dosseg"]
        rt=out/"rt"
        startup=rt/("gui16.obj" if win16 else "gui32.obj")
        commands.extend("file "+str(o) for o in [startup]+objects)
        commands.append("library "+str(rt/("wkrt16.lib" if win16 else "wkrt32.lib")))
        response=objdir/"link.lnk"; response.write_text("\n".join(commands)+"\n")
        run("wlink","@"+str(response),cwd=(dest if win16 else root),env=env)
        if role!="NTSVC":
            res=objdir/"gui.res"
            run("wrc","-q","-r","-bt="+target,"-d"+define,"-fo="+str(res),"resources/gui.rc",env=env)
            run("wrc","-q","-bt="+target,*(["-30"] if win16 else []),str(res),str(exe),env=env)
        if not win16:
            normalise_file(exe)
    if install_trace:
        continue
    if qa_info:
        shutil.copyfile(dest/"INFO.EXE",out/"QAINFO.EXE")
        continue
    driver="WINWDM.386" if win16 else "WINWDM.SYS"
    for stem in ("WINWDM","W100","W105","W110","W120","W130"):
        image=stem+Path(driver).suffix
        shutil.copy2(out/image,dest/image)
    if not win16:
        local_tools=("HOSTCTL.EXE","INFCONV.EXE","INFCONVC.EXE")
        for name in local_tools:
            shutil.copy2(out/name,dest/name)
        cng=out/"RDCCNG.SYS"
        if cng.is_file():
            data=cng.read_bytes()
            (dest/cng.name).write_bytes(data)
            (dest/"RDCCNG.ID").write_bytes(
                ("%d:%s" % (len(data),hashlib.sha256(data).hexdigest().upper())).encode("ascii"))
        else:
            for name in ("RDCCNG.SYS","RDCCNG.ID"):
                (dest/name).unlink(missing_ok=True)
        host=dest/"host"; host.mkdir(exist_ok=True)
        for name in ("WDMHOST.SYS","HOSTCTL.EXE","WDMWAVE.DLL","STREAM.SYS","WAVETEST.EXE"):
            image=out/name
            if image.is_file():
                shutil.copy2(image,host/name)
            else:
                (host/name).unlink(missing_ok=True)
