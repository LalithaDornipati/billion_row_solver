#!/bin/sh
# Runs inside the sealed container. Puts the window and the solver into one package, then
# "test" runs Blood's linter and the tests, and "site" writes the finished page to standard output as a tar file.
set -e
app=/work/app
mkdir -p "$app" /work/site
cp /src/window/*.blood /src/window/package.lock /src/blood/main.blood "$app/"
{
  printf 'namespace brc\n\nconst STATIONS: str = "'
  awk '{ printf "%s\\n", $0 }' /src/stations.csv
  printf '"\n'
} > "$app/stations.blood"
cp -r /home/demo/pkgs /work/pkgs
export BLOOD_PKG_CACHE=/work/pkgs BLOOD_OFFLINE=1
unset BLOOD_CPU
cd "$app"

case "$1" in
  test) blood check && blood lint && blood test ;;
  site)
    blood build -o /work/site/surface.wasm --target wasm32-unknown-unknown --emit cdylib --opt 3 >&2
    host=/home/demo/blood/pkg/ui
    for f in abi editor host render trap window; do cp "$host/web/js/$f.js" /work/site/; done
    cp "$host/linux/shaders.wgsl.inc" /work/site/ui.wgsl
    cp /home/demo/blood/LICENSE /work/site/BLOOD-LICENSE.txt
    cp /src/window/index.html /work/site/
    tar -cf - -C /work/site . ;;
  *) echo "usage: compile.sh test | site" >&2; exit 2 ;;
esac
