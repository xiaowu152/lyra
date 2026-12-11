#!/bin/bash
# SPDX-License-Identifier: MIT
# fetch-x11.sh - assemble the X11 layer that Lyra's window manager speaks to.
#
# Every pixel of the desktop is ours; X is only the wire between lyra-wm
# and the applications.  That still needs a server, a client library, a
# keyboard map and a font path.  The cheapest honest way to get a working
# set is to take Ubuntu 24.04's own packages and keep only the files those
# binaries actually reach.
#
# The package list is pinned by URL *and* checksum.  Mirrors roll their
# pool forward, so a list of names is not enough: the index says 8.9 while
# the pool has already moved on to 8.12, and nine packages 404 on the next
# build.  A pinned list builds the same tree a year from now.
#
#   tools/fetch-x11.sh                 # download to build/x11-debs
#   LYRA_DEB_CACHE=/some/dir tools/fetch-x11.sh
set -e
cd "$(dirname "$0")/.."

DEBS=${LYRA_DEB_CACHE:-build/x11-debs}
FULL=build/x11-full
OUT=vendor/x11
LIST=tools/x11-pkgs.txt

mkdir -p "$DEBS"

# ---------------------------------------------------------------- fetch
while read -r sum url; do
    [ -n "$url" ] || continue
    f="$DEBS/$(basename "$url")"
    if [ ! -f "$f" ]; then
        echo "get    $(basename "$f")"
        curl -fsSL --retry 3 --connect-timeout 20 -o "$f.part" "$url"
        mv "$f.part" "$f"
    fi
    echo "$sum  $f" | sha256sum -c - >/dev/null || {
        echo "checksum mismatch: $f" >&2
        exit 1
    }
done < "$LIST"

# ---------------------------------------------------------------- unpack
rm -rf "$FULL"
mkdir -p "$FULL"
while read -r sum url; do
    [ -n "$url" ] || continue
    dpkg-deb -x "$DEBS/$(basename "$url")" "$FULL"
done < "$LIST"

# ---------------------------------------------------------------- keep
# What the session needs, named rather than discovered: the server and its
# modules, four programs, the keyboard map, and the bitmap fonts xterm
# asks for by the name "fixed".
rm -rf "$OUT"
mkdir -p "$OUT/usr/lib" "$OUT/usr/bin" "$OUT/usr/share" "$OUT/etc/X11" "$OUT/lib64"

cp -a "$FULL/usr/lib/xorg" "$OUT/usr/lib/"
for b in xterm xkbcomp xeyes; do
    [ -e "$FULL/usr/bin/$b" ] && cp -a "$FULL/usr/bin/$b" "$OUT/usr/bin/"
done
# glamor wants libgbm and a working GL stack.  The modesetting driver falls
# back to its own shadow framebuffer without it, which is exactly what a
# machine with no GPU driver should be doing.
rm -f "$OUT/usr/lib/xorg/modules/libglamoregl.so"
cp -a "$FULL/usr/share/X11" "$OUT/usr/share/"           # xkb keymap
mkdir -p "$OUT/usr/share/fonts/X11"
cp -a "$FULL/usr/share/fonts/X11/misc" "$OUT/usr/share/fonts/X11/"
rm -rf "$OUT/usr/share/X11/xorg.conf.d"

# ---------------------------------------------------------------- closure
# readelf instead of ldd: these libraries belong to another libc than the
# build host's, and ldd would try to run them.
declare -A where
while IFS= read -r p; do
    where["$(basename "$p")"]="$p"
done < <(find "$FULL" \( -type f -o -type l \) -name '*.so*' | sort)

declare -A done_lib
copy_one() {
    local src=$1 rel
    [ -e "$src" ] || [ -L "$src" ] || return 0
    rel=${src#"$PWD"/}
    rel=${rel#"$FULL"/}
    mkdir -p "$OUT/$(dirname "$rel")"
    cp -a "$src" "$OUT/$rel"
    if [ -L "$src" ]; then
        # follow the chain one link at a time: libFoo.so.7 -> libFoo.so.7.0.0
        # has to keep its middle link, and readlink -f would skip it
        local t
        t=$(readlink "$src")
        case "$t" in
        /*) copy_one "$t" ;;
        *)  copy_one "$(dirname "$src")/$t" ;;
        esac
    fi
}

queue=()
while IFS= read -r f; do queue+=("$f"); done < <(find "$OUT/usr/bin" "$OUT/usr/lib/xorg" -type f)
i=0
while [ "$i" -lt "${#queue[@]}" ]; do
    f=${queue[$i]}; i=$((i + 1))
    while IFS= read -r need; do
        [ -n "$need" ] || continue
        [ -n "${done_lib[$need]}" ] && continue
        done_lib[$need]=1
        src=${where[$need]}
        if [ -z "$src" ]; then
            echo "warn   no package brings $need (needed by $(basename "$f"))" >&2
            continue
        fi
        copy_one "$src"
        queue+=("$OUT/${src#"$FULL"/}")
    done < <(readelf -d "$f" 2>/dev/null | sed -n 's/.*(NEEDED).*\[\(.*\)\]/\1/p')
done

# the loader itself: static Lyra binaries never look for it, every X
# program does
for l in lib64/ld-linux-x86-64.so.2 lib/x86_64-linux-gnu/ld-linux-x86-64.so.2; do
    if [ -e "$FULL/$l" ] || [ -L "$FULL/$l" ]; then
        mkdir -p "$OUT/$(dirname "$l")"
        cp -a "$FULL/$l" "$OUT/$l"
    fi
done
# keep the loader's real file next to the link
if [ -L "$OUT/lib64/ld-linux-x86-64.so.2" ]; then
    copy_one "$(readlink -f "$FULL/lib64/ld-linux-x86-64.so.2")"
fi

# ---------------------------------------------------------------- check
missing=0
while IFS= read -r f; do
    while IFS= read -r need; do
        [ -n "$need" ] || continue
        src=${where[$need]}
        if [ -z "$src" ]; then
            echo "MISSING $need (needed by $(basename "$f"))" >&2
            missing=1
        elif [ ! -e "$OUT/${src#"$FULL"/}" ]; then
            echo "MISSING ${src#"$FULL"/}" >&2
            missing=1
        fi
    done < <(readelf -d "$f" 2>/dev/null | sed -n 's/.*(NEEDED).*\[\(.*\)\]/\1/p')
done < <(find "$OUT" -type f)

[ "$missing" = 0 ] || { echo "the closure is incomplete" >&2; exit 1; }

# The target root has a real /lib holding the kernel modules - it cannot
# also be Ubuntu's symlink to /usr/lib.  So the libraries go where the
# loader looks first, and the interpreter link is made by hand: every ELF
# in this tree names /lib64/ld-linux-x86-64.so.2 and nothing else.
mkdir -p "$OUT/lib/x86_64-linux-gnu" "$OUT/lib64"
if [ -d "$OUT/usr/lib/x86_64-linux-gnu" ]; then
    mv "$OUT"/usr/lib/x86_64-linux-gnu/* "$OUT/lib/x86_64-linux-gnu"/
    rmdir "$OUT/usr/lib/x86_64-linux-gnu"
    ln -sfn /lib/x86_64-linux-gnu "$OUT/usr/lib/x86_64-linux-gnu"
fi
ln -sfn /lib/x86_64-linux-gnu/ld-linux-x86-64.so.2 "$OUT/lib64/ld-linux-x86-64.so.2"

echo "x11    : $(find "$OUT" -type f | wc -l) files, $(du -sh "$OUT" | cut -f1)"
echo "server : $OUT/usr/lib/xorg/Xorg"
