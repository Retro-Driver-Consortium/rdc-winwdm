"""Build the English Program Manager and Explorer editions from the same GUI.

Each program links the run time of rt/ (design record 0023), built by the
Makefile's rt target first, and nothing of Open Watcom's library: -zl, -s,
"option nodefaultlibs", the start-up from rt/ and rt/'s library; a link
map is written beside each object for installer/check_rt.py."""
import os
import re
import shutil
import subprocess
import sys
from pathlib import Path

sys.path.insert(0,os.path.dirname(os.path.abspath(__file__)))
from kits import tools_kit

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

# The NDIS components page (design record 0031, section 3.2) is built only when
# --ndis is given, as desktop.nsi offers it only in a /DWITH_NDIS build; the
# plain build keeps the two-page wizard. Only the NT 3.x wizard offers it: the
# Windows 3.x NDIS host is not in release 1 (question 298). With it, the files
# the component copies are staged beside NT3's SETUP.EXE, which copies them
# from its own folder (section 3.5; question 294).
ndis_cycle="--qa-ndis-cycle" in sys.argv
ndis="--ndis" in sys.argv or "--wpa" in sys.argv or ndis_cycle
wpa="--wpa" in sys.argv
qa_info="--qa-info" in sys.argv
install_trace="--qa-install-trace" in sys.argv
if install_trace and ("--out" not in sys.argv or "--nt3-only" not in sys.argv
                      or out == root/"build" or ndis or qa_info):
    sys.exit("build_gui: --qa-install-trace needs a separate --out and plain --nt3-only")
if ndis_cycle and (qa_info or wpa):
    sys.exit("build_gui: --qa-ndis-cycle cannot be combined with --qa-info or --wpa")
# The NDIS 6.20 choice places the layer and its CNG stand-in (records 0117 and 0116).
NDIS_STAGED=(("WKNDIS.SYS",out/"WKNDIS.SYS"),("WKNDIS3.SYS",out/"WKNDIS3.SYS"),
             ("WKNDIS31.SYS",out/"WKNDIS31.SYS"),("OEMSETUP.INF",root/"ndis"/"oemsetup.inf"),
             ("WKNDIS6.SYS",out/"WKNDIS6.SYS"),("RDCCNG.SYS",out/"RDCCNG.SYS"))
# The supplicant programs (record 0036, section 3.13), staged beside NT3's
# SETUP.EXE with --wpa, which the wizard's component copies into the NDIS
# folder and registers.
WPA_STAGED=(("RDCWPA3.EXE",out/"RDCWPA3.EXE"),("WKWPASVC.EXE",out/"WKWPASVC.EXE"))
if ndis:
    missing=[str(path) for name,path in NDIS_STAGED if not path.is_file()]
    if missing: sys.exit("build_gui: --ndis: not built: "+", ".join(missing))
if wpa:
    missing=[str(path) for name,path in WPA_STAGED if not path.is_file()]
    if missing: sys.exit("build_gui: --wpa: not built: "+", ".join(missing))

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
        if not win16 and role=="INFO": sources.append("vendor")
        if role in ("SETUP","UNINST"): sources+=["install","dde","ini" if win16 else "service"]
        if role=="NTSVC": sources=["service_tool","service","probe","target"]
        define={"INFO":"WK_INFO","UNINST":"WK_REMOVE"}.get(role,"WK_SETUP")
        defines=["-d"+define] + (["-dWK_NDIS"] if ndis and not win16 else []) + \
            (["-dWK_WPA"] if wpa and not win16 else [])
        defines.append('-dWK_KIT_VERSION='+version[1])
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
        shutil.copy2(out/"HOSTCTL.EXE",dest/"HOSTCTL.EXE")
        # The NDIS and WPA files beside NT3's SETUP.EXE with --ndis and --wpa;
        # a plain build takes away any a previous build left, so that what is
        # staged is what the wizard offers.
        for name,path in NDIS_STAGED:
            if ndis: shutil.copy2(path,dest/name)
            elif (dest/name).exists(): (dest/name).unlink()
        for name,path in WPA_STAGED:
            if wpa: shutil.copy2(path,dest/name)
            elif (dest/name).exists(): (dest/name).unlink()
        if ndis_cycle:
            # PMCHECK's second source folder forces the first NDIS copy to fail.
            failure=out/"FAIL"; failure.mkdir(exist_ok=True)
            missing_host=failure/"WKNDIS.SYS"
            if missing_host.exists(): missing_host.unlink()
            files=[role+".EXE" for role in roles]+["HOSTCTL.EXE"]
            files.extend(stem+".SYS" for stem in ("WINWDM","W100","W105","W110","W120","W130"))
            files.extend(name for name,_ in NDIS_STAGED if name!="WKNDIS.SYS")
            for name in files:
                shutil.copy2(dest/name,failure/name)
