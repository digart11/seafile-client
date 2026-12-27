from pathlib import Path as P
import re,hashlib,subprocess as sp,concurrent.futures as cf,json,shutil
d=P('../nsdk').resolve()
d.mkdir(exist_ok=True)
def fetch(url,target):
    if not target.exists():sp.run(['curl.exe','-fLsS','--proto','=https','--proto-redir','=https','--max-time','45','--retry','1',url,'-o',str(target)],check=True)
def get(port):
    for f in ['portfile.cmake','vcpkg.json']:
        fetch('https://raw.githubusercontent.com/microsoft/vcpkg/9e593bb18ea69cc5095e012465dcd675a822ed0d/ports/'+port+'/'+f,d/(port+'-'+f))
    s=(d/(port+'-portfile.cmake')).read_text()
    if port=='libwebsockets':s=P('../engine-rc4/seafile-ports/libwebsockets/portfile.cmake').read_text()
    def field(key):return re.search(r'\b'+key+r'\s+"?([^"\s]+)',s).group(1)
    metadata=json.loads((d/(port+'-vcpkg.json')).read_text())
    ver=metadata.get('version') or metadata['version-semver']
    if port=='pthreads':
        url='https://downloads.sourceforge.net/project/pthreads4w/pthreads4w-code-v3.0.0.zip'
    else:
        ref=field('REF').replace('$'+'{curl_version}','curl-8_21_0').replace('$'+'{VERSION}',ver)
        url='https://codeload.github.com/'+field('REPO')+'/tar.gz/'+ref
    print(port,url,flush=True)
    f=d/(port+'.zip' if port=='pthreads' else port+'.tar.gz')
    fetch(url,f)
    got=hashlib.sha512(f.read_bytes()).hexdigest()
    if got!=field('SHA512'):raise ValueError((port,got))
    dest=d/port
    dest.mkdir(exist_ok=True)
    sp.run(['tar.exe','--exclude=*/minimal-examples/*','-xf',str(f),'-C',str(dest),'--strip-components','1'],check=True)
    print('verified',port,flush=True)
with cf.ThreadPoolExecutor(7) as pool:
    work=[pool.submit(get,n) for n in ['libevent','curl','libwebsockets','libuv','getopt-win32','argon2','pthreads']]
    for fut in work:
        fut.result()
