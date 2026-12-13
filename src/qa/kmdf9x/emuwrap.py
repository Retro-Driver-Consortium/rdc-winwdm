"""emuwrap.py SCRIPT LOGDIR [emulator args]: run an emulator script's main() again after each disconnect.
Each pass gets its own --log (LOGDIR/trace-N.jsonl). Ends when killed by the rig."""
import importlib.util
import os
import sys
import time

script, logdir, rest = sys.argv[1], sys.argv[2], sys.argv[3:]
sys.path.insert(0, os.path.dirname(os.path.abspath(script)))
spec = importlib.util.spec_from_file_location("emu", script)
mod = importlib.util.module_from_spec(spec)
spec.loader.exec_module(mod)
n = 0
while True:
    n += 1
    sys.argv = [script, "--log", os.path.join(logdir, "trace-%d.jsonl" % n)] + rest
    try:
        mod.main()
    except SystemExit as e:
        print("emulator main exit %r" % (e.code,), flush=True)
    except Exception as e:
        print("emulator main error %r" % (e,), flush=True)
    time.sleep(1)
