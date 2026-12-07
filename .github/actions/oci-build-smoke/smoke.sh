#!/usr/bin/env bash
set -euo pipefail

image_id=$1
hostname=$2
container=$(docker create --publish 127.0.0.1::8000 "$image_id" \
    -o "server-hostname=$hostname" -o server-port=8000 -o log-file=- server)

cleanup() {
    local status=$?
    if (( status != 0 )); then
        docker logs "$container" >&2 || true
    fi
    if ! docker rm -f "$container" >/dev/null; then
        printf 'Could not remove smoke-test container %s\n' "$container" >&2
        if (( status == 0 )); then
            exit 1
        fi
    fi
}
trap cleanup EXIT

docker start "$container" >/dev/null
binding=$(docker port "$container" 8000/tcp)
if [[ ! $binding =~ ^127\.0\.0\.1:([0-9]+)$ ]]; then
    printf 'Unexpected port mapping: %s\n' "$binding" >&2
    exit 1
fi
port=${BASH_REMATCH[1]}

get_status() {
    curl --silent --show-error --max-time "$1" --noproxy "$hostname" \
        --connect-to "$hostname:8000:127.0.0.1:$port" --output /dev/null \
        --write-out '%{http_code}' "http://$hostname:8000/"
}

for attempt in 1 2 3 4 5; do
    if status=$(get_status 2) && [[ $status == 200 ]]; then
        break
    fi
    if (( attempt == 5 )); then
        printf 'Printer Application did not become ready (last HTTP status: %s)\n' "$status" >&2
        exit 1
    fi
    sleep 1
done
printf 'GET 1 via published port: HTTP %s\n' "$status"

# Use a fresh curl process so the next request needs its own connection.
status=$(get_status 15) || {
    curl_status=$?
    printf 'GET 2 via published port: HTTP %s (curl exit %s)\n' "$status" "$curl_status" >&2
    exit "$curl_status"
}
printf 'GET 2 via published port: HTTP %s\n' "$status"
test "$status" = 200
