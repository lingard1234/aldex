using Avalonia;

namespace Aldex.Mmi;

internal static class Program
{
    // Usage: Aldex.Mmi [ctc port]
    [STAThread]
    public static int Main(string[] args) => BuildAvaloniaApp().StartWithClassicDesktopLifetime(args);

    public static AppBuilder BuildAvaloniaApp() => AppBuilder.Configure<App>().UsePlatformDetect();
}
