# The solver's image plus Blood's UI packages, downloaded once so that the build itself needs no network.
FROM billion-row-solver
USER root
RUN apt-get update \
 && apt-get install -y --no-install-recommends git ca-certificates \
 && rm -rf /var/lib/apt/lists/*
USER demo

# The browser host comes from Blood's own repository, pinned to the commit of release 0.0.28.
RUN git clone --quiet --depth 1 --branch v0.0.28 --filter=blob:none --sparse \
      https://github.com/anomalyco/blood.git /home/demo/blood \
 && cd /home/demo/blood \
 && test "$(git rev-parse HEAD)" = c3b7430d145ebedb7248e0b92a86780d14c8c211 \
 && git sparse-checkout set pkg/ui/web/js pkg/ui/linux

# package.lock holds a hash for every package.
COPY package.blood package.lock /home/demo/fetch/
RUN cd /home/demo/fetch && BLOOD_PKG_CACHE=/home/demo/pkgs blood pkg fetch
