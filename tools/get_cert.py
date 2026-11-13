"""The head unit's certificate and key for Android Auto's TLS (hu_cert.pem, hu_key.pem beside this script): taken
from aasdk's source (f1xpl/aasdk, src/Messenger/Cryptor.cpp - a unit's certificate signed by Google, published there).
Not kept in this repo; run once before aa_bench.py.

    python get_cert.py
"""
import os
import re
import urllib.request

URL = 'https://raw.githubusercontent.com/f1xpl/aasdk/master/src/Messenger/Cryptor.cpp'
HERE = os.path.dirname(os.path.abspath(__file__))


def grab(source, name):
    """A C++ string constant of PEM text (lines ending in \\n\\ ) back to the PEM."""
    body = re.search(name + r' = "(.*?)";', source, re.S).group(1)
    lines = [ln.rstrip('\\').replace('\\n', '') for ln in body.split('\n')]
    return '\n'.join(ln for ln in lines if ln) + '\n'


def main():
    source = urllib.request.urlopen(URL, timeout=30).read().decode()
    for name, fn in (('cCertificate', 'hu_cert.pem'), ('cPrivateKey', 'hu_key.pem')):
        with open(os.path.join(HERE, fn), 'w', newline='\n') as f:
            f.write(grab(source, name))
        print(fn)


if __name__ == '__main__':
    main()
