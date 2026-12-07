# Windows headers #include names with the wrong case; Linux is case-sensitive.
# Make OUT/<name> symlinks for every included name that only matches case-insensitively.
import os, re, sys
out, dirs = sys.argv[1], sys.argv[2:]
os.makedirs(out, exist_ok=True)
files = {}  # lower name -> real path (first dir wins, same as -I order)
for d in dirs:
    for f in os.listdir(d):
        files.setdefault(f.lower(), os.path.join(d, f))
inc = re.compile(rb'^\s*#\s*include\s*[<"]([^>"]+)[>"]', re.M)
names = set()
for d in dirs:
    for f in os.listdir(d):
        p = os.path.join(d, f)
        if os.path.isfile(p):
            names |= {m.decode(errors='ignore') for m in inc.findall(open(p, 'rb').read())}
made = 0
for n in names:
    n = n.replace('\\', '/')
    if '/' in n or any(os.path.exists(os.path.join(d, n)) for d in dirs):
        continue
    real = files.get(n.lower())
    if real and not os.path.lexists(os.path.join(out, n)):
        os.symlink(real, os.path.join(out, n)); made += 1
print(f'{made} case symlinks in {out}')
