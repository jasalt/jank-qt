#!/usr/bin/env bash
# AOT compile examples/cljn_qt/<name>.jank or test/cljn_qt/<name>.jank.
set -euo pipefail
cd "$(dirname "$0")"
name=${1:?usage: ./build.sh <example>}
JANK=${JANK:-jank}
OPT=${OPT:-2}
qt_modules=(Qt6Widgets)
case "$name" in dbus-monitor|dbus-test) qt_modules+=(Qt6DBus) ;; esac
flags=()
for f in $(pkg-config --cflags --libs "${qt_modules[@]}"); do
  case $f in
    -I*|-D*|-L*) flags+=("${f:0:2}" "${f:2}") ;;
    -l*) flags+=("$f") ;;
  esac
done
# Outside devenv, Nix ClojureNative needs the host loader/glibc to use system Qt.
jank_real=$(readlink -f "$(command -v "$JANK")")
if [[ -z ${JQT_NIX_ENV:-} && $jank_real == /nix/store/* ]]; then
  nix_bin=$(dirname "$jank_real")
  sys=$PWD/target/jank-sys
  if [[ ! -x $sys/bin/.jank-wrapped || $sys/bin/.jank-wrapped -ot $nix_bin/.jank-wrapped ]]; then
    mkdir -p "$sys/bin"
    install -m 755 "$nix_bin/.jank-wrapped" "$sys/bin/.jank-wrapped"
    rpath=$(patchelf --print-rpath "$sys/bin/.jank-wrapped")
    patchelf --set-interpreter /lib64/ld-linux-x86-64.so.2 \
             --set-rpath "/usr/lib64:$rpath" "$sys/bin/.jank-wrapped"
    ln -sfn "$(dirname "$nix_bin")/lib" "$sys/lib"
    { sed '$d' "$nix_bin/jank"
      echo "exec \"$sys/bin/.jank-wrapped\" \"\$@\""; } > "$sys/bin/jank"
    chmod +x "$sys/bin/jank"
  fi
  JANK=$sys/bin/jank
  export JANK_EXTRA_FLAGS=" -Wl,--allow-shlib-undefined -Wl,--dynamic-linker=/lib64/ld-linux-x86-64.so.2${JANK_EXTRA_FLAGS:+ $JANK_EXTRA_FLAGS}"
fi
if [[ -d target/_cache && -n $(find src -name '*.hpp' -newer target/_cache) ]]; then
  rm -rf target/_cache
fi
# Only the explicitly separate dynamic prototype needs Qt private headers.
case "$name" in dynamic-demo|dynamic-test|pyside-style-demo|pyside-style-test)
  qt_inc=$(pkg-config --variable=includedir Qt6Core)
  qt_version=$(pkg-config --modversion Qt6Core)
  flags+=(-I "$qt_inc/QtCore/$qt_version" -I "$qt_inc/QtCore/$qt_version/QtCore")
  ;;
esac
lib_flags=()
[[ -n ${JQT_NIX_ENV:-} ]] || lib_flags=(-L /usr/lib64)
"$JANK" -O"$OPT" "${flags[@]}" -I src "${lib_flags[@]}" \
  --module-path "src:examples:test:bench" compile "cljn-qt.$name" --name "$name"
echo "built target/$name"
