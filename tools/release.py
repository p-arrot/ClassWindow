"""Collect only release assets and source files. No live server or desktop state."""
import argparse
import hashlib
from pathlib import Path
import re
import tempfile
from zipfile import ZipFile, ZIP_DEFLATED

ROOT = Path(__file__).resolve().parents[1]
OUT = ROOT / 'output'
parser = argparse.ArgumentParser()
parser.add_argument('--kit', type=Path, default=Path(tempfile.gettempdir())/'classwindow-kit')
options = parser.parse_args()
version = re.search(r'project\(ClassWindow VERSION ([0-9.]+)', (ROOT/'CMakeLists.txt').read_text())[1]
name = 'ClassWindow-' + version
source = OUT / (name + '-Source.zip')
deploy = OUT / (name + '-Windows-x64.zip')


def sha(path):
    return hashlib.sha256(path.read_bytes()).hexdigest()


def archive(path, files):
    with ZipFile(path, 'w', compression=ZIP_DEFLATED, compresslevel=7) as z:
        for key, value in sorted(files.items()):
            if value.is_symlink():
                raise ValueError('No symbolic links in archive')
            z.write(value, key)
    with ZipFile(path) as z:
        assert z.testzip() is None
        assert set(files) == set(z.namelist())
        for key, value in files.items():
            assert hashlib.sha256(z.read(key)).hexdigest() == sha(value)
    print(f'{path.name}: {len(files)} entries verified ({path.stat().st_size:,} bytes)')


deploy_files = [OUT / f'ClassWindow-{r}-Setup.exe' for r in ['Server','Classroom','Teacher']]
deploy_files += [OUT/'Trust-ClassWindow.ps1', OUT/'pdf'/'部署及使用说明.pdf']
assert sha(OUT/'Trust-ClassWindow.ps1') == sha(ROOT/'tools'/'Trust-ClassWindow.ps1')
contents = {p.relative_to(OUT).as_posix():p for p in deploy_files}
checks = OUT / 'SHA256SUMS.txt'
checks.write_text(''.join(f'{sha(p)}  {k}\n' for k,p in sorted(contents.items())), encoding='utf-8')
contents[checks.name] = checks
archive(deploy, contents)

include = ['.gitignore','.gitattributes','CMakeLists.txt', 'README.md','config/server.example.json','design/*-approved.png',
           'desktop/*.cpp','desktop/*.hpp','desktop/app.*','desktop/*.mjs','desktop/CMakeLists.txt',
           'desktop/third_party/webview2/**/WebView2*','desktop/third_party/webview2/**/libWebView2Loader.a',
           'desktop/third_party/webview2/*.txt','docs/*.md','docs/guide.html','docs/screenshots/*.png',
           'server/CMakeLists.txt','server/*.cpp','server/*.hpp','server/vendor/*.h','server/vendor/*.hpp',
           'server/vendor/*.inl','server/vendor/*.c','server/vendor/LICENSE.*',
           'tests/*.py','tools/*.ps1','tools/*.py','packaging/*.nsi','packaging/*.nsh','packaging/*.py',
           'packaging/*.ps1','third_party/*-LICENSE','third_party/libjuice-1.7.6.tar.gz',
           'web/*.html','web/assets/*.css','web/assets/*.js','web/assets/classroom.png','web/room/*.js','web/room/*.css']
sources = {p.relative_to(ROOT).as_posix():p for pattern in include for p in ROOT.glob(pattern) if p.is_file()}
for k in sources:
    if k.lower().endswith(('.pfx','.pem','.cer','.key','.db','.sqlite3','.bin','.log','.exe')):
        raise ValueError('Unexpected source asset ' + k)
required = ['desktop/third_party/webview2/lib/x64/WebView2Loader.dll',
            'desktop/third_party/webview2/include/WebView2.h','desktop/third_party/webview2/lib/x64/libWebView2Loader.a',
            'desktop/main.cpp','server/main.cpp','web/teacher.html','web/classroom.html','tools/build.ps1',
            'server/vendor/civetweb.c','docs/VALIDATION.md','tools/release.py']
assert all(k in sources for k in required)
build_script = (ROOT/'tools/build.ps1').read_text(encoding='utf-8')
dependencies = re.findall(r"'(mingw-w64-[^']+\.zst)'",build_script) + ['nsis.zip']
assert len(dependencies)==3
for f in dependencies:
    p = options.kit / f
    assert sha(p).upper() in build_script, f'Unverified dependency {f}'
    sources['build-kit/'+f] = p
archive(source, sources)
(OUT/'ARCHIVES-SHA256.txt').write_text(''.join(f'{sha(p)}  {p.name}\n' for p in (deploy,source)),encoding='utf-8')

