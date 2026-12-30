#!/bin/sh
# Downloads the sources the build needs into deps/. Works on Linux, macOS and Git Bash.
set -e
cd "$(dirname "$0")"
get() { # folder, repository, tag or commit, [only these folders]
	[ -d "$1/.git" ] && return
	mkdir -p "$1"
	git -C "$1" init -q
	git -C "$1" remote add origin "$2"
	[ -z "$4" ] || git -C "$1" sparse-checkout set $4
	git -C "$1" fetch -q --depth 1 --filter=blob:none origin "$3"
	git -C "$1" -c advice.detachedHead=false checkout -q FETCH_HEAD
}
YUNET=6e55db2de7f008c093048cc69384d98780a60cb4
get deps/obs-studio https://github.com/obsproject/obs-studio.git refs/tags/32.2.2 "libobs deps/w32-pthreads"
get deps/lfd/YuNet-$YUNET https://github.com/ShiqiYu/libfacedetection.git $YUNET "src highway mobile/Android/FaceDetection/app/src/main/assets"
get deps/hwy/highway-1.4.0 https://github.com/google/highway.git refs/tags/1.4.0 hwy
