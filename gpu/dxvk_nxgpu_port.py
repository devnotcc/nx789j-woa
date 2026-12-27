# Changes to a fresh copy of DXVK 3.2.1 for our Windows ARM64 build. Run inside the tree.
def edit(p,*rs):
    s=open(p).read()
    for a,b in rs:
        assert s.count(a)==1,(p,a[:60],s.count(a)); s=s.replace(a,b)
    open(p,'w').write(s)
s=open('meson.build').read()
if "'-msse'," in s:
    edit('meson.build',("  '-msse',\n  '-msse2',\n  '-msse3',\n  '-mfpmath=sse',\n",""))
