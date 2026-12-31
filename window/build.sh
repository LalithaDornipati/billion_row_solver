#!/bin/sh
# Builds the window into window/site. Needs the solver's image: docker build -t billion-row-solver .
set -e
cd "$(dirname "$0")"
docker build -q -t billion-row-window . >/dev/null
BRC_IMAGE=billion-row-window ../box.sh sh /src/window/compile.sh site > site.tar
mkdir -p site
tar -xf site.tar -C site
rm site.tar
echo "Built. Now run: python3 -m http.server 8765 --bind 127.0.0.1 --directory window/site"
