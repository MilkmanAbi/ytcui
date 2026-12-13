# Installation Guide

## Quick start

```bash
git clone https://github.com/MilkmanAbi/ytcui.git && cd ytcui && sh install.sh
```

This installs what is missing through your package manager, builds ytcui and
ytcui-we, and puts both on your PATH. Use `sh install.sh --yes` to skip the
questions, or `--user` to install into `~/.local`.

## By hand

Install the build dependencies and mpv:

| System | Command |
|--------|---------|
| Debian / Ubuntu | `sudo apt install g++ make cmake libncurses-dev libssl-dev zlib1g-dev libcurl4-openssl-dev mpv` |
| Arch | `sudo pacman -S gcc make cmake ncurses openssl zlib curl mpv` |
| Fedora | `sudo dnf install gcc-c++ make cmake ncurses-devel openssl-devel zlib-devel libcurl-devel mpv` |
| openSUSE | `sudo zypper install gcc-c++ make cmake ncurses-devel libopenssl-devel zlib-devel libcurl-devel mpv` |
| macOS | `brew install cmake ncurses openssl zlib curl mpv` |

Then build and install:

```bash
make -j4
sudo make install                  # or: make install PREFIX=~/.local
```

`sudo make uninstall` removes it again.

## Optional

| Program | What for |
|---------|----------|
| chafa, curl | Thumbnails |
| ffmpeg | Downloads (MP4 and MP3) |
| yt-dlp | The yt-dlp backend |
| Node.js 23.5+ | The ytcui-we backend (`ytcui-we --check-runtime` tests it) |
| wl-clipboard, xclip or xsel | Copying links on Linux |

## If something is wrong

`ytcui --diag` prints what was found and what is missing. `ytcui --debug` writes
a log to `~/.cache/ytcui/debug.log`.
