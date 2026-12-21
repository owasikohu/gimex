#!/bin/sh
set -eu
version=3.35.6350.0
pinned=7ccfa2691dd57c3b63c76815f3a95b9706ab3acad574c0124faf198e4cab619d
dir=$(mktemp -d)
trap 'rm -rf -- "$dir"' EXIT

fetch() {
    curl -qfsS --proto '=https' --retry 2 --connect-timeout 15 --max-time 300 "$1"
}

echo "WinGet で Google 日本語入力 $version (x64) を確認中…" >&2
fetch "https://raw.githubusercontent.com/microsoft/winget-pkgs/master/manifests/g/Google/JapaneseIME/$version/Google.JapaneseIME.installer.yaml" > "$dir/manifest"

# Only accept the pinned manifest's plain scalar layout, within one x64 entry.
awk -v version="$version" '
{ sub(/\r$/, "") }
/^PackageIdentifier:/ { if (++ids > 1 || $0 != "PackageIdentifier: Google.JapaneseIME") bad=1 }
/^PackageVersion:/ { if (++versions > 1 || $0 != "PackageVersion: " version) bad=1 }
/^InstallerType:/ { if (++types > 1 || $0 != "InstallerType: wix") bad=1 }
/^Installers:$/ { lists++; active=1; next }
/^[^- #]/ { active=x64=0 }
/^-/ { x64=active && $0 == "- Architecture: x64"; entries+=x64 }
x64 && /^  InstallerUrl:/ { urls++; url=$2; if (NF != 2) bad=1 }
x64 && /^  InstallerSha256:/ { hashes++; hash=tolower($2); if (NF != 2) bad=1 }
END {
    if (bad || !ids || !versions || !types || lists!=1 || entries!=1 ||
        urls!=1 || hashes!=1 || length(hash)!=64 || hash ~ /[^0-9a-f]/ ||
        url !~ /^https:\/\/dl\.google\.com\/release2\/misc\/[a-zA-Z0-9_.-]+\/GoogleJapaneseInput64-[0-9.]+\.msi$/) exit 1
    n=split(url, parts, "/")
    if (parts[n] != "GoogleJapaneseInput64-" version ".msi") exit 1
    print url, hash
}' "$dir/manifest" > "$dir/info" || {
    echo "WinGet の MSI 情報を検証できません。--installer で公式 MSI を指定してください。" >&2
    exit 1
}
read -r url hash < "$dir/info"
[ "$hash" = "$pinned" ] || {
    echo "WinGet の SHA-256 が gimex の固定値と一致しません" >&2
    exit 1
}
echo "Google から MSI を取得中…" >&2
fetch "$url" > "$dir/google.msi"
(cd "$dir" && printf '%s  google.msi\n' "$hash" | sha256sum -c -)
mv -- "$dir/google.msi" "$1"
