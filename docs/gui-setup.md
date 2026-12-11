# Demo application setup

Requires a Linux desktop, Python 3.11+ and `mpv` for audio playback.
Install `mpv` with your package manager:

| Distribution | Command |
| --- | --- |
| Debian/Ubuntu | `sudo apt install mpv` |
| Fedora | `sudo dnf install mpv` |
| Arch | `sudo pacman -S mpv` |

Start the daemon using the [quick start](../README.md#build-and-run).
Then run these commands from the repository root in the same desktop session:

```sh
python3 -m venv .venv
source .venv/bin/activate
python -m pip install -r tools/requirements.txt
python tools/dabctl.py
```

For fish, activate with `source .venv/bin/activate.fish`.

[Tuning, playback and diagnostics](gui-details.md)
