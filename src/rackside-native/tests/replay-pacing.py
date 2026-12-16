# SPDX-License-Identifier: GPL-3.0-or-later
"""Check recorded scheduler decisions using the C policy, including warm-up."""
from pathlib import Path
import sys
import subprocess
from collections import defaultdict

def main():
    binary=Path(sys.argv[1]).resolve()
    for arg in sys.argv[2:]:
        rows=defaultdict(dict)
        for row in Path(arg).read_text().splitlines():
            key,n,t,v=row.split()
            if key in ('J','E','R'):
                rows[key][int(n)]=(int(t),int(v))
        if not rows['J'] or rows['J'].keys()!=rows['E'].keys():
            raise ValueError(f'{arg}: expected adaptive timing data')
        feed=''.join(f"{i} {rows['R'][i][0]} {t} {flags} {rows['E'][i][1]}\n"
                     for i,(t,flags) in rows['J'].items())
        result=subprocess.run([binary],input=feed,text=True,capture_output=True)
        if result.returncode:
            raise ValueError(f'{arg}: {result.stderr}')
        print(Path(arg).name, result.stdout.strip())

if __name__=='__main__':
    main()
