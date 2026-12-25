#!/bin/sh
# Downloads the storyteller (61 MB) and its vocabulary (434 kB) into data/, from their original addresses,
# and checks both against known sha256 sums. Nothing is kept unless it matches. Lacuna never runs this for you.
set -eu
cd "$(dirname "$0")/../data"

get() { # name, address, sha256
    if [ -f "$1" ] && echo "$3  $1" | sha256sum -c --status; then echo "$1 is already here and correct."; return; fi
    echo "Downloading $1 from $2"
    curl -fL --proto '=https' --retry 2 -o "$1.part" "$2"
    if ! echo "$3  $1.part" | sha256sum -c --status; then
        echo "$1 does not match its checksum, so it was not installed. The download is in data/$1.part." >&2
        exit 1
    fi
    mv "$1.part" "$1"
    echo "$1 is correct."
}

get stories15M.bin https://huggingface.co/karpathy/tinyllamas/resolve/main/stories15M.bin \
    cd590644d963867a2b6e5a1107f51fad663c41d79c149fbecbbb1f95fa81f49a
get tokenizer.bin https://github.com/karpathy/llama2.c/raw/master/tokenizer.bin \
    50a52ef822ee9e83de5ce9d0be0a025a773d019437f58b5ff9dcafb063ece361
