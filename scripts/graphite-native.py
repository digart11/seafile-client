"""Build a separate x64 daemon from its corresponding source, using the packaged runtime for imports."""
from pathlib import Path as P
import subprocess as sp, os, re, sys, xml.etree.ElementTree as ET
src=P.cwd()
base=src.parent
sdk_root=P(os.environ.get('GRAPHITE_SDK_ROOT',base))
qt=sdk_root/'sdk/Qt'
native=sdk_root/'sdk/Library'
payload=base/'payload'
out=base/'daemon-rc4'
out.mkdir(exist_ok=True)
os.environ['PATH']=str(qt/'bin')+';'+os.environ['PATH']
def run(*a):
    sp.run([str(x) for x in a],check=True)

def items(name,proj=P('seafile-client.vcxproj')):
    return [proj.parent/e.get('Include') for e in ET.parse(proj).iterfind('.//{*}'+name) if e.get('Include')]
def stale(f,target):
    return not target.exists() or f.stat().st_mtime>target.stat().st_mtime
libs=[]
for name in 'glib-2.0-0 gobject-2.0-0 gio-2.0-0 jansson sqlite3 libssl-3-x64 libcrypto-3-x64 z libsearpc libcurl argon2 event_core event_extra getopt pthreadVC3 uv websockets'.split():
    dll=payload/(name+'.dll')
    lib=out/(name+'.lib')
    if stale(dll,lib):
        symbols=sp.check_output(['dumpbin','/exports',dll],text=True,errors='replace')
        syms=re.findall(r'^\s+\d+\s+[A-F0-9]+\s+[A-F0-9]+\s+(\w+)',symbols,re.M)
        assert syms,name
        definition=lib.with_suffix('.def')
        definition.write_text('LIBRARY '+dll.name+'\nEXPORTS\n'+'\n'.join(syms))
        run('lib','/nologo','/machine:x64','/def:'+str(definition),'/out:'+str(lib))
    libs.append(lib)

if 'imports' in sys.argv: sys.exit(0)

tree=base/'engine-rc4'
n=sdk_root/'nsdk'
includes=[base/'libsearpc/lib',tree,tree/'common',tree/'lib',tree/'daemon',tree/'include',
    n/'pthreads',n/'getopt-win32/src',n/'argon2/include',n/'curl/include',n/'libevent/include',n/'evt/include',
    n/'libwebsockets/include',n/'lws',n/'lws/include',n/'libuv/include',native/'include',native/'include/glib-2.0',native/'lib/glib-2.0/include']
for header in [n/'lws/lws_config.h',n/'evt/include/event2/event-config.h']:
    assert header.exists(),header
cpp=items('ClCompile',tree/'seafile.vcxproj')
flags=['/nologo','/std:c11','/MD','/Z7','/utf-8','/O2','/Gy','/Gw','/W1','/c','/MP8','/DWIN32','/DNDEBUG','/DUNICODE','/DWIN32_LEAN_AND_MEAN','/DSEAFILE_CLIENT','/DPACKAGE_VERSION="9.0.22"','/D_CRT_SECURE_NO_WARNINGS','/Fo'+str(out)+'\\']
objs=[out/(p.stem+'.obj') for p in cpp]
assert len(set(objs))==len(objs)
run('cl',*flags,*['/I'+str(p) for p in includes],*cpp)
link=[*objs,*libs]+[m+'.lib' for m in 'ws2_32 psapi rpcrt4 crypt32 advapi32 user32 shell32 ole32 shlwapi iphlpapi'.split()]
(out/'link.rsp').write_text('\n'.join(str(x) for x in link))
target='seaf-daemon'
run('link','/nologo','/subsystem:console','/opt:ref,icf','/incremental:no','/debug:full','/pdbaltpath:%_PDB%','/pdb:'+str(out/(target+'.pdb')),'/out:'+str(out/(target+'.exe')),'@'+str(out/'link.rsp'))
