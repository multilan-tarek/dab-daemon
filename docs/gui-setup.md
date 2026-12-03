# Demo application setup

Requires a Linux desktop, Python 3.11+ and `mpv` for audio playback.

```sh
python3 -m venv .venv
source .venv/bin/activate
pip install -r tools/requirements.txt
python tools/dabctl.py
```

For fish, activate with `source .venv/bin/activate.fish`.

Install `mpv` with your package manager:

| Distribution | Command |
| --- | --- |
| Debian/Ubuntu | `sudo apt install mpv` |
| Fedora | `sudo dnf install mpv` |
| Arch | `sudo pacman -S mpv` |

Start the daemon in the same desktop session. See the [GUI guide](gui-details.md).
