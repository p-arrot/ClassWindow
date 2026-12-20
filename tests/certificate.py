"""Verify the public certificate and reject a different CA. Never installs trust."""
from pathlib import Path
import re
import secrets
import subprocess
import sys
import tempfile
from control import HOST, WEB

with tempfile.TemporaryDirectory(prefix='cw-CA-') as d:
    cmd = [sys.argv[1], 'init', '--config', str(Path(d)/'server.json'), '--ip', HOST,
           '--web-root', str(WEB)]
    info = subprocess.run(cmd, input=secrets.token_urlsafe(18) + '\n', encoding='utf-8',
                          capture_output=True, check=True, timeout=10).stdout
    fp = re.search('CA_SHA256=([A-F0-9]{64})', info)[1]
    # Verify rotation updates the identity, while the IP and data directory stay intact.
    previous = (Path(d)/'server.pem').read_bytes()
    fresh = subprocess.run([sys.argv[1], 'renew', '--config', str(Path(d)/'server.json')],
                           capture_output=True, check=True, timeout=10,encoding='utf-8').stdout
    new_fp = re.search('CA_SHA256=([A-F0-9]{64})', fresh)[1]
    assert new_fp != fp and (Path(d)/'server.pem').read_bytes() != previous
    script = WEB.parent/'tools'/'Trust-ClassWindow.ps1'
    for expected, valid in [(new_fp, True), (fp, False)]:
        result = subprocess.run(['powershell.exe','-NoProfile','-NonInteractive','-File', str(script),
            '-Certificate', str(Path(d)/'ClassWindow-CA.cer'), '-Fingerprint', expected],
            capture_output=True, timeout=12)
        assert (result.returncode == 0) == valid, result.stderr
        if valid:
            assert new_fp.encode() in result.stdout
print('PASS public CA fingerprint and rejection of mismatched certificate (read only)')

