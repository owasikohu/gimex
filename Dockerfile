ARG DEBIAN_IMAGE=debian:forky-slim@sha256:d337dc50fa1d5493005d8356c64244e64ec221f72204033e93a62845f2358b05
FROM ${DEBIAN_IMAGE} AS build
RUN apt-get update && apt-get install -y --no-install-recommends \
        cmake g++ make gcc-mingw-w64-x86-64-posix \
        libfcitx5core-dev libfcitx5config-dev libfcitx5utils-dev \
    && rm -rf /var/lib/apt/lists/*
RUN --mount=type=bind,target=/src cmake -S /src -B build -DCMAKE_BUILD_TYPE=Release \
        -DCMAKE_INSTALL_PREFIX=/usr \
        -DCMAKE_INSTALL_LIBDIR=lib/x86_64-linux-gnu \
    && cmake --build build -j"$(nproc)" \
    && DESTDIR=/out cmake --install build

FROM ${DEBIAN_IMAGE}
ENV DEBIAN_FRONTEND=noninteractive \
    LANG=ja_JP.UTF-8 \
    HOME=/home/gimex \
    DISPLAY=:99 \
    XDG_RUNTIME_DIR=/tmp/runtime-gimex \
    GTK_IM_MODULE=fcitx \
    QT_IM_MODULE=fcitx \
    SDL_IM_MODULE=fcitx \
    XMODIFIERS=@im=fcitx \
    WINEDEBUG=-all

RUN apt-get update && apt-get install -y --no-install-recommends \
        ca-certificates curl mawk util-linux wine wine64 \
        fcitx5 fcitx5-frontend-gtk3 xvfb x11vnc novnc openbox mousepad \
        dbus-x11 fonts-noto-cjk locales procps \
    && sed -i 's/^# *ja_JP.UTF-8/ja_JP.UTF-8/' /etc/locale.gen \
    && locale-gen ja_JP.UTF-8 \
    && rm -rf /var/lib/apt/lists/*

RUN --mount=from=build,source=/out,target=/out \
    --mount=type=bind,source=docker,target=/assets \
    cp -a /out/usr/. /usr/ \
    && useradd -m -u 1000 -s /bin/bash gimex \
    && mkdir -p "$HOME/.config/fcitx5" "$HOME/.local/share/gimex" /installer \
    && install /assets/entrypoint.sh /usr/local/bin/gimex-entrypoint \
    && cp /assets/welcome.txt "$HOME/" \
    && cp /assets/fcitx5-profile "$HOME/.config/fcitx5/profile" \
    && cp /assets/fcitx5-config "$HOME/.config/fcitx5/config" \
    && chown -R gimex:gimex "$HOME"

USER gimex
EXPOSE 6080
ENTRYPOINT ["/usr/local/bin/gimex-entrypoint"]
