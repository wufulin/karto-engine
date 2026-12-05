# Where Karto keeps Android engine build data on this computer: game hosts, loader, journal, and locks.
# Defaults to ~/Library/Application Support/Karto/android on macOS, %LOCALAPPDATA%\Karto\android on Windows,
# and $XDG_DATA_HOME/Karto/android (or ~/.local/share/Karto/android) on Linux. Overridable via KARTO_DATA_DIR.
import os
import sys
from pathlib import Path


def karto_root(env=None):
    env = os.environ if env is None else env
    override = env.get('KARTO_DATA_DIR', '').strip()
    if override:
        return Path(override).expanduser()
    if sys.platform == 'darwin':
        return Path.home() / 'Library' / 'Application Support' / 'Karto'
    if os.name == 'nt' and env.get('LOCALAPPDATA'):
        return Path(env['LOCALAPPDATA']) / 'Karto'
    xdg = env.get('XDG_DATA_HOME', '')
    base = Path(xdg) if sys.platform.startswith('linux') and os.path.isabs(xdg) else Path.home() / '.local' / 'share'
    return base / 'Karto'


def data_dir(env=None):
    return karto_root(env) / 'android'


def default_keystore(env=None):
    env = os.environ if env is None else env
    override = env.get('KARTO_KEYSTORE', '').strip()
    if override:
        return Path(override).expanduser()
    return karto_root(env) / 'config' / 'keystore' / 'karto-user.p12'
