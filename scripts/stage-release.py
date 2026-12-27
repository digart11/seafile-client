"""Stage a Windows distribution using only files in the release inventory."""
from hashlib import file_digest
from pathlib import Path
import shutil
import sys

src = Path(__file__).resolve().parents[1]
root = src.parent
dest = root / 'dist'
if dest.exists():
    sys.exit('Start with an absent dist directory.')
inputs = {}
manifest = src / 'packaging/Windows-x64.sha256'
for line in manifest.read_text(encoding='ascii').splitlines():
    expected, name = line.split('  ', 1)
    relative = Path(name)
    if relative.anchor or '..' in relative.parts or relative in inputs:
        sys.exit(f'Invalid inventory entry: {name}')
    path = root / 'payload' / relative
    if name.startswith('Licenses/'):
        path = src / 'licenses/distribution' / relative.relative_to('Licenses')
    elif name == 'shellext-fix.exe':
        path = root / 'helper' / name
    elif name == 'recovery-check.exe' and (root / 'out' / name).is_file():
        path = root / 'out' / name
    with path.open('rb') as f:
        actual = file_digest(f, 'sha256').hexdigest()
    if actual != expected:
        if name not in ('seafile-applet.exe', 'shellext-fix.exe', 'recovery-check.exe'):
            sys.exit(f'Unexpected SHA-256 for {name}')
        print(f'Locally rebuilt {name} differs from the distributed binary: {actual}')
    inputs[relative] = path

dest.mkdir()
for relative, path in inputs.items():
    target = dest / relative
    target.parent.mkdir(parents=True, exist_ok=True)
    shutil.copyfile(path, target)
print(f'Staged {len(inputs)} files in {dest}')
