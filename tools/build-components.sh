#!/bin/bash
# SPDX-License-Identifier: MIT
# Build the optional components and pack them into the on-disc repository.
#
#   components/<name>/   <- staging tree, exactly what the user gets
#   repo/index           <- one line per component, parsed by lyrapkg
#   repo/pkgs/*.lpkg     <- the payloads (a tar.gz with a manifest inside)
#
# Everything is built with musl and linked statically: the base system has no
# shared libraries at all, so a component has to be a single self-contained
# file (or a tree of data files) and nothing else.
set -e
cd "$(dirname "$0")/.."

SRC=$PWD/build/components-src
WORK=$PWD/build/components
OUT=$PWD/build/components-out
REPO=$PWD/repo
PREFIX=$WORK/root

mkdir -p "$SRC" "$OUT" "$REPO/pkgs" "$PREFIX"

CC="musl-gcc"
export CC
export CFLAGS="-Os -idirafter /usr/include -fno-asynchronous-unwind-tables -fno-unwind-tables"
export LDFLAGS="-static"

have() { [ -x "$OUT/$1/bin/$2" ]; }

# ---------------------------------------------------------------- zlib
build_zlib() {
    [ -f "$OUT/zlib.done" ] && return
    cd "$SRC" && rm -rf zlib-1.3.1 && tar xzf zlib-1.3.1.tar.gz && cd zlib-1.3.1
    ./configure --static --prefix="$PREFIX" >/dev/null
    make -j"$(nproc)" >/dev/null 2>&1
    make install >/dev/null 2>&1
    touch "$OUT/zlib.done"
}

# ---------------------------------------------------------------- ncurses
build_ncurses() {
    [ -f "$OUT/ncurses.done" ] && return
    cd "$SRC" && rm -rf ncurses-6.5 && tar xzf ncurses-6.5.tar.gz && cd ncurses-6.5
    # --with-fallbacks bakes vt100/xterm/linux into the library, so the target
    # system does not need /usr/share/terminfo at all.
    ./configure --prefix="$PREFIX" --with-shared=no --with-normal=yes \
        --without-debug --without-ada --without-cxx --without-cxx-binding \
        --without-manpages --without-progs --without-tests \
        --with-fallbacks=vt100,xterm,linux,screen \
        --disable-stripping >/dev/null
    make -j"$(nproc)" >/dev/null 2>&1
    make install >/dev/null 2>&1
    # some configure scripts always add -ltinfo; ours is not split out of
    # libncursesw, so point the name at it instead of rebuilding ncurses
    [ -f "$PREFIX/lib/libtinfo.a" ] || ln -sf libncursesw.a "$PREFIX/lib/libtinfo.a"
    touch "$OUT/ncurses.done"
}

# ---------------------------------------------------------------- lua
build_lua() {
    have lua lua && return
    cd "$SRC" && rm -rf lua-5.4.7 && tar xzf lua-5.4.7.tar.gz && cd lua-5.4.7
    make -j"$(nproc)" generic CC="$CC -Os -static -idirafter /usr/include" >/dev/null 2>&1
    mkdir -p "$OUT/lua/bin"
    cp src/lua "$OUT/lua/bin/"
    strip -s "$OUT/lua/bin/lua"
}

# ---------------------------------------------------------------- sqlite
build_sqlite() {
    have sqlite sqlite3 && return
    cd "$SRC" && rm -rf sqlite-autoconf-3460100 && tar xzf sqlite-autoconf-3460100.tar.gz
    cd sqlite-autoconf-3460100
    ./configure --disable-shared --enable-static --prefix="$PREFIX" \
        --disable-readline CC="$CC" CFLAGS="$CFLAGS" LDFLAGS="$LDFLAGS" >/dev/null
    make -j"$(nproc)" sqlite3 >/dev/null 2>&1 || { echo "sqlite build failed"; exit 1; }
    mkdir -p "$OUT/sqlite/bin"
    cp sqlite3 "$OUT/sqlite/bin/"
    strip -s "$OUT/sqlite/bin/sqlite3"
}

# ---------------------------------------------------------------- tcc
build_tcc() {
    have tcc tcc && return
    cd "$SRC" && rm -rf tcc-0.9.27 && tar xjf tcc-0.9.27.tar.bz2 && cd tcc-0.9.27
    ./configure --cc="$CC" --extra-cflags="-Os" --disable-static >/dev/null 2>&1 || \
    ./configure --cc="$CC" --extra-cflags="-Os" >/dev/null
    make -j"$(nproc)" tcc >/dev/null 2>&1
    mkdir -p "$OUT/tcc/bin" "$OUT/tcc/lib/tcc"
    cp tcc "$OUT/tcc/bin/"
    # the runtime headers and the include path are what make tcc usable
    make install prefix="$OUT/tcc" >/dev/null 2>&1 || true
    strip -s "$OUT/tcc/bin/tcc"
}

