#!/bin/bash
cd "$(dirname "$0")"
export GIT_AUTHOR_NAME="Zk106"
export GIT_AUTHOR_EMAIL="g_zk1112@163.com"
export GIT_COMMITTER_NAME="$GIT_AUTHOR_NAME"
export GIT_COMMITTER_EMAIL="$GIT_AUTHOR_EMAIL"

/mingw64/bin/git remote add origin https://github.com/Zk106/Bootloader_Toolchain.git 2>/dev/null
/mingw64/bin/git add -A
/mingw64/bin/git commit -m "Initial commit: IAP Bootloader Toolchain"
/mingw64/bin/git push -u origin master
