#!/bin/bash
# Hold the same Wine client across cleanup ticks. The CLI never reconnects
# after "ready", so a Converter exit cannot be hidden by Fcitx recovery.
set -eu
: "${GIMEX_PREFIX:?Set GIMEX_PREFIX to a test prefix}"
coproc CLIENT { exec "$1" session; }
pid=$CLIENT_PID
result=$(mktemp)
trap 'rm -f "$result"' EXIT
exec 3>&"${CLIENT[1]}" 4<&"${CLIENT[0]}"
read -rt 20 line <&4
[[ ${line%$'\r'} == ready ]]
send_key() {
    printf 'key %s %s 0\n' "$1" "$2" >&3
    while read -rt 3 line <&4; do
        line=${line%$'\r'}
        if [[ $line == . ]]; then return 0; fi
        if [[ $line == commit\ * ]]; then echo "$line"; fi
    done
    echo "Converter did not complete a frame" >&2
    exit 1
}
{
    for key in 110 105 104 111; do send_key 1 "$key"; done # niho
    sleep 46 # span three cleanup ticks and at least one idle refresh
    for key in 110 103 111; do send_key 1 "$key"; done # ngo
    send_key 3 25 # F7
    sleep 16
    send_key 3 5 # Return
} > "$result"
[[ $(cat "$result") == "commit e3838be3839be383b3e382b4" ]] # ニホンゴ
exec 3>&-
input=${CLIENT[1]}
exec {input}>&-
wait "$pid"
