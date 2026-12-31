#!/usr/bin/env python3
"""Puts the file transfer page (src/files/) into a header, so that src/files.c carries it in itself.
usage: embed_page.py <output folder>"""
import os, sys
src = os.path.dirname(os.path.abspath(__file__)) + '/../src/files/'
os.makedirs(sys.argv[1], exist_ok=True)
with open(sys.argv[1] + '/files_page.h', 'w') as out:
    for name, file in (('page_html', 'index.html'), ('page_js', 'app.js'), ('page_css', 'app.css')):
        data = open(src + file, 'rb').read()
        rows = (','.join(map(str, data[i:i + 24])) for i in range(0, len(data), 24))
        out.write('static const unsigned char %s[] = {\n%s\n};\n' % (name, ',\n'.join(rows)))
