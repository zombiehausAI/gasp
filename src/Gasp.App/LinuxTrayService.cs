using System;
using System.Diagnostics;
using System.IO;
using System.Threading.Tasks;

namespace Gasp.App {
    /// <summary>
    /// Lightweight Linux system tray icon using GTK3 / AyatanaAppIndicator3 via python3-gobject.
    /// Gracefully no-ops if GTK3/GI bindings are unavailable.
    /// </summary>
    public sealed class LinuxTrayService : IDisposable {
        private Process? _trayProcess;

        public event Action? ShowRequested;
        public event Action? QuitRequested;

        public void Start(string iconPath, string tooltip = "gasp Broadcast Console") {
            if (!File.Exists(iconPath)) {
                return;
            }

            // KDE/SNI hosts resolve tray icons by theme name, not file path: stage the icon as
            // <dir>/gasp.png and give the indicator that theme path.
            string themeDir = Path.Combine(Path.GetDirectoryName(iconPath)!, "tray-icons");
            try {
                Directory.CreateDirectory(themeDir);
                File.Copy(iconPath, Path.Combine(themeDir, "gasp.png"), true);
            } catch {
                themeDir = Path.GetDirectoryName(iconPath)!;
            }

            string script = $@"
import sys, os, signal
signal.signal(signal.SIGINT, signal.SIG_DFL)
try:
    import gi
    gi.require_version('Gtk', '3.0')
    from gi.repository import Gtk, GLib
except Exception:
    sys.exit(0)

indicator = None
try:
    gi.require_version('AyatanaAppIndicator3', '0.1')
    from gi.repository import AyatanaAppIndicator3 as AppInd
    indicator = AppInd.Indicator.new_with_path('gasp', 'gasp', AppInd.IndicatorCategory.APPLICATION_STATUS, '{themeDir.Replace("'", "\\'")}')
    indicator.set_status(AppInd.IndicatorStatus.ACTIVE)
except Exception:
    try:
        gi.require_version('AppIndicator3', '0.1')
        from gi.repository import AppIndicator3 as AppInd
        indicator = AppInd.Indicator.new_with_path('gasp', 'gasp', AppInd.IndicatorCategory.APPLICATION_STATUS, '{themeDir.Replace("'", "\\'")}')
        indicator.set_status(AppInd.IndicatorStatus.ACTIVE)
    except Exception:
        pass

menu = Gtk.Menu()
item_show = Gtk.MenuItem(label='Show gasp Console')
item_show.connect('activate', lambda _: (print('SHOW', flush=True)))
menu.append(item_show)

item_quit = Gtk.MenuItem(label='Quit gasp')
item_quit.connect('activate', lambda _: (print('QUIT', flush=True), Gtk.main_quit()))
menu.append(item_quit)
menu.show_all()

if indicator is not None:
    indicator.set_menu(menu)
else:
    status_icon = Gtk.StatusIcon()
    status_icon.set_from_file('{iconPath.Replace("'", "\\'")}')
    status_icon.set_tooltip_text('{tooltip.Replace("'", "\\'")}')
    status_icon.connect('activate', lambda _: print('SHOW', flush=True))
    status_icon.connect('popup-menu', lambda icon, btn, time: menu.popup(None, None, None, None, btn, time))

_parent = os.getppid()
def _watch_parent():
    if os.getppid() != _parent:
        Gtk.main_quit()
        return False
    return True
GLib.timeout_add_seconds(2, _watch_parent)

Gtk.main()
";

            try {
                var psi = new ProcessStartInfo {
                    FileName = "python3",
                    Arguments = $"-c \"{script.Replace("\"", "\\\"")}\"",
                    UseShellExecute = false,
                    RedirectStandardOutput = true,
                    RedirectStandardError = true,
                    CreateNoWindow = true
                };

                _trayProcess = Process.Start(psi);
                if (_trayProcess != null) {
                    Task.Run(async () => {
                        try {
                            while (!_trayProcess.HasExited) {
                                string? line = await _trayProcess.StandardOutput.ReadLineAsync();
                                if (line == null) {
                                    break;
                                }
                                if (line == "SHOW") {
                                    ShowRequested?.Invoke();
                                } else if (line == "QUIT") {
                                    QuitRequested?.Invoke();
                                }
                            }
                        } catch { }
                    });
                }
            } catch { }
        }

        public void Dispose() {
            if (_trayProcess != null) {
                try {
                    if (!_trayProcess.HasExited) {
                        _trayProcess.Kill(true);
                    }
                    _trayProcess.Dispose();
                } catch { }
                _trayProcess = null;
            }
        }
    }
}