# ---------------------------------------------------------------- dropbear
build_dropbear() {
    [ -x "$OUT/dropbear/sbin/dropbear" ] && return
    cd "$SRC" && rm -rf dropbear-2024.86 && tar xjf dropbear-2024.86.tar.bz2 && cd dropbear-2024.86
    ./configure --disable-zlib --disable-syslog --disable-lastlog \
        --disable-utmp --disable-utmpx --disable-wtmp --disable-wtmpx \
        --without-pam CC="$CC" >/dev/null
    make -j"$(nproc)" PROGRAMS="dropbear dbclient dropbearkey scp" >/dev/null 2>&1
    mkdir -p "$OUT/dropbear/bin" "$OUT/dropbear/sbin" "$OUT/dropbear/etc/dropbear"
    cp dropbear "$OUT/dropbear/sbin/"
    for b in dbclient dropbearkey scp; do cp "$b" "$OUT/dropbear/bin/"; done
    strip -s "$OUT/dropbear/sbin/dropbear" "$OUT/dropbear/bin/"* 2>/dev/null || true
    chmod 700 "$OUT/dropbear/etc/dropbear"
}

# ---------------------------------------------------------------- nano
build_nano() {
    have nano nano && return
    build_ncurses
    cd "$SRC" && rm -rf nano-8.2 && tar xJf nano-8.2.tar.xz && cd nano-8.2
    ./configure --prefix="$OUT/nano" --disable-nls CC="$CC" \
        CPPFLAGS="-I$PREFIX/include/ncursesw -I$PREFIX/include" \
        CFLAGS="$CFLAGS -I$PREFIX/include/ncursesw -I$PREFIX/include" \
        LDFLAGS="-static -L$PREFIX/lib" LIBS="-lncursesw" >/dev/null
    make -C lib -j"$(nproc)" >/dev/null 2>&1
    make -C src -j"$(nproc)" nano >/dev/null 2>&1 || { echo "nano build failed"; exit 1; }
    mkdir -p "$OUT/nano/bin"
    cp src/nano "$OUT/nano/bin/"
    strip -s "$OUT/nano/bin/nano"
}

build_zlib
build_ncurses
build_nano
build_lua
build_sqlite
build_tcc
build_dropbear

# ---------------------------------------------------------------- pack
pack() {
    name=$1; ver=$2; cat=$3; sum=$4
    d=$OUT/$name
    [ -d "$d" ] || { echo "skip $name (not built)"; return; }

    # The manifest is what makes a tarball a package: the launcher entry
    # and the kind of program, instead of a case statement in lyrapkg.
    case "$name" in
        nano)     exe=/bin/nano;     typ=tui ;;
        sqlite)   exe=/bin/sqlite3;  typ=tui ;;
        lua)      exe=/bin/lua;      typ=cli ;;
        tcc)      exe=/bin/tcc;      typ=cli ;;
        dropbear) exe=/bin/dropbear; typ=cli ;;
        *)        exe=;              typ=cli ;;
    esac
    mkdir -p "$d/usr/share/lyrapkg"
    printf 'name=%s\nversion=%s\narch=x86_64\nentry=%s\ntype=%s\n' \
        "$name" "$ver" "$exe" "$typ" > "$d/usr/share/lyrapkg/$name.manifest"

    t="$REPO/pkgs/$name-$ver.lpkg"
    rm -f "$t" "$REPO/pkgs/$name-$ver.tar.gz"
    (cd "$d" && tar --owner=0 --group=0 -czf "$t" .)
    bytes=$(stat -c%s "$t")
    sha=$(sha256sum "$t" | cut -d' ' -f1)
    printf '%s|%s|%s|%s|%s|%s\n' "$name" "$ver" "$bytes" "$sha" "$cat" "$sum"
}

: > "$REPO/index"
pack nano      8.2      editors  "nano text editor with syntax highlighting"      >> "$REPO/index"
pack lua       5.4.7    dev      "Lua 5.4 interpreter"            >> "$REPO/index"
pack sqlite    3.46.1   dev      "SQLite command line shell"            >> "$REPO/index"
pack tcc       0.9.27   dev      "Tiny C Compiler, build C on the machine"            >> "$REPO/index"
pack dropbear  2024.86  network  "SSH server and client (dropbear)"       >> "$REPO/index"

echo "--- repo ---"
cat "$REPO/index"
echo "size: $(du -sh "$REPO" | cut -f1)"
