import os
import shutil
import subprocess

import lit.formats

config.name = "lamvil"
config.test_format = lit.formats.ShTest()
config.suffixes = [".ll", ".c", ".cpp", ".test"]
config.excludes = ["encoder-test.cpp", "instructions-test.cpp", "tree-map-test.cpp", "Inputs"]
config.test_source_root = os.path.dirname(__file__)
config.test_exec_root = lit_config.params["build"] + "/test"
for k in ("ASAN_OPTIONS", "UBSAN_OPTIONS"):
    if k in os.environ:
        config.environment[k] = os.environ[k]
config.environment["PATH"] = os.pathsep.join(
    [lit_config.params["build"] + "/bin", lit_config.params["llvm"], os.environ["PATH"]])
# The build of LLVM may not have this target.
for d in config.environment["PATH"].split(os.pathsep):
    objdump = shutil.which("llvm-objdump", path=d)
    if objdump and "aarch64 " in subprocess.run([objdump, "--version"], capture_output=True, text=True).stdout:
        config.available_features.add("aarch64-objdump")
        config.substitutions.append(("%aarch64-objdump", objdump))
        break
# A sandbox may forbid gdb to run a program.
gdb = shutil.which("gdb")
if gdb and "exited normally" in subprocess.run(
        [gdb, "-nx", "-batch", "-ex", "run", "--args", shutil.which("true")], capture_output=True, text=True).stdout:
    config.available_features.add("gdb")
    config.substitutions.append(("%gdb", gdb + " -nx -batch -iex 'set debuginfod enabled off' -iex 'set style enabled off'"))
