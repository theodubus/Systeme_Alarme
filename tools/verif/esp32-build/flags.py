# Résout les options de compilation de platform.txt (arduino-esp32 2.0.17, carte esp32dev)
# Usage : flags.py <VERIF_DIR> <cpp|c|S|link|libs>  -> fichier de réponse gcc sur la sortie standard
import re, sys, os
T = sys.argv[1]
core = os.path.join(T, 'esp32-2.0.17')
d = {}
for line in open(os.path.join(core, 'platform.txt')):
    line = line.rstrip('\n')
    if not line or line.startswith('#') or '=' not in line: continue
    k, v = line.split('=', 1); d[k.strip()] = v.strip()
d.update({
 'runtime.platform.path': core, 'build.mcu': 'esp32', 'build.tarch': 'xtensa', 'build.target': 'esp32',
 'tools.xtensa-esp32-elf-gcc.path': os.path.join(T, 'xtensa-esp32-elf'),
 'build.f_cpu': '240000000L', 'runtime.ide.version': '10812', 'build.board': 'ESP32_DEV', 'build.arch': 'ESP32',
 'build.variant': 'esp32', 'build.partitions': 'default', 'build.boot': 'dio', 'build.flash_mode': 'dio',
 'build.code_debug': '0', 'build.defines': '', 'build.loop_core': '', 'build.event_core': '',
})
def res(s, depth=0):
    for _ in range(20):
        n = re.sub(r'\{([^{}]+)\}', lambda m: d.get(m.group(1), m.group(0)), s)
        if n == s: break
        s = n
    return s
what = sys.argv[2]
import shlex
def rsp(st):
    toks = shlex.split(st)
    out = []
    for t in toks:
        m = re.match(r'-D(MBEDTLS_CONFIG_FILE|IDF_VER|ARDUINO_BOARD|ARDUINO_VARIANT)=(.*)', t)
        if m: t = '-D%s="%s"' % (m.group(1), m.group(2))
        out.append(t.replace('\\', '\\\\').replace('"', '\\"').replace(' ', '\\ '))
    return '\n'.join(out)
_print = print
def print(x): _print(rsp(x) if what in ('cpp','c','S','link','libs') else x)
if what == 'cpp':
    print(res('{compiler.cpreprocessor.flags} {compiler.cpp.flags} -DF_CPU={build.f_cpu} -DARDUINO={runtime.ide.version} -DARDUINO_{build.board} -DARDUINO_ARCH_{build.arch} -DARDUINO_BOARD="{build.board}" -DARDUINO_VARIANT="{build.variant}" -DARDUINO_PARTITION_{build.partitions} {build.extra_flags}'))
elif what == 'c':
    print(res('{compiler.cpreprocessor.flags} {compiler.c.flags} -DF_CPU={build.f_cpu} -DARDUINO={runtime.ide.version} -DARDUINO_{build.board} -DARDUINO_ARCH_{build.arch} -DARDUINO_BOARD="{build.board}" -DARDUINO_VARIANT="{build.variant}" -DARDUINO_PARTITION_{build.partitions} {build.extra_flags}'))
elif what == 'S':
    print(res('{compiler.cpreprocessor.flags} {compiler.S.flags} -DF_CPU={build.f_cpu} -DARDUINO={runtime.ide.version} -DARDUINO_{build.board} -DARDUINO_ARCH_{build.arch} {build.extra_flags}'))
elif what == 'link':
    print(res('"-L{compiler.sdk.path}/lib" "-L{compiler.sdk.path}/ld" "-L{compiler.sdk.path}/{build.memory_type}" {compiler.c.elf.flags} {build.extra_flags}'))
elif what == 'libs':
    print(res('{compiler.c.elf.libs}'))
else:
    print(res('{' + what + '}'))
