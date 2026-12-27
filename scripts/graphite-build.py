"""Build x64 from the existing project lists, using the staged release runtime for imports."""
from pathlib import Path as P
import subprocess as sp, os, re, sys, xml.etree.ElementTree as ET
src=P.cwd()
base=src.parent
sdk_root=P(os.environ.get('GRAPHITE_SDK_ROOT',base))
qt=sdk_root/'sdk/Qt'
native=sdk_root/'sdk/Library'
payload=base/'payload'
out=base/'out'
out.mkdir(exist_ok=True)
os.environ['PATH']=str(qt/'bin')+';'+os.environ['PATH']
def run(*a):
    sp.run([str(x) for x in a],check=True)

def items(name,proj=P('seafile-client.vcxproj')):
    return [proj.parent/e.get('Include') for e in ET.parse(proj).iterfind('.//{*}'+name) if e.get('Include')]
def stale(f,target):
    return not target.exists() or f.stat().st_mtime>target.stat().st_mtime
libs=[]
for name in 'glib-2.0-0 gobject-2.0-0 gio-2.0-0 jansson sqlite3 libssl-3-x64 libcrypto-3-x64 z libsearpc WinSparkle'.split():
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
modules='Core Gui Widgets Network Core5Compat WebEngineCore WebEngineWidgets WebChannel Positioning Quick Qml OpenGL PrintSupport QuickWidgets'.split()
inc=[out,'.','src','third_party/quazip','third_party/QtAwesome','third_party/WinSparkle-0.5.3/include','../libsearpc/lib','../seafile',native/'include',native/'include/glib-2.0',native/'lib/glib-2.0/include',qt/'include']+[qt/'include'/('Qt'+m) for m in modules]
defines='NDEBUG QT_NO_DEBUG _WINDOWS WIN32 _WIN32 WIN32_LEAN_AND_MEAN HAVE_SHIBBOLETH_SUPPORT QUAZIP_BUILD SEAFILE_CLIENT_VERSION=9.0.22'.split()
defines+=['QT_'+m.upper()+'_LIB' for m in modules]
flags=['-I'+str(p) for p in inc]+['-D'+d for d in defines]
for ts in P('i18n').glob('*.ts'):
    qm=ts.with_suffix('.qm')
    if stale(ts,qm):run('lrelease','-silent',ts,'-qm',qm)
for f in items('QtUic'):
    target=out/('ui_'+f.stem+'.h')
    if stale(f,target):run('uic',f,'-o',target)
cpp=items('ClCompile')+items('ClCompile',P('third_party/quazip/quazip.vcxproj'))
cpp.append(P('third_party/quazip/quachecksum32.cpp'))
for f in items('QtRcc'):
    target=out/('qrc_'+f.stem+'.cpp')
    if stale(f,target) or any(stale(f.parent/e.text,target) for e in ET.parse(f).iter('file')):
        run('rcc','-name',f.stem.replace('-','_'),f,'-o',target)
    cpp.append(target)
for f in items('QtMoc'):
    target=out/('moc_'+f.stem+'.cpp')
    if stale(f,target):run('moc',*flags,f,'-o',target)
    cpp.append(target)
run('rc','/nologo','/fo',out/'app.res','seafile-client.rc')
objs=[out/(p.stem+'.obj') for p in cpp]
assert len(set(objs))==len(objs)
pending=[p for p,o in zip(cpp,objs) if stale(p,o) or 'all' in sys.argv or len(sys.argv)==1 or p.stem in sys.argv]
if pending:
    rsp=out/'compile.rsp'
    rsp.write_text('\n'.join(flags+[str(p) for p in pending]))
    run('cl','/nologo','/c','/std:c++17','/Zc:__cplusplus','/permissive-','/EHsc','/MD','/O2','/Gy','/Gw','/Z7','/utf-8','/MP10','/W1','/bigobj','/Fo'+str(out)+'\\','@'+str(rsp))
link=[*objs,*libs,out/'app.res']+[qt/'lib'/('Qt6'+m+'.lib') for m in modules+['EntryPoint']]
link+=[n+'.lib' for n in 'user32 ole32 oleaut32 uuid gdi32 comdlg32 netapi32 wininet urlmon psapi ws2_32 shlwapi mpr crypt32 rpcrt4 winspool cldapi dwmapi advapi32 shell32 version winmm comctl32 userenv wtsapi32'.split()]
(out/'link.rsp').write_text('\n'.join(str(x) for x in link))
run('link','/nologo','/subsystem:windows','/implib:'+str(out/'seafile-applet.lib'),'/opt:ref,icf','/incremental:no','/debug:full','/pdbaltpath:%_PDB%','/pdb:'+str(out/'seafile-applet.pdb'),'/out:'+str(payload/'seafile-applet.exe'),'@'+str(out/'link.rsp'))
