"""Compiles and runs ball_bench.cpp with the installed Visual Studio."""
import glob, os, subprocess, sys, tempfile
here = os.path.dirname(os.path.abspath(__file__))
vcvars = sorted(glob.glob(r"C:\Program Files*\Microsoft Visual Studio\*\*\VC\Auxiliary\Build\vcvars64.bat"))[-1]
with tempfile.TemporaryDirectory() as tmp:
    exe = os.path.join(tmp, "bench.exe")
    script = os.path.join(tmp, "b.bat")
    with open(script, "w") as f:
        f.write(f'@call "{vcvars}" >nul 2>nul\n@cl /nologo /std:c++20 /O2 /EHsc /W4 "{os.path.join(here, "ball_bench.cpp")}" /Fe:"{exe}" /Fo:"{tmp}\\\\"\n')
    if subprocess.call(["cmd", "/c", script]):
        sys.exit(1)
    sys.exit(subprocess.call([exe]))
