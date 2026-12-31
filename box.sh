#!/bin/sh
# Runs a command in the sealed container: no network, no privileges,
# read-only system, this folder visible read-only, scratch space in memory.
# Big data files live in the Docker volume "blood-1brc", mounted at /data.
here=$(cd "$(dirname "$0")" && pwd)
exec docker run --rm --init --network none --cap-drop ALL \
  --security-opt no-new-privileges --read-only --memory 6g --pids-limit 512 \
  --tmpfs /work:rw,exec,mode=1777,size=3g --tmpfs /tmp:rw,exec,mode=1777,size=512m \
  -e HOME=/work -e BLOOD_CACHE_DIR=/work/cache -e BLOOD_CPU=native \
  -v "$here:/src:ro" -v "${BRC_VOLUME:-blood-1brc}:/data" -w /work "${BRC_IMAGE:-billion-row-solver}" "$@"
