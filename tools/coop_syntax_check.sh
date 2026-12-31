#!/bin/bash
# Local syntax check of the mod's C++ (Linux, no linking; CI does the real build).
# Needs: clang, and Windows headers: apt-get install g++-mingw-w64-i686-win32
# Use: tools/coop_syntax_check.sh ModSDK/CryGame/Coop/CoopOnline.cpp ...
# Known noise: CoopMenu.cpp (CUIWidget / _finddata), XVehicle.cpp (temporary).
root=$(cd "$(dirname "$0")/.." && pwd)/ModSDK
inc=$(mktemp -d); trap 'rm -rf "$inc"' EXIT
python3 - "$root" "$inc" <<'P'
import os,re,glob,sys
root,inc=sys.argv[1]+'/',sys.argv[2]+'/'
dirs=('CryCommon','CryGame','CryGame/Coop'); real={}
for d in dirs:
    for f in os.listdir(root+d):
        if f.lower().endswith(('.h','.inl')): real.setdefault(f.lower(),root+d+'/'+f)
for d in dirs:
    for f in glob.glob(root+d+'/*'):
        if f.lower().endswith(('.h','.cpp','.inl')):
            for m in re.findall(rb'#\s*include\s*[<"]([^>"]+)[>"]',open(f,'rb').read()):
                n=m.decode('latin1').replace('\\','/').split('/')[-1]
                if n.lower() in real and not os.path.exists(inc+n): os.symlink(real[n.lower()],inc+n)
s=open(root+'CryCommon/Cry_Math.h',encoding='latin1').read()
os.remove(inc+'Cry_Math.h')
open(inc+'Cry_Math.h','w',encoding='latin1').write(s.replace('#if defined(_CPU_X86) && defined(_MSC_VER) && !defined(LINUX)','#if 1'))
open(inc+'pre.h','w').write('''#define __forceinline inline
template<class A,class B> inline A min(A a,B b){return a<(A)b?a:(A)b;}
template<class A,class B> inline A max(A a,B b){return a>(A)b?a:(A)b;}
''')
P
for f in "$@"; do
	echo "== $f"
	clang++ --target=i686-w64-mingw32 -fsyntax-only -fms-extensions -fdelayed-template-parsing -w -ferror-limit=300 -std=c++98 \
		-DFC_LOCAL_COOP -DWIN32 -DNDEBUG -DCRYGAME_EXPORTS -include "$inc/pre.h" -I"$inc" -I"$root/CryGame" -I"$root/CryGame/Coop" -I"$root/CryCommon" "$f" 2>&1 \
		| grep -E "error:" | grep -v "^$inc\|^/usr\|^ "
done
