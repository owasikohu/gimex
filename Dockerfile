# gimex をブラウザ (noVNC) で試すためのイメージ。
# Google 日本語入力本体は含めない。公式インストーラは起動時に
# bind mount で渡し、Wine prefix (volume) の中へインストールする。

FROM debian:trixie-slim AS build
RUN apt-get update && apt-get install -y --no-install-recommends \
        cmake g++ make dpkg-dev gcc-mingw-w64-x86-64 \
        libfcitx5core-dev libfcitx5config-dev libfcitx5utils-dev \
    && rm -rf /var/lib/apt/lists/*
WORKDIR /src
COPY . .
RUN cmake -S . -B build -DCMAKE_BUILD_TYPE=Release \
        -DCMAKE_INSTALL_PREFIX=/usr \
        -DCMAKE_INSTALL_LIBDIR=lib/x86_64-linux-gnu \
    && cmake --build build -j"$(nproc)" \
    && DESTDIR=/out cmake --install build

FROM debian:trixie-slim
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

# Wine 11 以降 (新 WoW64) が必要なため WineHQ の stable を使う。
RUN dpkg --add-architecture i386 \
    && apt-get update \
    && apt-get install -y --no-install-recommends ca-certificates wget \
    && mkdir -pm755 /etc/apt/keyrings \
    && wget -q -O /etc/apt/keyrings/winehq-archive.key \
        https://dl.winehq.org/wine-builds/winehq.key \
    && wget -q -NP /etc/apt/sources.list.d/ \
        https://dl.winehq.org/wine-builds/debian/dists/trixie/winehq-trixie.sources \
    && apt-get update \
    && apt-get install -y --install-recommends winehq-stable \
    && apt-get install -y --no-install-recommends \
        fcitx5 fcitx5-frontend-gtk3 fcitx5-frontend-gtk4 \
        xvfb x11vnc novnc python3-websockify openbox mousepad xterm \
        dbus-x11 fonts-noto-cjk locales procps \
    && sed -i 's/^# *ja_JP.UTF-8/ja_JP.UTF-8/' /etc/locale.gen \
    && locale-gen ja_JP.UTF-8 \
    && rm -rf /var/lib/apt/lists/*

COPY --from=build /out/usr/ /usr/
COPY docker/entrypoint.sh /usr/local/bin/gimex-entrypoint
COPY docker/welcome.txt /home/gimex/welcome.txt

RUN useradd -m -u 1000 -s /bin/bash gimex \
    && mkdir -p /home/gimex/.config/fcitx5 \
        /home/gimex/.local/share/gimex /installer \
    && chmod +x /usr/local/bin/gimex-entrypoint \
    && chown -R gimex:gimex /home/gimex

# Fcitx5 のプロファイル: gimex を既定の入力メソッドにして最初から有効化する。
COPY --chown=gimex:gimex docker/fcitx5-profile /home/gimex/.config/fcitx5/profile
COPY --chown=gimex:gimex docker/fcitx5-config /home/gimex/.config/fcitx5/config

USER gimex
WORKDIR /home/gimex
EXPOSE 6080
ENTRYPOINT ["/usr/local/bin/gimex-entrypoint"]
