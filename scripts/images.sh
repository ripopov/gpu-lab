#!/usr/bin/env bash
# Sourced by host entry points. Resolve local tags once, then use immutable IDs.
image_info() {
    docker image inspect "$1" --format '{{.Id}} {{.Os}}/{{.Architecture}} {{index .Config.Labels "org.gem5.rocjitsu.revision"}}'
}

resolve_sdk() {
    local info
    info=$(image_info "${SDK_IMAGE:-gem5-gpu-hsakmt-sdk:local}")
    read -r sdk platform revision <<< "$info"
}

resolve_runner() {
    local info runner_platform runner_revision
    info=$(image_info "${RUNNER_IMAGE:-gem5-gpu-hsakmt-runner:local}")
    read -r runner runner_platform runner_revision <<< "$info"
    if [[ "$platform" != "$runner_platform" || -z "$revision" || "$revision" == '<no value>' || "$revision" != "$runner_revision" ]]; then
        echo 'SDK and runner must have matching platforms and nonempty rocjitsu revisions.' >&2
        return 1
    fi
}
