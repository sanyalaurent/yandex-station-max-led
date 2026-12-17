#!/bin/sh
set -eu
: "${ANDROID_NDK_HOME:?Укажите путь к Android NDK}"
out=${1:-./ledplay.rebuilt}
if [ -e "$out" ] || [ -L "$out" ]; then
    echo "Файл уже существует. Выберите новое имя." >&2
    exit 1
fi
root=$(CDPATH= cd -- "$(dirname "$0")/.." && pwd)
case "$(uname -s)" in
    Darwin) host=darwin-x86_64 ;;
    Linux) host=linux-x86_64 ;;
    *) echo "Для сборки нужны macOS или Linux x86_64 с Android NDK." >&2; exit 1 ;;
esac
cc="$ANDROID_NDK_HOME/toolchains/llvm/prebuilt/$host/bin/aarch64-linux-android28-clang"
"$cc" -std=c11 -O2 -Wall -Wextra -Werror -fPIE -pie -s "$root/src/ledplay.c" -o "$out"
