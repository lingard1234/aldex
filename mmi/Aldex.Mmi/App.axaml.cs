using Aldex.Mmi.Core;
using Avalonia;
using Avalonia.Controls.ApplicationLifetimes;
using Avalonia.Markup.Xaml;
using Avalonia.Threading;

namespace Aldex.Mmi;

public sealed class App : Application
{
    public override void Initialize() => AvaloniaXamlLoader.Load(this);

    public override void OnFrameworkInitializationCompleted()
    {
        if (ApplicationLifetime is IClassicDesktopStyleApplicationLifetime desktop)
        {
            var config = Config.Load(desktop.Args is [var file, ..] ? file : "config/aldex.yml");
            var ctc = new CtcClient(config.Ctc.MmiPort, TimeSpan.FromMilliseconds(config.Mmi.CtcRetryMs));
            desktop.MainWindow = new MainWindow
            {
                DataContext = new MainViewModel(ctc, action => Dispatcher.UIThread.Post(action)),
            };
            var stop = new CancellationTokenSource();
            desktop.Exit += (_, _) => stop.Cancel();
            _ = Task.Run(() => ctc.RunAsync(stop.Token));
        }
        base.OnFrameworkInitializationCompleted();
    }
}
